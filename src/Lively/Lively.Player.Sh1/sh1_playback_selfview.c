#include "sh1_log.h" /* W155: the canonical log law */
#include "sh1_vcam.h" /* W194 (P2-1): VcRoadData/VcWork + the r2 road-resolve
                       * accessor — the LIM_UP far-view clamp's road gate.
                       * (The header is guarded; sh1_scene.c's earlier
                       * include made it a no-op there.) */
/* ==================================================================== */
/* PLAYBACK — the camdat.html preview loop, verbatim                      */
/*                                                                        */
/* frame():                                                              */
/*   dt = Math.min(clock.getDelta(), 0.1)                                */
/*   tickPlayback(dt):  if playing: t += dt*rate; if t >= T: t %= T      */
/*   updateTrackCam(tr, playing ? dt : 0)  <- the turn filter            */
/*   render()                                                            */
/* ==================================================================== */
typedef struct {
    double t;            /* state.t (seconds inside the cycle; WRAPS at T) */
    double sessionT;     /* v10: monotonic session seconds — the engine's
                          * game clock analog (g_DeltaTime >= 0, never
                          * wraps). The camtrack PHASE (t) wraps at T; the
                          * SESSION time (shot times, --duration) must not:
                          * v9's shot fast-forward loop keyed its terminator
                          * on the wrapping phase (`tCur = P.t`), so any
                          * --shot t>49.88 s never terminated (infinite
                          * loop); live_done compared the phase to --duration
                          * so runs longer than one cycle never ended. Both
                          * now use sessionT. */
    double speed;        /* state.rate */
    int    paused;       /* !state.playing */
    double fps;
    TurnFilter turn;     /* the camera turn filter state */
} Playback;

/* ==================================================================== */
/* W90b — the cutscene frame's engine side systems (the --cutscene path)  */
/* ==================================================================== */
/* the vcam cutscene API lives in sh1_vcam.c (included AFTER this file in
 * the unity TU — the same forward-declaration discipline sh1_preview.c
 * :57-59 uses for the vcam runtime) */
void vcam_cutscene_boot(const int32_t camPosQ12[3]);
int  vcam_cutscene_booted(void);
int  vcam_cutscene_tick(const int32_t camTgtQ12[3], const int32_t watchTgtQ12[3],
                        double dtSec, int warp, CamPose *outPose);
/* W135-A2 (A5 D6): the bone-camera pose — Vc_SetLookAtMatFromBoneCoord's
 * verbatim chain (sh1_vcam.c), the 5 UFO shots' view */
int  sh1_vcam_bone_camera_pose(const int32_t camPosQ12[3], CamPose *out);
/* W135-A2 (A5 D5/D4): the driver's per-tick camera law + the actor
 * shift twin (sh1_dms.c — the EARLIER unity TU; the Sh1DmsPlayer type
 * is visible there, the declarations ride here for the same
 * discipline) */
int  sh1_dms_camera_targets(const Sh1DmsPlayer *p, int32_t posQ12[3],
                            int32_t lookQ12[3], int32_t *projOut);
int  sh1_dms_bone_camera_at(const Sh1DmsPlayer *p, int32_t posQ12[3]);
int32_t sh1_dms_actor_shift_x(const Sh1DmsPlayer *p);
/* W155/W181: the cutscene tick laws (sh1_dms.c) — the engine's OWN
 * per-frame dt ladder (68/136/204/273 Q12 at 1/2/3/4+ vblanks — the
 * vCount law game_main.c:127-136/:287-295, one MainLoop iteration per
 * presented frame; the GameState_MapEvent interval=1 cite was the
 * dead-state premise, retired: the real path is InGame +
 * SysState_EventCallback, game_sys_states.c:805-813, the non-Gameplay
 * present waiting ONE VSync per iteration, game_main.c:258-263), the
 * 1-vblank NOMINAL tick (the live window's presentation grid), and the
 * W181 per-step cadence walk (the measured per-driver grid — tools/
 * driver_cadence.json — as the ladder's vcount source: the dump/shot
 * walks' own dt) */
double sh1_dms_cutscene_tick_dt(int vblanks);
double sh1_dms_cutscene_step_dt(const Sh1DmsPlayer *p);
double sh1_dms_cutscene_tick_nominal(void);
int    sh1_dms_cutscene_domain(const void *cutPtr);

/* W108: the cutscene-AUDIO lifecycle (sh1_main.c — a LATER unity TU,
 * the same forward-declaration discipline as the vcam set above):
 * the END edge restores the room's own program (the driver's exit law:
 * Sd_SfxStop of the cutscene loops + SysState_Gameplay's map song —
 * map0_s00_2.c:1176/:1249 stop Sfx_Unk1361 "past the cutscene"), and
 * a rewound timer (a backward scrub) re-arms the program through the
 * same EventState_Initialize form the fresh boot runs. */
void sh1_cutscene_audio_end(void);
void sh1_cutscene_audio_rearm(const char *dmsPath);
void sh1_cutscene_audio_restore_poll(void);  /* W181-S2: the ended-edge
                                              * play-out poll */
void sh1_gamestate_ingame_reveal(void);   /* W148: game_sys_states.c:79-81 */

/* W96: the cutscene anim-script state (the SetState row evaluation above)
 * — the active row index (-1 = none fired yet) + the one-shot map-ANM
 * load latch. Reset by every arm (cutscene_arm_loaded -> the reset call). */
static int s_cutAnimState = -1;
static int s_cutMapAnmLoaded = 0;
/* W127: the loaded cutscene map ANM's own name (the driver's mapAnm
 * record — HBM7_SLS.ANM for NURSE1), kept for the per-status clip trace
 * (sh1_anm_player_map_clip_served — the fired status's animations[]
 * clip, the dedicated-field proof). Cleared with the latch above. */
static char s_cutMapAnm[32] = "";
/* W108: the ended-edge latch for the audio lifecycle above — the tick
 * fires the END restore ONCE (the border FadeOut's own state-stabilized
 * guard pattern) and clears it when the timer rewinds (the re-arm). */
static int s_csAudioEnded = 0;

/* the arm's script reset: the fresh-session contract (a booted/re-armed
 * cutscene replays its SetState rows from the timer's own start) */
void sh1_cutscene_anim_script_reset(void) {
    s_cutAnimState = -1;
    s_cutMapAnmLoaded = 0;
    s_cutMapAnm[0] = 0;
    s_csAudioEnded = 0;   /* W108: a fresh arm replays its own audio */
}

/* Harry's animation in a cutscene. W137: the walk's steps set his state
 * (Player_AnimStateSet, player.c:597-629), as the drivers do; a message or a
 * wait holds it with the step. Without driver semantics the old timer rows
 * serve. The map ANM loads lazily here: the boot arms the cutscene before
 * the --chara block creates the player instance. */
void sh1_cutscene_anim_script_tick(Sh1DmsPlayer *cut) {
    sh1_perf_enter(SH1_PERF_ANIM_SCRIPT);
    {
        int bySteps, pose = 0, status = sh1_dms_player_step_status(
            cut, sh1_anm_player_keyframe(), &bySteps, &pose);
        int st = bySteps ? status : sh1_dms_driver_anim_state(cut, cut->timerQ12);
        if (st >= 0 && (bySteps || st != s_cutAnimState)) {
            if (!bySteps) status = sh1_dms_driver_anim_status(cut, st);
            if (!bySteps && getenv("FOGPOC_CUTTRACE"))
                printf("[cuttrace] anim row %d fires at timer=%0.2f -> "
                       "status %d\n",
                       st, (double)cut->timerQ12 / 4096.0, status);
            if (status >= 76 && !s_cutMapAnmLoaded) {
                /* map-table row: the headerless map ANM must sit
                 * beside the DMS (the rip's ANIM folder holds
                 * both) or in the standard input dirs */
                int baseKf = 0;
                const char *mn = sh1_dms_driver_map_anm(cut, &baseKf);
                if (mn) {
                    char cand[600];
                    /* W113: the GLB-ONLY source FIRST — the player's
                     * map ANM bytes from the CHARA GLB's own
                     * extras.chara.mapAnims[] embed (the owner's law:
                     * the room GLBs and the character GLBs are the
                     * only files that need to be produced). The
                     * 3-dir file probe is the legacy fallback,
                     * deduped (dirs[0]==dirs[1] whenever the DMS
                     * sits under input/anim — the old double
                     * "not usable" spam class). */
                    int ok = sh1_anm_player_map_load_glb(mn, baseKf);
                    if (!ok) {
                        const char *dp = cut->dms.path;
                        char dir[512];
                        snprintf(dir, sizeof(dir), "%s", dp && dp[0] ? dp : ".");
                        char *slash = strrchr(dir, '/');
#ifdef _WIN32
                        { char *bs = strrchr(dir, '\\'); if (bs && (!slash || bs > slash)) slash = bs; }
#endif
                        if (slash) *slash = 0; else snprintf(dir, sizeof(dir), ".");
                        const char *dirs[3] = { dir, "input/anim", "input" };
                        for (int d = 0; d < 3 && !ok; d++) {
                            if (d > 0 && !strcmp(dirs[d], dirs[0])) continue;
                            snprintf(cand, sizeof(cand), "%s/%s", dirs[d], mn);
                            if (sh1_anm_player_map_load(cand, baseKf)) ok = 1;
                        }
                    }
                    s_cutMapAnmLoaded = ok;
                    /* W127: the loaded map ANM's name for the
                     * per-status clip trace (the fired status's
                     * animations[] clip — the dedicated-field
                     * proof) */
                    if (ok)
                        snprintf(s_cutMapAnm, sizeof(s_cutMapAnm),
                                 "%s", mn);
                    if (!ok) {
                        /* W203-A: the engine's map-anim table is armed
                         * at MAP BOOT from the overlay header
                         * (func_8007E8C0, player_control.c:8193-8205)
                         * and the func_8007FB94/func_8007FC48 status
                         * write is UNCONDITIONAL (:8817-8886) — only the RAW
                         * keyframe bytes ride the Fs_QueueStartRead
                         * + the synchronous Fs_QueueWaitForEmpty at
                         * case 0 (map7_s01_2.c:235-237 — the walk
                         * WAITS, the write never depends on them).
                         * The table-only arm keeps the write's row
                         * resolvable; the playback skips the keyframe
                         * decode (the frozen-pose degradation — the
                         * engine's own wait made the bytes always
                         * present). The OLD skip+latch gate produced
                         * the owner's "default animations playing"
                         * symptom: a chara GLB without the map-ANM
                         * payload left the player on the base row for
                         * the WHOLE cutscene. */
                        sh1_anm_player_map_table_arm_only(mn);
                        LOG_WARN("[cutscene] map ANM %s payload not "
                               "found — the table armed from the "
                               "compiled overlay rows; the status "
                               "write LANDS (the engine's own "
                               "unconditional fb74/fc48 law); the "
                               "keyframe decode degrades to the "
                               "frozen pose\n", mn);
                    }
                }
            }
            /* W203-A: the status write ALWAYS lands (the engine's
             * unconditional fb74/fc48 write; the payload gates only
             * the clip-served trace below) */
            sh1_anm_player_set_status(status);
            if (pose) sh1_anm_player_idle_pose();
            s_cutAnimState = st;
            /* W127: the fired map status's clip — resolved from
             * the CHARA GLB's OWN animations[] field (GLB-first,
             * the owner's dedicated-field law; the armed C
             * table + the raw payload remain the runtime decode,
             * the W110-C dual law) */
            if (status >= 76 && s_cutMapAnm[0])
                sh1_anm_player_map_clip_served(s_cutMapAnm,
                                               status);
        }
        if (bySteps && cut->semPlState == 134)
            sh1_anm_player_follow(sem_slot_chara(cut, 0), 261);
    }
    sh1_perf_exit();   /* W128-F: ANIM_SCRIPT */
}

/* the DMS cutscene light's userLight takeover: the boot resolution (CLI
 * --userlight/--userlightrot > camdat light > GLB EXTRAs > the constants,
 * sh1_main.c) is snapshotted before the LIGH/L_IN stream drives the
 * carrier, and restored when the cutscene ends — the drivers' own light
 * only lives while the DMS timer runs. */
static struct {
    int   armed;               /* the DMS light drove the carrier          */
    int   mode;                /* the boot g_userLightMode                 */
    float world[3];            /* the boot g_userLightWorld                */
    float rot[3];              /* the boot g_userLightRot                  */
    int   hasRot;              /* the boot g_userLightHasRot               */
    int   line;                /* the boot g_userLightLine                 */
    /* W149: the boot bone-carrier arm state — the scripted arms NULL it
     * (the engine's map7_s02_2.c:1841-1842 class), the restore re-arms
     * (the Game_FlashlightAttribsSet class, e.g. map7_s01_2.c:461)   */
    int   boneArmed;           /* the boot g_lensFlareBoneArmed            */
} s_cutLightBoot = { 0, 0, { 0, 0, 0 }, { -15.0f, 0.0f, 0.0f }, 0, 0, 0 };

/* B4-F4: the boot-light restore, exported for the disarm/re-arm/restart
 * sites in sh1_main.c — restores the snapshotted boot resolution and
 * clears the armed flag (the DMS light only lives while the cutscene
 * runs; the old restore keyed on `p->ended` alone, which never fired for
 * the driver files before the B3-F1 end fix and never fired at all
 * after a disarm) */
void sh1_cutscene_light_restore(void) {
    if (!s_cutLightBoot.armed) return;
    s_cutLightBoot.armed = 0;
    g_userLightMode   = s_cutLightBoot.mode;
    g_userLightHasRot = s_cutLightBoot.hasRot;
    g_userLightLine   = s_cutLightBoot.line;
    for (int i = 0; i < 3; i++) {
        g_userLightWorld[i] = s_cutLightBoot.world[i];
        g_userLightRot[i]   = s_cutLightBoot.rot[i];
    }
    /* W149: the bone-carrier re-arm — the engine's cutscene-end
     * Game_FlashlightAttribsSet restore class (map7_s01_2.c:457-463:
     * LensFlare_LensFlareEnable + Game_FlashlightAttribsSet + the 0.8
     * intensity; the HIDDEN1 end map7_s02_2.c:2055 the same) restores
     * the bone pair (lightBoneCoord = playerBoneCoords[HarryBone_
     * Torso], lensFlareBoneCoord = playerBoneCoords[HarryBone_Root],
     * effects.c:214-215) after the scripted light NULLed them.      */
    sh1_lens_flare_bone_arm(s_cutLightBoot.boneArmed);
}

/* W206 (lightcon): THE FIXED-POSE / ORBIT LIGHT WRITER — the case-body's
 * own Math_Vector3Set(&g_SysWork.lightPosition, ...) + Math_SetSVectorFast
 * (&g_SysWork.lightRotation, ...) writes (the 8 fixed rows) and the
 * AMUSE1 finale orbit block (map6_s04_2.c:2682-2698) drive the SAME
 * userLight carrier the LIGH/L_IN stream drives above (mode 1, the
 * engine y-down Q12 -> glTF (x,-y,-z)/4096 map, the q3_12 angles as
 * degrees). The arm/restore discipline is the s_cutLightBoot one: the
 * first scripted write snapshots the boot resolution, the cutscene end
 * (sh1_cutscene_light_restore) puts it back. The AQRM interplay is the
 * engine's own: the fixed rows own steps < 21, the Timer3-gated LIGH
 * window (217..259) owns >= 21 — the window exit below restores, the
 * row fire re-takes. The orbit window (AMUSE1 steps 22..27) rides the
 * NO_VALUE timer: the `g_Cutscene_Timer > 0` LIGH block never runs
 * there (map6_s04_2.c:2617 sets NO_VALUE at case 21), so the orbit's
 * per-tick writes are the ONLY light writers — exactly the engine's
 * finale. Called from sh1_dms.c's row fire (one-shot) and the walk's
 * orbit tick (per-frame). */
void sh1_cutscene_light_fixed_pose(const int32_t posQ12[3],
                                   const int32_t rotQ12[3], int hasRot)
{
    if (!posQ12) return;
    if (!s_cutLightBoot.armed) {
        s_cutLightBoot.armed  = 1;
        s_cutLightBoot.mode    = g_userLightMode;
        s_cutLightBoot.hasRot  = g_userLightHasRot;
        s_cutLightBoot.line    = g_userLightLine;
        for (int i = 0; i < 3; i++) {
            s_cutLightBoot.world[i] = g_userLightWorld[i];
            s_cutLightBoot.rot[i]   = g_userLightRot[i];
        }
        /* W149: the scripted NULL arm — the engine's cutscene arms NULL
         * the bone pair before the free light drives the position (the
         * map7_s02_2.c:1841-1842 class; every scripted light arm that
         * takes the light carries it — AQRM's case-0 arm included,
         * map4_s01_2.c:853-855). */
        s_cutLightBoot.boneArmed = g_lensFlareBoneArmed;
        sh1_lens_flare_bone_arm(0);
    }
    /* the engine's NULL-bone-coord path (Gfx_FlashlightPositionUpdate
     * coord1==NULL, bodyprog_80055028.c:244-275): the raw world pose */
    g_userLightMode = 1;
    g_userLightLine = 0;
    g_userLightWorld[0] = (float)posQ12[0] / 4096.0f;
    g_userLightWorld[1] = (float)-posQ12[1] / 4096.0f;
    g_userLightWorld[2] = (float)-posQ12[2] / 4096.0f;
    if (hasRot && rotQ12) {
        g_userLightHasRot = 1;
        /* W113: the scripted rot is an AUTHORED aim (the driver writes
         * lightRotation, effects.c:211-219) — clear the GLB-default
         * flag or the beam falls back to the fixed constant. */
        sh1_user_light_rot_glb_default_set(0);
        g_userLightRot[0] = (float)rotQ12[0] * 360.0f / 4096.0f;
        g_userLightRot[1] = (float)rotQ12[1] * 360.0f / 4096.0f;
        g_userLightRot[2] = (float)rotQ12[2] * 360.0f / 4096.0f;
    }
}


/** One cutscene frame's light: sample the DMS LIGH/L_IN pair and drive the
 *  6-DOF user light exactly like the map drivers (map7_s01_2.c:450-454):
 *  position <- the LIGH entry (the NULL-bone world-light mode, the engine
 *  mode 1); aim <- the VERBATIM -ratan2/ratan2 pair in the same Q3.12
 *  domain func_8003F4DC consumes (the "Q12-angle Custom-branch aim" —
 *  the angle-distinction beam, sh_light_dir_from_rot). The engine frame is
 *  Y-down Q12 meters; the userLight carrier is glTF (x, -y, -z) meters
 *  and degrees.
 *
 * W114 (TASK-2): the per-driver LIGH WINDOW table — the decomp sweep of
 * EVERY map-overlay driver that takes over the cutscene light (every
 * Dms_CharacterTransformGet(&g_SysWork.lightPosition, ..., "LIGHT") site
 * across the src/maps tree — 17 sites, NURSE2's twin overlays counted
 * once): each driver writes the light ONLY inside its own case block's
 * timer window, and the LIGH-carrying DMS files whose drivers NEVER
 * sample the light must NOT arm at all (the old whole-window default
 * armed them for the whole playback). 26 rip DMS files carry a LIGH
 * entry; 23 of them have a driver that writes the light — the windows
 * below, verbatim rows; the other 3 (NURSE1, KITCHEN1, LOOKAR) never
 * arm (their drivers set only lightIntensity constants, never
 * lightPosition from the DMS — e.g. LOOKAR's func_800E558C,
 * map6_s04_2.c:3254+, only lightIntensity).  W176: the five END files
 * were wrongly on the never-arm list — their drivers (func_800E787C
 * ENDAA/ENDAB, func_800E86BC ENDBA/ENDBB, func_800E8D20 ENDC) run
 * inside the four ending-state wrappers whose tails call the SAME
 * shared updater Map_CutsceneObjectsUpdate (map7_s03_3.c:5561/:5591/
 * :5640/:5663), so the LIGH/L_INT pair drives the whole timeline of
 * every ending leg, exactly the LAST12-chain law. */
typedef struct {
    int lo, hi;             /* ONE verbatim window (timer rows) */
} Sh1CutLightRange;
typedef struct {
    const char *dms;
    Sh1CutLightRange win[3];
    int nWin;               /* 1..3 driver phases */
} Sh1CutLightWin;
#define SH1_CUTLIGH_HI_INF 0x7FFFFFFF   /* the driver guard has no upper bound */
static const Sh1CutLightWin s_cutLightWins[] = {
    /* NURSE2 (the Lisa death cutscene, BOTH overlays):
     * case 5 rows 60..76 (map7_s01_2.c:449 Event_CutsceneTimerAdvance
     * (Q12(10), Q12(60), Q12(76)) + the LIGHT/L_INT writes :450-454);
     * the twin map7_s02_2.c:582-590 (case 5 the same window).  Case 6
     * (row 77) restores: LensFlare_LensFlareEnable + Game_Flashlight-
     * AttribsSet + lightIntensity Q12(0.8) (map7_s01_2.c:457-463). */
    { "NURSE2", { { 60, 76 } }, 1 },
    /* AQRM: phase 2's tail only — map4_s01_2.c:1097-1103's write block
     * gated `if (g_SysWork.sysStateSteps[0] >= 21)`; case 21 sets
     * g_Cutscene_Timer3 = Q12(217.0f) (:1013) and steps 25/26 run rows
     * 217..259 (:1034/:1038).  Phase 1 (func_800D2F74, rows 0..93) and
     * steps < 21 keep the driver's FIXED light (:1009-1010/:850-852/:949-950
     * the Math_Vector3Set/Math_SetSVectorFast forms — :1074 is the
     * default case's lightIntensity Q12(1.0) restore), never the DMS LIGH. */
    { "AQRM", { { 217, 259 } }, 1 },
    /* PARK: three driver phases over the one DMS — phase 1
     * func_800E1D50 rows 0..19 (case 0 sets timer Q12(0.0f) :1947,
     * case 2 advance 0->19 :1981, the guard `g_Cutscene_Timer >=
     * Q12(0.0f)` :2001-2013); phase 2 func_800E219C rows 21..95 (case 0
     * sets timer Q12(21.0f) :2035, case 2 rows 21..68 :2049, case 4
     * 69..80 :2058, case 7 81..95 :2072 — the whole phase rides the
     * same `>= Q12(0.0f)` guard :2119-2141, so the light drives through
     * row 95, the phase's fade-out tail included; the default sets
     * NO_VALUE :2080); phase 3 MapEvent_CutsceneCybilDeath rows 96..195
     * (case 0 sets timer Q12(96.0f) :2320, case 4 96..131 :2345, case 7
     * 131..195 :2371; the guard is the STRICT `g_Cutscene_Timer >
     * Q12(96.0f)` :2402-2424 — the writes run from row 96.0x, so the
     * integer-floor window is 96, one frame past the case-0 boot).  Each
     * phase's default case restores the intensity (1.0, :2107/:2396 — phase 2
     * func_800E219C's own default at :2107; :2287 is the INTERSTITIAL
     * func_800E2724's default, not a phase driver's). */
    { "PARK", { { 0, 19 }, { 21, 95 }, { 96, 195 } }, 3 },
    /* the whole-timeline drivers — the engine's own guard is
     * `g_Cutscene_Timer >= Q12(0.0f)` (no upper bound; the write runs
     * every driver tick until the driver returns):
     *   HIDDEN1 map7_s02_2.c:2064-2080 (arm :1841-1846, 0.6)
     *   HALLWAY map7_s02_2.c:2237-2253 (guard :2237, the LIGHT/L_INT
     *          writes :2244-2245; arm :2131-2135, 0.8)
     *   DWSTWY  map3_s02_2.c:376-388 (its own D_800D1FEC timer; arm
     *          :323-327, 0.7)
     *   AQSH1   map4_s01_2.c:650-669 (guard :650, the LIGHT/L_INT
     *          writes :663-664 — the whole g_Cutscene_Timer0 span)
     *   HSPTL5  map4_s04_2.c:654-672
     *   POOL1   map5_s02_2.c:832-851 (MapEvent_KaufmannBarFightCutscene)
     *   GARAGE1 map5_s03_2.c:590-607
     *   SIP     map6_s01_2.c:580-603 (the LIGHT/L_INT writes :597-598 are
     *          NOT flag-gated — only the SIBYL/DARIA chara transforms
     *          :584-591 are)
     *   AMUSE2/AMUSE2B map6_s04_2.c:3204-3219 (func_800E3EF4, both
     *          files' own runs) */
    { "HIDDEN1", { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "HALLWAY", { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "DWSTWY",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "AQSH1",   { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "HSPTL5",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "POOL1",   { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "GARAGE1", { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "SIP",     { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "AMUSE2",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "AMUSE2B", { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    /* AMUSE1: the whole timeline past the boot frame — the guard is
     * `if (g_Cutscene_Timer > Q12(0.0f))` (map6_s04_2.c:2700-2715;
     * case 0 sets timer 0 :2463, case 2 advances 0->24 :2492 — the
     * writes run from row 0.0x, so the integer-floor window is 0, one
     * frame past the boot tick itself). */
    { "AMUSE1",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    /* the FINALE chain: LAST12 -> LAST3 -> LAST4 -> LAST5 ride ONE
     * shared per-frame updater — Map_CutsceneObjectsUpdate
     * (map7_s03_3.c:5187-5254, the single guard `g_Cutscene_Timer >=
     * Q12(0.0f)`, the light sampled from the ACTIVE DMS via
     * D_800ED230[D_800F4806]) called at the driver tail (:5525 by
     * func_800E3390, the chain driver that boots LAST12 :5307 then
     * LAST3 :5390, LAST4 :5398, LAST5 :5435).  The light drives for the
     * whole timeline of every chain leg. */
    { "LAST12",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "LAST3",   { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "LAST4",   { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "LAST5",   { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    /* W176: the five ENDING files ride the same shared updater — the
     * four ending-state wrappers (func_800E3B6C :5561, func_800E3C48
     * :5591, func_800E3D18 :5640, func_800E3E84 :5663) call
     * Map_CutsceneObjectsUpdate at their tails EVERY tick, and their
     * case bodies run the END drivers with the END file as the active
     * DMS buffer while g_Cutscene_Timer advances:
     *   ENDAA  func_800E787C :7283-7284 (D_800F4806=1, FS_BUFFER_18 =
     *          ENDAA loaded by func_800E62CC :6899) — rows 0..154
     *          (:7310/:7335/:7344/:7392)
     *   ENDAB the same driver's case 17 (:7396-7399 D_800F4806=0,
     *          FS_BUFFER_20 = ENDAB loaded :7289) — rows 0..121
     *   ENDBA func_800E86BC :7692 (D_800F4806=1, FS_BUFFER_18 =
     *          ENDBA loaded :6903) — rows 0..160 (:7708/:7714), then
     *          back at :7760 for rows 161..291
     *   ENDBB the same driver's case 4 (:7719-7721 D_800F4806=0,
     *          FS_BUFFER_20 = ENDBB loaded :7690) — rows 0..60
     *   ENDC  func_800E8D20 :7893 (D_800F4806=0, FS_BUFFER_20 = ENDC
     *          loaded by func_800E7380 :7179) — rows 0..400
     * The updater's LIGHT/L_INT writes (:5241/:5244) are NOT flag-
     * gated — the single guard is `g_Cutscene_Timer >= Q12(0.0f)`
     * (:5189), so the whole-timeline window is the verbatim law.  The
     * engine-known driver-side lightIntensity constants (e.g. ENDC's
     * Q12(0.7) at func_800E8D20 :7905) ride the W170 walk, which does
     * not cover the ending drivers yet (the documented chain-REMAINS). */
    { "ENDAA",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "ENDBA",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "ENDBB",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "ENDAB",  { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
    { "ENDC",   { { 0, SH1_CUTLIGH_HI_INF } }, 1 },
};

/* the window table lookup: the DMS's upper-cased base name.  NULL = the
 * file's driver NEVER writes the DMS light (NURSE1, KITCHEN1, LOOKAR —
 * the decomp sweep found no LIGHT write in their drivers; W176 removed
 * the five END files from this list: their ending wrappers call the
 * shared updater every tick) — never arm. */
static void cutlight_base_name(const char *path, char *out, size_t cap)
{
    out[0] = 0;
    if (!path) return;
    const char *slash = strrchr(path, '/');
#ifdef _WIN32
    { const char *bs = strrchr(path, '\\');
      if (bs && (!slash || bs > slash)) slash = bs; }
#endif
    const char *b = slash ? slash + 1 : path;
    size_t n = 0;
    while (b[n] && b[n] != '.' && n < cap - 1) {
        out[n] = (char)toupper((unsigned char)b[n]);
        n++;
    }
    out[n] = 0;
}
static const Sh1CutLightWin *cutlight_win_for(const char *dmsPath)
{
    if (!dmsPath || !dmsPath[0]) return NULL;
    char base[64];
    cutlight_base_name(dmsPath, base, sizeof(base));
    for (int i = 0; i < (int)(sizeof(s_cutLightWins) /
                               sizeof(s_cutLightWins[0])); i++)
        if (!strcmp(base, s_cutLightWins[i].dms))
            return &s_cutLightWins[i];
    return NULL;
}

/* W114: the light trace — the FOGPOC_LIGHTTRACE harness (the FOGPOC_
 * CUTTRACE precedent): the arm / window-exit / restore transitions and
 * the never-armed verdicts, one line each (the per-tick spam would be
 * thousands of lines; the transitions are the test surface). */
static int cutlight_trace_on(void) {
    const char *e = getenv("FOGPOC_LIGHTTRACE");
    return e && e[0] && e[0] != '0';
}

static void sh1_cutscene_light_tick(Sh1DmsPlayer *p)
{
    int32_t lp[3], lr[3], li[3], aim[3];
    int have = sh1_dms_light_sample(p, lp, lr, li);
    const Sh1CutLightWin *w = cutlight_win_for(p->dms.path);
    int tmu = (int)(p->timerQ12 >> 12);
    int inWin = 0;
    for (int i = 0; w && i < w->nWin; i++)
        if (tmu >= w->win[i].lo && tmu <= w->win[i].hi) { inWin = 1; break; }
    static const Sh1DmsPlayer *lastNever = NULL;   /* the trace's once-note */
    if (cutlight_trace_on() && !w && p != lastNever) {
        lastNever = p;
        LOG_INFO("[light] %s: never armed — the driver never samples the "
               "DMS light (the decomp sweep: no LIGHT write in its "
               "case blocks)\n", p->dms.path);
    }
    /* A2-F2: the scripted beam must STOP driving at `ended` — the
     * old unconditional (have & 1) kept the LIGH carrier pinned
     * forever after the driver returned (26 lit corpus files); the
     * engine's drivers stop writing the light when the driver returns
     * and WorldEnv_Update resumes. */
    if ((have & 1) && !p->ended && inWin) {
        if (!s_cutLightBoot.armed) {
            s_cutLightBoot.armed  = 1;
            s_cutLightBoot.mode    = g_userLightMode;
            s_cutLightBoot.hasRot  = g_userLightHasRot;
            s_cutLightBoot.line    = g_userLightLine;
            for (int i = 0; i < 3; i++) {
                s_cutLightBoot.world[i] = g_userLightWorld[i];
                s_cutLightBoot.rot[i]   = g_userLightRot[i];
            }
            /* W149: the scripted NULL arm — the engine's cutscene arms
             * NULL the bone pair before the free light drives the
             * position (map7_s02_2.c:1841-1842: g_SysWork.lightBoneCoord
             * = NULL; g_SysWork.lensFlareBoneCoord = NULL; the same
             * every scripted arm that takes the light), so the position
             * comes from the DMS LIGH alone (coord1 == NULL,
             * bodyprog_80055028.c:254-259). Snapshot + NULL here; the
             * restore above re-arms.                                 */
            s_cutLightBoot.boneArmed = g_lensFlareBoneArmed;
            sh1_lens_flare_bone_arm(0);
            if (cutlight_trace_on())
                LOG_INFO("[light] %s row %d: armed — the LIGH/L_IN pair "
                       "drives the light (the driver's own window)\n",
                       p->dms.path, tmu);
        }
        /* the engine's NULL-bone-coord path (Gfx_FlashlightPositionUpdate
         * coord1==NULL, bodyprog_80055028.c:244-275): the raw world pose  */
        g_userLightMode = 1;
        g_userLightLine = 0;
        g_userLightWorld[0] = (float)lp[0] / 4096.0f;
        g_userLightWorld[1] = (float)-lp[1] / 4096.0f;
        g_userLightWorld[2] = (float)-lp[2] / 4096.0f;
        if (have & 2) {
            sh1_dms_light_aim(lp, li, aim);
            g_userLightHasRot  = 1;
            /* W113 (R7 fix A): the driver WRITES lightRotation here (the
             * effects.c:211-219 class) — an AUTHORED aim, not the GLB
             * default; without clearing the flag the beam fell back to
             * the fixed SH_LIGHT_DIR_CAM_Q12 -15 deg constant and every
             * per-vertex light computed below the engine's <8 cliff =
             * the pitch-black NURSE2 frame class. */
            sh1_user_light_rot_glb_default_set(0);
            g_userLightRot[0] = (float)aim[0] * 360.0f / 4096.0f;
            g_userLightRot[1] = (float)aim[1] * 360.0f / 4096.0f;
            g_userLightRot[2] = 0.0f;   /* lightRotation.vz = 0 (the driver form) */
        }
    } else if (s_cutLightBoot.armed && (p->ended || (w && !inWin))) {
        /* the cutscene is over OR the driver's own window exited (the
         * row-77 Game_FlashlightAttribsSet class, map7_s01_2.c:461):
         * restore the boot resolution (the same restore the disarm/
         * re-arm sites call via the exported sh1_cutscene_light_restore).
         * W114: a driver that never writes the light (w == NULL) never
         * arms, so it never takes this branch either — the boot light
         * simply stands for the whole cutscene, exactly the engine's
         * own law (WorldEnv_Update keeps the room light). */
        if (cutlight_trace_on())
            LOG_INFO("[light] %s row %d: window exit — the boot light "
                   "restored (%s)\n", p->dms.path, tmu,
                   p->ended ? "ended" : "the driver's own restore row");
        sh1_cutscene_light_restore();
    }
}

/* one playback frame: advances time + turn filter, returns the camera.
 * W80: the ovr is now MUTABLE — a --cutscene boot refreshes the override's
 * eye/target/fovDeg from the DMS player every tick (the DMS camera rides
 * the same override path; no other consumer changes). */
extern void sh1_worldobj_frame_tick_bound(void);  /* sh1_worldobj.c — the gameplay-tick machine */

static CamPose playback_step(Playback *P, const CamTrack *tr, double dt,
                             float modelDiag, CamOverrideFixed *ovr) {
    if (dt > 0.1) dt = 0.1;                 /* Math.min(clock.getDelta(), 0.1) */
    if (dt < 0) dt = 0;
    double T = camtrack_cycle_duration(tr);
    if (!P->paused && dt > 0) {
        P->t += dt * P->speed;
        P->sessionT += dt * P->speed;   /* v10: monotonic — never wraps */
        if (isfinite(T) && T > 0) {
            /* v40 audit (B-B1) + the v45 editor law (F-5): camtrack.html
             * tickPlayback (:13784) — `once` clamps state.t at T, the
             * end pose HOLDS (NO setPlaying(false) since v45 F-5 — the
             * C's playback_step never pauses, only the user does);
             * loop/pingPong wrap; a static track (duration 0) takes
             * NEITHER branch (the isfinite(T) && T>0 gate; an unbounded
             * once circle is T=INFINITY, sh1_camera.c:806). The old
             * code wrapped `once` unconditionally, so every finite
             * once-track replayed in an endless loop in the engine/
             * wallpaper while the editor previewed a single pass —
             * the format doc: "loopMode: loop wraps, pingPong mirrors
             * at ends, once stops at end". Held at T, cam_phase01
             * (once, u>=1) = 1 — the end pose, exactly the editor's
             * hold. (The twin's own comments still cite the pre-split
             * monolith for this law — camtrack.html:13790's and
             * :13805-13824's stale fog_poc.c:14173/14176/14184/14187
             * anchors — that code now lives in this playback_step's
             * clamp/wrap block, sh1_playback_selfview.c:518-545; W194:
             * re-pointed after the editor's tickPlayback moved to
             * :13784.) */
            if (tr && tr->loopMode == LOOP_ONCE) {
                if (P->t >= T) P->t = T;      /* once: stop at the end */
            } else if (P->t >= T) {
                P->t = fmod(P->t, T);          /* tickPlayback wrap     */
            }
        }
        if (P->t < 0) P->t = 0;
    }
    if (ovr && ovr->useFixed) {
        CamPose boneShot;      /* W137: the UFO endings' bone-camera view */
        int haveBoneShot = 0;
        /* W80 — the DMS cutscene camera (--cutscene): the timer advances on
         * the same session tick the track clock uses (paused/scrub holds it,
         * exactly like a paused cutscene driver's Event_WaitTimer steps),
         * then the override targets are refreshed BEFORE the static branch
         * reads them. Every camera consumer (env light, snow, R2, the HUD)
         * keeps reading ovr->eye/target/fovDeg — the DMS camera is just a
         * per-tick-updating override. The apply is PURE, so it also runs at
         * dt=0 (the boot frame / a held pose = the DMS sample at timer 0).
         *
         * W90b — the cutscene frame grew the engine's own per-frame side
         * systems (the map driver's whole tick, not just the camera read):
         * the CutsceneBorder + ScreenFade state machines (Screen_Cutscene-
         * CameraStateUpdate game_sys_states.c:142 + Screen_FadeUpdate
         * game_main.c:210 — one advance per game frame), the DMS cutscene
         * LIGHT (the LIGH/L_IN entries -> the 6-DOF user light, the
         * map7_s01_2.c:450-454 driver form), and the --cutscene-dynamics
         * velocity path (the cam_mv_prm_user/deflt_watch_mv_prm system,
         * warp on the first tick only — see sh1_vcam.c's W90b block).   */
        if (ovr->cut) {
            if (!P->paused && dt > 0) {
                sh1_perf_enter(SH1_PERF_DMS_STEP);   /* W128-F: the DMS walk */
                sh1_dms_player_step(ovr->cut, dt);
                sh1_perf_exit();
                /* W183-E1c: THE GAMEPLAY-TICK EVENT MACHINE (Event_Update,
                 * events_main.c:14-213 via game_sys_states.c:197) — the
                 * playback advance is the port's gameplay tick; the dump/
                 * shot modes render only at the window's end, so the render-
                 * loop call alone armed the E-SPLIT follow-up only at the
                 * LAST frame. The arm's own ended-gate is the engine's
                 * state law (the scan runs BETWEEN cutscene fns). */
                sh1_worldobj_frame_tick_bound();
            }
            /* W106: the cutscene-audio program rides the SAME timeline
             * (the driver SFX rows' `at`/`stopAt` seconds = the
             * g_Cutscene_Timer Q12 frames / 4096 — the map event state
             * machine's own gates, e.g. HSPTL6's door Sfx_DoorOpen0 at
             * timer Q12(81.0f), map7_s00_2.c:255). Paused ticks pass
             * the SAME timer (idempotent — the fired latch holds). */
            sh1_perf_enter(SH1_PERF_CS_AUDIO);   /* W128-F: the timeline rows */
            sh1_audio_cutscene_tick((double)ovr->cut->timerQ12 / 4096.0);
            sh1_perf_exit();
            sh1_cutscene_anim_script_tick(ovr->cut);
            /* W134-A6/D1 — THE DRIVER'S PROJECTION FEED, in the engine's
             * own tick order (game_sys_states.c:119 -> :142 -> :151: the
             * map driver runs FIRST, the border update may OVERRIDE,
             * then vcExecCamera/SetGeomScreen reads what stands):
             *     vcChangeProjectionValue(Dms_CameraTargetsGet(...));
             * (map0_s00_2.c:230 — the 43/43 DMS-driver form) — the lerped
             * projectionDistance writes vc_work.geom_screen_dist BEFORE
             * the border tick below can override it with the no-flag
             * 224->377 zoom (cutscene_border.c:179-182). PURE like the
             * compose (also runs at dt=0 — the held/boot frame carries
             * the DMS sample at the current timer).
             *
             * W151-A1 (THE FEED GATE): the write stands INSIDE the
             * driver's feed block, not beside it. map0_s00_2.c:225-233 —
             *      if (g_Cutscene_Timer >= Q12(0.0f))
             *      {
             *          Dms_CharacterTransformGet(...);
             *          vcChangeProjectionValue(Dms_CameraTargetsGet(...));
             *          vcUserCamTarget(...); vcUserWatchTarget(...);
             *      }
             * so on every OTHER tick the engine writes nothing and
             * vcWork.geom_screen_dist HOLDS (A5 §4's hold law). The old
             * form sampled dms_camera_targets_get() unconditionally and
             * so diverged three ways: (a) the timer's NO_VALUE off-window
             * (`timerQ12 < 0`, e.g. GARAGE1's boot frame) wrote a
             * keyframe-0 sample where the engine still holds
             * SCREEN_GEOM_DIST; (b) the drivers WITHOUT a feed tail
             * (HIDDEN1, func_800DE1FC, map7_s02_2.c:1778-2085 — actor
             * TRS only, no Dms_CameraTargetsGet) had a DMS projection
             * written for the whole scene; (c) the END overwrote
             * vcam_cutscene_end's own vcReturnPreAutoCamWork reset
             * (vc_main.c:269, SCREEN_GEOM_DIST) IN THE SAME FRAME,
             * because sh1_dms_player_step runs before this block.
             * sh1_dms_camera_targets() returns 1 exactly on the block's
             * ticks (sh1_dms.c:7843's feedTick, and its own contract:
             * "*projOut = -1 — the feed did NOT run, the caller skips
             * the write"), so gating on it is the engine's own law. */
            {
                int32_t projPos[3], projLook[3], proj;
                if (sh1_dms_camera_targets(ovr->cut, projPos, projLook,
                                           &proj) == 1)
                    sh1_vcam_change_projection_value(proj);
            }
            if (!P->paused && dt > 0) {
                /* B3-F6: TRUNCATE like the engine's own g_DeltaTime
                 * (game_main.c:292 `Q12_MULT(526, 1063) >> 12` = 136
                 * @ 1/30) — the old +0.5 rounding made this tick 137
                 * while the DMS/ANM ticks of the SAME frame ran 136
                 * (two different values of one delta in one frame) */
                int32_t dtQ12 = (int32_t)(dt * 4096.0);
                sh1_cutscene_border_tick(dtQ12);
                sh1_screen_fade_tick(dtQ12, 0);   /* Fs_QueueGetLength() = 0: nothing loads in the PoC */
            }
            /* the cutscene END: the drivers' default-step pattern — the
             * letterbox clears once the timer clamps at the last segment
             * end.  TWO engine forms: the fade (CutsceneBorder_FadeOut-
             * Start via Event_ScreenFadeCmd, events_util.c:269 — the
             * map0_s00_2.c:217 ScreenBorders form the port fires here)
             * and the INSTANT CutsceneBorder_Reset (map3_s02_2.c:365
             * DWSTWY / map4_s01_2.c:646 AQRM; W176 remains: the per-driver
             * form choice is not yet tabled). The state-stabilized guard
             * fires it ONCE (a re-trigger would re-arm FadeOutStart and
             * pin the shade at full every tick).
             * W108: the AUDIO side rides the SAME ended edge — the engine's
             * cutscene-exit law stops the driver's own SFX loops (the
             * 1361 loop "stopped past the cutscene", map0_s00_2.c:1176
             * func_800DBE00 / :1249 WorldObjectsUpdate) + returns the map's
             * own song (SysState_Gameplay). The old form left Track3 + the
             * 1361 sounding FOREVER at the last frame — the owner's
             * "two related audio tracks together / many audio tracks
             * playing at once" family. A backward scrub (the ended flag
             * clears, sh1_dms_scrub's own re-derive) re-arms the program
             * through the replay's EventState_Initialize form. */
            if (ovr->cut->ended) {
                if (!s_csAudioEnded) {
                    s_csAudioEnded = 1;
                    sh1_cutscene_audio_end();
                    /* W148: GameState_InGame_Update case 0
                     * (game_sys_states.c:79-81) — the state-entry
                     * reveal on the return to gameplay (the engine runs
                     * it every cutscene end; the W148 fade fires leave a
                     * real black standing otherwise). */
                    sh1_gamestate_ingame_reveal();
                }
                /* W181-S2: the ended-edge PLAY-OUT poll — a dialogue XA
                 * line that outlives the cutscene keeps streaming (the
                 * engine's vblank auto-stop is sysState-independent,
                 * sd_call.c:1732-1796; the walk above still ticks the
                 * XA clock after `ended`); the deferred room restore
                 * (sh1_cutscene_audio_end) completes once the stream
                 * twin reaches None — the engine's own wait form
                 * (warm_boot.c:102-123). */
                sh1_cutscene_audio_restore_poll();
                int bs = sh1_cutscene_border_state();
                if (bs == CutsceneBorderState_FadeInStart  ||
                    bs == CutsceneBorderState_FadingIn     ||
                    bs == CutsceneBorderState_ForceShow    ||
                    bs == CutsceneBorderState_Shown)
                    sh1_cutscene_event_fade_cmd(1, 0, 2 /*ScreenBorders*/, 0);
            } else if (s_csAudioEnded) {
                s_csAudioEnded = 0;
                sh1_cutscene_audio_rearm(ovr->cut->dms.path);
            }
            sh1_cutscene_light_tick(ovr->cut);
            if (ovr->cutDynamics) {
                /* W90b --cutscene-dynamics: the camera rides the engine's
                 * own per-tick law (vcUserCamTarget/vcUserWatchTarget ->
                 * vcExecCamera — W134-A6/D3, the 43/43 drivers' form on
                 * the FEED ticks). The targets are already in the ENGINE
                 * frame (Q12, y-down) — the vcam runs natively there.
                 *
                 * W155 (audit step 1) — THE DYNAMICS-PATH BYPASS: the old
                 * form called the RAW dms_camera_targets_get UNCONDITION-
                 * ALLY, skipping the camSet/camShift/DMS-off law entirely
                 * (the audit W155-6 finding 1): (a) the off-window ticks
                 * (`timerQ12 < 0`, e.g. GARAGE1's boot frame) hard-glued a
                 * keyframe-0 sample where the engine's samplers FREEZE
                 * behind the driver's own `g_Cutscene_Timer >= Q12(0.0f)`
                 * gate (map0_s00_2.c:226 — the DMS-off sentinel, A1 §6
                 * D-10); (b) the fnGroups WITHOUT the feed tail (HIDDEN1,
                 * func_800DE1FC, map7_s02_2.c:1778-2085 — actor TRS only,
                 * no Dms_CameraTargetsGet) got the DMS sample written for
                 * the whole scene where the engine writes NOTHING (the
                 * scripted camera or the hold owns); (c) the camShift rows
                 * (the UFO3 -20 m X family, map5_s01.c:1048-1049) never
                 * applied to the camera pair; (d) the camSet latch (the
                 * scripted constants, semCamArmed) never served.
                 * The fix is the one-line swap the audit pinned — route
                 * through sh1_dms_camera_targets(), mirroring the W151-A1
                 * feed-gate form at :561 above (the SAME accessor the
                 * compose path sh1_dms_player_apply already routes
                 * through, W135-A2):
                 *   src 1 = the DMS-feed tick — the sample + camShift, the
                 *           hard-glue (the drivers' 43/43 warp=true form);
                 *   src 2 = the SCRIPTED camera (the camSet latch) — the
                 *           constants, the warp flag PER SOURCE (audit
                 *           step 2: semCamWarp — the row's own warp_cam_f;
                 *           warp=false is the scripted-blend GLIDE family,
                 *           vcRenewalCamData's non-warp branch vc_main.c:
                 *           2575-2589 through the cam_mv_prm_user/
                 *           deflt_watch_mv_prm spring — events_util.c:645/
                 *           :712's own law; warp=true keeps the hard-glue);
                 *   src 0 = the HOLD — neither source wrote this tick:
                 *           no target write, only vcExecCamera on the
                 *           standing vcWork state (the engine's §A5:4
                 *           hold law — the user targets stay armed,
                 *           nothing moves them). */
                int32_t camTgt[3] = {0, 0, 0}, watchTgt[3] = {0, 0, 0};
                int32_t projUnused;
                int src = sh1_dms_camera_targets(ovr->cut, camTgt,
                                                 watchTgt, &projUnused);
                if (getenv("FOGPOC_POSEDUMP"))
                    fprintf(stderr, "[tgt] src=%d tQ12=%d cam=(%d,%d,%d) watch=(%d,%d,%d)\n",
                            src, ovr->cut->timerQ12, camTgt[0], camTgt[1], camTgt[2],
                            watchTgt[0], watchTgt[1], watchTgt[2]);
                if (!vcam_cutscene_booted())
                    /* the boot at the first tick's OWN camera target when
                     * a source owns it; on a HOLD tick (src 0 — e.g. the
                     * off-window boot frame) the map-load pose (the origin
                     * carrier vcSetFirstCamWork leaves, zeroed) — the
                     * engine's pre-target state; the first target-writing
                     * tick snaps everything anyway (VC_WARP_* on src 1/2
                     * with warp=true, or the spring's first convergence
                     * on the glide) */
                    vcam_cutscene_boot(camTgt);
                int warp;
                if (src == 1)
                    warp = 1;   /* W134-A6/D3: the feed's 43/43 form */
                else if (src == 2)
                    /* W155 (audit step 2): the camSet row's own warp —
                     * semCamWarp (sem_cam_fire's latch, sh1_dms.c:3342/
                     * :3355 — written since W135, NEVER READ until now).
                     * The corpus's DMS camSet rows are all warp=1 (the
                     * compiled/embed tables); the 31 warp=false census
                     * sites are the non-DMS room-event family — but a
                     * warp=false row now GLIDES through the vcam spring
                     * instead of teleporting, exactly the engine's law */
                    warp = ovr->cut->semCamWarp;
                else
                    warp = -1;  /* the hold: exec-only (see the tick's
                                 * own doc in sh1_vcam.c) */
                CamPose cp;
                memset(&cp, 0, sizeof(cp));
                if (!vcam_cutscene_tick(camTgt, watchTgt,
                                        (!P->paused && dt > 0) ? dt : 0.0,
                                        warp,
                                        &cp)) {
                    /* never reached (booted above); keep the pure fallback */
                    sh1_dms_player_apply(ovr->cut, ovr);
                } else {
                    /* W134-A6/D1 — the CONSUMER: the drivers'
                     * vcChangeProjectionValue(Dms_CameraTargetsGet(...))
                     * wrote the base value BEFORE the border tick; the
                     * no-flag border tick may have overridden it with
                     * SCREEN_GEOM_DIST + Q12_MULT(377 - SCREEN_GEOM_DIST,
                     * shade) (cutscene_border.c:179-182). The engine's
                     * SetGeomScreen(vcWork.geom_screen_dist) (vc_main.c:
                     * 314) renders with whatever STANDS — the live value,
                     * fovDeg = 2*atan(112/dist). */
                    cp.fovDeg = sh1_vcam_cutscene_projection_fov();
                    ovr->eye = cp.pos;
                    ovr->target = cp.ev.lookAt;
                    ovr->fovDeg = cp.fovDeg;
                    /* B3-F3: the actor/anim tick must run on the dynamics
                     * path too — the early `return cp` used to skip
                     * sh1_chara_tick entirely (Harry froze at the boot
                     * pose while the camera flew the track; the engine's
                     * own frame order runs Dms_CharacterTransformGet/
                     * the chara update regardless of the camera mode,
                     * map0_s00_2.c:226-233) */
                    sh1_perf_enter(SH1_PERF_CHARA_TICK);   /* W128-F */
                    sh1_chara_tick((!P->paused && dt > 0) ? dt : 0.0,
                                   ovr->cut);
                    sh1_perf_exit();
                    return cp;
                }
            }
            sh1_perf_enter(SH1_PERF_DMS_APPLY);   /* W128-F: the camera compose */
            sh1_dms_player_apply(ovr->cut, ovr);
            sh1_perf_exit();
            /* W134-A6/D1 — the CONSUMER (the default render path): the
             * engine's vcExecCamera reads the CURRENT vcWork.geom_screen_
             * dist (SetGeomScreen, vc_main.c:314) — the DMS lerp's write
             * (above) or the border tick's no-flag zoom override
             * (cutscene_border.c:179-182), whichever ran last in the
             * engine's tick order. sh1_dms_player_apply composed the fov
             * from its own DMS sample (sh1_dms.c:3370-3372) — the live
             * projection REPLACES it, keeping the exact fov formula
             * (2*atan(112/projDist)) but feeding it the live value: a
             * no-flag letterbox cutscene renders at 224+(377-224)*shade
             * (fov breathing 53.1° -> 33.1°) instead of the DMS distance,
             * exactly the engine's law (A5_camera.md §3.2). */
            ovr->fovDeg = sh1_vcam_cutscene_projection_fov();
            /* W137: THE BONE-CAMERA SHOTS — while the case calls
             * Vc_SetLookAtMatFromBoneCoord (UFO1-5 case 8, e.g.
             * map1_s03.c:1531-1536), vcSetDataToVwSystem pushes that
             * matrix instead of the camera built from the targets
             * (vc_main.c:149-162, :2901-2905): Harry's head's own
             * orientation at the scripted position. Read before the chara
             * tick below — the driver runs before Player_Update, so it
             * sees last frame's head. */
            int32_t shotQ12[3];
            if (sh1_dms_bone_camera_at(ovr->cut, shotQ12) &&
                sh1_vcam_bone_camera_pose(shotQ12, &boneShot)) {
                boneShot.fovDeg = ovr->fovDeg;
                ovr->eye = boneShot.pos;
                ovr->target = v3_add(boneShot.pos, boneShot.forward);
                haveBoneShot = 1;
            }
        }
        /* W94-F2: the cutscene CHARA tick - the same session tick the DMS
         * timer steps on (after it: the chara's Dms_CharacterTransformGet
         * reads the stepped timer, exactly the driver order map0_s00_2.c:
         * 216->229); the ANM advances with the same g_DeltaTime grid
         * (136 @ 1/30, 273 on the 2-tick stall frames), and the bone
         * write also runs at dt=0 (the anim ALWAYS runs - the Creeper
         * discipline creeper.c:24-31; the t=0 boot frame must render the
         * kf-0 pose). Paused = dt 0 (the scrub hold, like the DMS timer).
         * The TRS source: the DMS entry when paired, else the room's
         * charaSpawn / --chara-pos. */
        sh1_perf_enter(SH1_PERF_CHARA_TICK);   /* W128-F: the ANM + skin write */
        sh1_chara_tick((!P->paused && dt > 0) ? dt : 0.0,
                       ovr->cut ? ovr->cut : NULL);
        sh1_perf_exit();
        /* fixed debug camera: the POSE bypasses the track, but the SESSION
         * CLOCK still advances (v6 fix). The engine runs Gfx_EffectsUpdate
         * (the flashlight ramp) and the particle system on the GAME CLOCK
         * regardless of where the camera pose comes from; v5 froze P->t
         * here, which (a) hung the --shot fast-forward loop forever under
         * --cam and (b) froze the env/snow simulation at its boot state
         * (the flashlight never ramped up with a fixed camera).           */
        /* W171: the bone-matrix tick's pan basis needs no staging here:
         * sh1_vcam_bone_camera_pose runs vc_set_data_to_vw_system's
         * updateLookAtMat push itself (vc_main.c:2901-2905), which stages
         * the lookAtMat first column (sh1_vcam.c, W171). */
        if (haveBoneShot) return boneShot;   /* the full matrix, roll too */
        CamPose cp;
        memset(&cp, 0, sizeof(cp));
        cp.pos = ovr->eye;
        /* V51 C-F1: the engine's own chain (was the float quat_from_lookat) */
        cp.q = clk_engine_lookat_quat(ovr->eye, ovr->target);
        cp.fovDeg = ovr->fovDeg;
        v3 X, Y, Z;
        quat_axes(cp.q, &X, &Y, &Z);
        /* W171: THE PAN BASIS (the W80 compose twin of vc_set_data_to_
         * vw_system's vwSetViewInfoDirectMatrix push, vc_main.c:2904/
         * :2926/:2930): stage THIS tick's view column so the NEXT
         * tick's positional fires pan by it (the engine order — the
         * driver walk's Sfx_WithFlagsPlay runs before
         * vcMoveAndSetCamera, game_sys_states.c:151). cp.q's X axis is
         * the GLB-frame right axis S*col0 (clk_engine_lookat_quat step
         * 5, sh1_camera.c) — unreflect (x,-y,-z) back to the engine
         * first column Vc_StereoBalanceGet dots against (vc_util.c:
         * 384-386). The dynamics (--cutscene-dynamics) compose stages
         * via vc_set_data_to_vw_system instead (vcExecCamera ran). */
        sh1_audio_sfx_listener_view((double)X.x, (double)-X.y,
                                    (double)-X.z);
        cp.forward = v3_scale(Z, -1.0f);
        return cp;
    }
    /* W94-F2: the chara tick on the non-fixed track path too (the
     * standalone --chara render with a camtrack camera) */
    sh1_perf_enter(SH1_PERF_CHARA_TICK);   /* W128-F */
    sh1_chara_tick((!P->paused && dt > 0) ? dt : 0.0, NULL);
    sh1_perf_exit();
    sh1_perf_enter(SH1_PERF_CAM_TRACK);   /* W128-F */
    CamPose camCp = cam_update_track(&P->turn, tr, P->t,
                                     (!P->paused && dt > 0) ? dt : 0.0,
                                     modelDiag);
    sh1_perf_exit();
    return camCp;
}

/* ==================================================================== */
/* v23: THE ENGINE SELF_VIEW SYSTEM — the "R2 camera view"               */
/*                                                                      */
/* The engine's first-person "look around from Harry's perspective":     */
/* the VIEW button (settings_reset.c config 0: .view = L2; the user's    */
/* "R2" — the PoC exposes the binding as a configurable key) held with   */
/* the options-screen "Extra View Mode: Self_View" ON enters             */
/* VC_MV_SELF_VIEW (vcRetCurCamMvType 0x80081428). Everything below is   */
/* the verbatim engine pipeline in the engine's own fixed point          */
/* (Q19.12 lengths, Q3.12 angles 4096=360deg, g_DeltaTime=136):          */
/*                                                                      */
/*  - vcMakeIdealCamPosByHeadPos 0x800839CC (extraViewMode branch):      */
/*      cam = head + 0.18m @ (eyeYaw+140deg), y = head_y + 0.07 (y-down) */
/*  - vcSetFlagsByCamMvType: SELF_VIEW sets VC_WARP_CAM_F|CAM_TGT_F      */
/*      EVERY tick -> the camera is HARD-GLUED to the ideal position     */
/*      (the vcRenewalCamData velocity model never runs in self view);   */
/*      WARP_WATCH_F on the entry edge only. On release the engine sets  */
/*      NO warp flag (vcSetFlagsByCamMvType, vc_main.c:759-788) — the    */
/*      camera carries through the road-camera velocity model. The PoC   */
/*      implements the SNAP (the vcReturnPreAutoCamWork(true) WARP form, */
/*      see the RELEASE comment in r2view_tick); the glide-back          */
/*      machinery below (R2_TGT_R/R2_CAM_* + R2View.returning) is DEAD,  */
/*      never wired (V45 E-7).                                           */
/*  - vcMakeFarWatchTgtPos 0x800832B4: target 10m (VC_AREA_WIDE town)    */
/*      ahead of the body at eyeYaw, y = root + 0.8m (root = top-1.7m).  */
/*  - vcRetSelfViewEffectRate 0x800818D4: Q8(16)=4096 full; falloff      */
/*      0.5m..1.2m cam-to-head, 2m..4m enemy (no enemies in the PoC).    */
/*  - vcMixSelfViewEffectToWatchTgtPos 0x80082DF8 — THE RESTRICTED PAN:  */
/*      vertical_angle = atan2(-dy, xz) clamped +/-70deg; Idle-branch    */
/*      yaw correction |d|>4deg -> sign*(((|d|-4deg)>>3)+4deg) (dead     */
/*      zone + 1/8 slope: an 82deg head sweep compresses to ~14deg of    */
/*      view pan — the authentic "look around SLIGHTLY"); pitch:         */
/*      headPitch - 8deg + vertical/2; FINAL pitch clamp +/-80deg.       */
/*      [Interpretation note, documented: the engine's LookAround anim   */
/*      branch adds +30deg to compensate that anim's -25deg-mean head    */
/*      sweep; the PoC's input head is zero-mean at rest, so the plain-   */
/*      standing IDLE branch is used — no double compensation. All       */
/*      constants verbatim.]                                             */
/*  - HEAD PAN BOUNDS from the ripped HB_BASE.ANM (DATA, not invented):  */
/*      HarryAnim_LookAround kf 248..320, head-bone LOCAL matrices       */
/*      (int8<<5 Q12) -> vwMatrixToAngleYXZ (vw_calc.c:239-262): yaw     */
/*      [-81.81deg, +18.86deg] (an ASYMMETRIC sweep — the far-left look  */
/*      and the slight-right one; W194 P3-5), pitch [-7.7deg,           */
/*      +7.7deg]; engine q3_12 yaw [-930, +214], mirrored into this      */
/*      y-up input frame as [-214, +930], pitch [-87, +87] -> the        */
/*      round-up 88 (tools/anm_head_bounds.py). Input beyond the bound   */
/*      CLAMPS.                                                          */
/*  - Input pan rate: g_VBlanks * V_BLANKS_MULT(11) = 22 q3_12/tick      */
/*      (~58deg/s) — the engine's own held-button camera-angle pan       */
/*      (vcSetRefPosAndSysRef2CamParam, vc_util.c:216).                  */
/*  - View-angle interpolation: vwRetNewAngSpdToTargetAng on             */
/*      self_view_watch_mv_prm {accel_x 1.68, accel_y 3.08, max 0.44,    */
/*      1.4} blended from deflt_watch_mv_prm {1.2, 2.2, 0.22, 0.7} by    */
/*      the effect rate (vcGetUseWatchAndCamMvParam 0x80084A34).         */
/*  - vcSetDataToVwSystem 0x80085884 + vcCamMatNoise 0x80085A7C: the     */
/*      handheld wobble — vy: w2 [cos(40deg/s)+cos(-160deg/s)]/2,        */
/*      vx: w4 [cos(50deg/s)+cos(80deg/s)]/2 on vcSelfViewTimer (the     */
/*      angle terms are implemented verbatim; the engine's six w12       */
/*      matrix-element terms are applied to the camera right/up basis    */
/*      rows and carried into the SUBMITTED basis (V46 K1-F3): both     */
/*      noised rows survive the Gram-Schmidt re-orthonormalization      */
/*      and reach the pose via the Shepperd basis->quat conversion      */
/*      (the pure-shear part is beneath the GTE snap at 320x224).       */
/*  - extraViewCtrl Normal/Reverse (savegame.h:128): Normal = self view  */
/*      while the button is held; Reverse = self view unless held.       */
/*  - Vc_IsInSelfViewRestrictedZone 0x8008150C: THR x[201.8,230.0]       */
/*      z[-92,-68] disables the view (map-override hook structured per   */
/*      the engine's map switch; the PoC room IS THR).                   */
/*                                                                      */
/* While ACTIVE the rendered pose replaces the camtrack pose (the track  */
/* camera is the "body"/Harry anchor); the env light + snow follow the   */
/* self-view camera exactly like the engine (the light anchors to the    */
/* active camera). The non-active path is bit-identical to v22.          */
/* ==================================================================== */

/* engine fixed-point helpers (Q19.12 length, Q3.12 angle: 4096=360deg) */
#define R2_Q12(x)     ((int32_t)llround((double)(x) * 4096.0))
#define R2_ANG(deg)   ((int32_t)llround((double)(deg) / 360.0 * 4096.0))
#define R2_MUL(a, b)  ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> 12))
#define R2_ANGNORM(a) ((int32_t)((int32_t)(((uint32_t)((int32_t)(a))) << 20) >> 20))  /* (a<<20)>>20 signed-wrap; the signed <<20 is UB (w62-B F1) — the unsigned-shift idiom keeps the exact bit pattern */

/* engine constants (every value is the truncated fixed-point the engine
 * compiles to — Q12(x) = (s32)(x*4096), Q12_ANGLE(deg) = (s32)(deg/360*4096)) */
#define R2_DT_Q12          136    /* g_DeltaTime @ interval 2: vCount 526 hblanks
                                     * H_BLANKS_Q12_TO_SEC_SCALE(1063) >> 12
                                     * (game_main.c:287, H_BLANKS_PER_TICK=263) */
#define R2_HEAD_DIST       737    /* Q12_ANGLE(64.8f): 0.18m head offset       */
#define R2_HEAD_ANG        1592   /* Q12_ANGLE(140.0f): extraViewMode ON       */
#define R2_HEAD_Y          286    /* Q12(0.07f): below-head y-down            */
#define R2_TOP_Y           6963   /* Q12(1.7f): hero_top offset (vc_util.c:129) */
#define R2_WATCH_Y         3276   /* Q12(0.8f): far-watch above root           */
#define R2_FAR_WIDE        40960  /* Q12(10.0f): VC_AREA_WIDE town             */
#define R2_FAR_SMALL       22528  /* Q12(5.5f): VC_AREA_SMALL                  */
#define R2_FAR_TINY        11468  /* Q12(2.8f): VC_AREA_TINY                   */
#define R2_EFF_MAX         4096   /* Q8(16.0f) == Q12(1.0): full effect rate   */
#define R2_EFF_OTHER       1433   /* Q8(5.6f): through-door partial rate       */
#define R2_DIST_FULL       2048   /* Q12(0.5f): full-rate cam-to-head dist     */
#define R2_DIST_ZERO       4915   /* Q12(1.2f): zero-rate cam-to-head dist     */
#define R2_NEAR_FULL       16384  /* Q12(4.0m): full-rate enemy dist           */
#define R2_NEAR_ZERO       8192   /* Q12(2.0m): zero-rate enemy dist           */
#define R2_YAW_DEAD        45     /* Q12_ANGLE(4.0f): idle dead zone           */
#define R2_PITCH_IDLE     91      /* Q12_ANGLE(8.0f): idle pitch offset        */
#define R2_VANG_CLAMP     796     /* Q12_ANGLE(70.0f): vertical clamp —
                                     * (s32)(70/360*4096) = (s32)796.44 = 796
                                     * (v43 E18-6: was 797, llround — the
                                     * engine truncates; 1 q3_12 = 0.088deg) */
#define R2_PITCH_CLAMP    910     /* Q12_ANGLE(80.0f): final pitch clamp       */
#define R2_PAN_RATE       22      /* g_VBlanks(2) * V_BLANKS_MULT(11)/tick     */
/* DEAD (V45 E-7): the release glide-back machinery (cam_mv_prm_user
 * {accel 10/3, max 6/2} + R2_TGT_R arrival radius) — zero uses; the
 * release implements the snap (see r2view_tick's RELEASE comment).
 * Engine constants kept for documentation only.                        */
#define R2_TGT_R          410     /* Q12(0.1f): chase arrival radius           */
#define R2_CAM_ACCEL_XZ   40960   /* Q12(10.0f) cam_mv_prm_user.accel_xz       */
#define R2_CAM_ACCEL_Y    12288   /* Q12(3.0f)  .accel_y                      */
#define R2_CAM_MAX_XZ     24576   /* Q12(6.0f)  .max_spd_xz                   */
#define R2_CAM_MAX_Y      8192    /* Q12(2.0f)  .max_spd_y                    */
#define R2_CAM_DEC_XZ     16384   /* accel_xz*0.4 (Q12)                       */
#define R2_CAM_DEC_Y      12288   /* accel_y*1.0 (Q12)                        */
#define R2_CAM_DEC_SIDE   49152   /* Q12(12.0f) deceleration side accel       */
/* head-pan bounds from HB_BASE.ANM (HarryAnim_LookAround kf 248..320) —
 * W194 (P3-5): the measured range is ASYMMETRIC, not a +/- magnitude
 * bound. The ripped data (tools/anm_head_bounds.py, re-derived this
 * wave): the head-bone local yaw sweeps [-930, +214] q3_12 in the
 * ENGINE's y-down frame ([-81.81deg, +18.86deg] — Harry's LookAround
 * turns the head far LEFT and only slightly RIGHT; the anim IS the
 * bound — the engine's pan keys scrub within the keyframe range, they
 * never drive a free yaw). The PoC's input headYaw is the MIRRORED
 * engine yaw (the y-up view basis, V45 K1-F1: inL -> +dy), so the
 * reachable range here is [-214, +930]: +930 = the far-left sweep
 * (inL), -214 = the slight-right one (inR). The old symmetric +/-932
 * let the RIGHT pan sweep 932 q3_12 (82deg) where the engine's data
 * reaches 214 (18.86deg) — 4.4x the engine's right-pan range.       */
#define R2_HEAD_YAW_MAX   930     /* the MEASURED engine extreme (the raw
                                     * data grid value; the old 932 was the
                                     * 82deg round-up — 2 q3_12 past the
                                     * data) — the + bound (the far-left
                                     * sweep, mirrored)                     */
#define R2_HEAD_YAW_MIN   (-214)  /* the measured engine +214 extreme
                                     * (the slight-right sweep), mirrored */
#define R2_HEAD_PITCH_MAX 88      /* the measured +/-7.7deg = 87.59 q3_12,
                                     * round-up 88 (the trunc value is 87,
                                     * the raw data grid extreme)           */
/* self_view_watch_mv_prm / deflt_watch_mv_prm (vc_main.c:31-44) */
#define R2_WA_X_SV        6881    /* Q12(1.68) ang_accel_x */
#define R2_WA_Y_SV        12615   /* Q12(3.08) ang_accel_y */
#define R2_WS_X_SV        1802    /* Q12(0.44) max_ang_spd_x */
#define R2_WS_Y_SV        5734    /* Q12(1.4)  max_ang_spd_y */
#define R2_WA_X_D         4915    /* Q12(1.2)  */
#define R2_WA_Y_D         9011    /* Q12(2.2)  */
#define R2_WS_X_D         901     /* Q12(0.22) */
#define R2_WS_Y_D         2867    /* Q12(0.7)  */
/* vcAdjCamOfsAngByOfsAngSpd deceleration multipliers (vc_main.c:2858-2860) */
#define R2_WDEC_X(a)      R2_MUL((a), 32768)   /* ang_accel_x*8.0  */
#define R2_WDEC_Y(a)      R2_MUL((a), 12288)   /* ang_accel_y*3.0  */

/* engine ratan2: the libkmath integer atan2 returns q3_12 on the 4096
 * circle; this port computes atan2f on the Q12 inputs and truncates to
 * the same grid (sub-unit difference; downstream consumers are the
 * rate-limited smooth trackers, so it washes out — same boundary policy
 * the PoC uses everywhere while keeping ALL internal arithmetic fixed)  */
static int32_t r2_ratan2(int32_t y, int32_t x) {
    if (x == 0 && y == 0) return 0;
    double a = atan2((double)y, (double)x);
    int32_t r = (int32_t)(a / (M_PI * 2.0) * 4096.0);
    /* SIGNED normalization to [-2048, 2047] (Q12_ANGLE_NORM_S) — the
     * unsigned 0..4095 wrap would corrupt every downstream comparison
     * (clamps, dead zones) and the additive angle arithmetic          */
    return R2_ANGNORM(r);
}

/* vcCamMatNoise 0x80085A7C: (cos(spd1*t) + cos(spd2*t))/2 * weight.
 * v43 (E18-3): FP_RADIAN semantics corrected — fixed_point.h:510-512 is
 *   (s32)((wrap(rad) * (FP_PI/PI)) * ((rad<0 || rad>=PI) ? 1.0f : 2.0f))
 * with FP_PI = 0x5000/2 = 10240: angles in [0,pi) are DOUBLED and
 * negatives wrap to 2*PI-|rad| (x1) — NOT the linear rad*20480/(2*PI) the
 * old comment claimed (self-demonstrating: FP_RADIAN(PI/2)==FP_RADIAN(PI)
 * == 10240). t = vcSelfViewTimer in Q12 SECONDS.                        */
static int32_t r2_cam_mat_noise(int32_t noise_w, int32_t ang_spd1,
                                int32_t ang_spd2, int32_t tQ12) {
    /* v43 (E18-2): the engine is Math_Cos + Math_Cos (vc_main.c:2938) —
     * the first term was sin, a 90-deg phase shift (sin x = cos(x-1024)
     * on the 4096 circle) of every channel's first oscillator.         */
    int32_t n = sh_math_cos(R2_MUL(ang_spd1, tQ12)) +
                sh_math_cos(R2_MUL(ang_spd2, tQ12));
    n >>= 1;
    return R2_MUL(noise_w, n);
}
/* the engine's exact noise speeds (vcSetDataToVwSystem vc_main.c:2910-2920,
 * FP_RADIAN args — every value re-derived in float32 through the real
 * fixed_point.h:510 macro: [0,PI) doubled, negatives wrapped, (s32) trunc) */
#define R2_NS1_VX  5688   /* FP_RADIAN((PI/18)*5)   50deg, doubled  */
#define R2_NS2_VX  9102   /* FP_RADIAN((PI/9)*4)    80deg, doubled  */
#define R2_NS1_VY  4551   /* FP_RADIAN((PI/9)*2)    40deg, doubled  */
#define R2_NS2_VY  11377  /* FP_RADIAN((PI/9)*-8) -160deg, wrapped  */
#define R2_NS_M00  7964   /* FP_RADIAN((PI/18)*7)   70deg, doubled  */
#define R2_NS_M01  10240  /* FP_RADIAN(PI)          180deg          */
#define R2_NS_M02  6826   /* FP_RADIAN(PI/3)         60deg, doubled */
#define R2_NS_M10  5688   /* FP_RADIAN((PI/18)*5)   50deg, doubled  */
#define R2_NS_M11  4551   /* FP_RADIAN((PI/9)*2)    40deg, doubled  */
#define R2_NS_M12  7395   /* FP_RADIAN((PI/36)*13)  65deg, doubled  */
#define R2_NS_M1X  10808  /* FP_RADIAN((PI/18)*-17)-170deg, wrapped */

/* the R2 (self) view state — engine VC_WORK subset + input model */
typedef struct {
    int featureOn;      /* "Extra View Mode: Self_View" (HUD Y / --r2view) */
    int viewCtrl;       /* extraViewCtrl: 0 Normal (while held), 1 Reverse */
    int held;           /* view-button held THIS tick (VC_PRS_F_VIEW_F)    */
    int prevHeld;       /* held LAST tick (VC_OLD_PRS_F_VIEW_F)            */
    int inL, inR, inU, inD;   /* pan-key states (the "D-pad")             */
    int active;         /* currently in SELF_VIEW                          */
    int returning;      /* DEAD (V45 E-7): never set to 1 — no glide-back
                         * is implemented; the release is the snap
                         * (r2view_tick's RELEASE comment).             */
    /* head-look input (the "head bone" offsets driven by the pan keys)   */
    int32_t headYaw;    /* q3_12, + = right of body forward, clamped +/-932 */
    int32_t headPitch;  /* q3_12, + = up, clamped +/-88                     */
    /* self-view camera state (engine fixed point, Q12 meters)            */
    int32_t camPos[3], camTgt[3], camVelo[3];
    int32_t watchTgt[3];
    int32_t viewYaw, viewPitch;      /* current view angles (q3_12)        */
    int32_t viewSpdY, viewSpdX;      /* vwRetNewAngSpdToTargetAng speeds   */
    int32_t selfViewTimer;           /* vcSelfViewTimer, Q12 seconds       */
    int32_t mvSpd;                   /* chara_mv_spd (Q12 m/s) — anchor    */
    int32_t prevHead[3];             /* last tick's head pos (Q12), for    */
    int hasPrevHead;                 /*   the per-tick displacement speed  */
    int32_t effRate;                 /* last effect rate (HUD/debug)       */
    int32_t farDist;                 /* active far-watch distance (HUD)    */
    int restricted;                  /* in the THR self-view restricted zone */
    char viewKey;                    /* the view-button key (default V)    */
    /* W194 (P2-1): the LIM_UP far-view clamp's road context — the engine
     * resolves the near road from the character position EVERY vcExecCamera
     * tick (vc_main.c:320/:833) and gates the SELF_VIEW watch clamp on its
     * VC_RD_LIM_UP_FAR_VIEW_F flag (vc_main.c:348-352). roads = the booted
     * GLB's SH1X.cameras.zones table (NULL: no table — the clamp stays
     * disarmed, the pre-W194 behavior); roadWork carries the resolve's
     * hysteresis (cur_near_road) across ticks exactly like the game's one
     * vcWork, and travels with R2View copies (Vr = A.r2); mvAngY is the
     * movement heading in ENGINE q3_12 — the >1 cm motion gate below keeps
     * the last heading while the anchor stands still (the player-state law,
     * the same rule vcam_zone_flare_follow mirrors).                       */
    const VcRoadData *roads;         /* SH1X.cameras.zones (may be NULL)   */
    VcWork   roadWork;               /* the resolve's persistent state     */
    int32_t  mvAngY;                 /* last movement heading (engine q3_12) */
} R2View;

static void r2view_reset(R2View *V) {
    memset(V, 0, sizeof(*V));
    V->featureOn = 1;          /* the feature the user asked to see        */
    V->viewCtrl = 0;           /* Normal (self view while held)            */
    V->viewKey = 'V';
    V->farDist = R2_FAR_WIDE;
}

/* the engine Idle-branch yaw correction (vcMixSelfViewEffectToWatchTgtPos,
 * ANIM_STATUS(HarryAnim_Idle) case): dead zone 4deg, then 1/8 slope      */
static int32_t r2_idle_yaw_correct(int32_t delta) {
    int32_t absd = delta < 0 ? -delta : delta;
    int32_t corrected;
    if (absd > R2_YAW_DEAD) {
        corrected = ((absd - R2_YAW_DEAD) >> 3) + R2_YAW_DEAD;
        if (delta < 0) corrected = -corrected;
    } else {
        corrected = delta;
    }
    return corrected;
}

/* vwRetNewVelocityToTargetVal, verbatim fixed point (vw_calc.c:128 —
 * NO address tag in the decomp; 0x8004914C is vwLimitOverLimVector's,
 * vw_calc.c:80 — don't chase the wrong function).
 * v43 (E18-1): the deceleration cap is MIN(spd_lim, new_spd) on the
 * positive branch / MAX(-spd_lim, new_spd) on the negative — the engine
 * keeps new_spd only when spd_lim >= new_spd (vw_calc.c:151-168); the
 * old inverted comparison made it a floor (MAX) and could exceed
 * max_spd since spd_lim = dec*|diff| is unbounded.                       */
static int32_t r2_vel_to_target(int32_t now_spd, int32_t pos, int32_t tgt,
                                int32_t accel, int32_t max_spd,
                                int32_t dec_lim_spd, int32_t dtQ12) {
    int32_t pos_diff = tgt - pos;
    int32_t new_spd;
    if (pos_diff >= 0)
        new_spd = now_spd + R2_MUL(accel, dtQ12);
    else
        new_spd = now_spd - R2_MUL(accel, dtQ12);
    if (new_spd > max_spd) new_spd = max_spd;
    if (new_spd < -max_spd) new_spd = -max_spd;
    int32_t abs_diff = pos_diff < 0 ? -pos_diff : pos_diff;
    int32_t spd_lim = R2_MUL(dec_lim_spd, abs_diff);
    if (pos_diff >= 0) {
        int32_t r = spd_lim; if (r >= new_spd) r = new_spd; /* min(spd_lim,new) */
        new_spd = r;
    } else {
        int32_t r = -spd_lim; if (r < new_spd) r = new_spd; /* max(-spd_lim,new) */
        new_spd = r;
    }
    return new_spd;
}

/* vwRetNewAngSpdToTargetAng 0x80049464 (angle-space wrapper) */
static int32_t r2_ang_spd_to_target(int32_t now_spd, int32_t now_ang,
                                    int32_t tgt_ang, int32_t accel,
                                    int32_t max_spd, int32_t dec_lim_spd,
                                    int32_t dtQ12) {
    return r2_vel_to_target(now_spd, 0, R2_ANGNORM(tgt_ang - now_ang),
                            accel, max_spd, dec_lim_spd, dtQ12);
}

/* Vc_IsInSelfViewRestrictedZone 0x8008150C — the THR branch (this room) */
static int r2_in_restricted_zone(const v3 *eye) {
    /* engine Q19.12 world coords, x [201.8, 230.0], z [-92, -68];
     * the PoC track eye is glTF y-up meters — the room's engine->glTF
     * transform is identity on x but NEGATED on z (v10ipd2gltf flips z,
     * not x), so the zone test applies on eye x and the NEGATED eye z. */
    int32_t x = R2_Q12((double)eye->x), z = R2_Q12((double)-eye->z); /* engine z = -glTF z (ipd2gltf.py:6921-6923; cf. curPosZ :13408) */
    /* v43 (E18-7): the engine's Q12 = TO_FIXED TRUNCATES — (s32)(x*4096),
     * fixed_point.h:30-31; Q12(201.8f) = (s32)(201.80000305*4096 =
     * 826572.8125) = 826572. The old R2_Q12(201.8) llround gave 826573 —
     * the zone edge 1 q3_12 (0.24 mm) narrower than the engine. The other
     * three edges (230/-92/-68) are exact under both.
     * (GATE resolution: main's V44 D-1 z-negation KEPT — the PR predated
     * it; only the x-min truncation is taken from the PR.)             */
    return x >= (int32_t)(201.8 * 4096.0) && x <= R2_Q12(230.0) &&
           z >= R2_Q12(-92.0) && z <= R2_Q12(-68.0);
}

/* ---- W194 (P2-1): the LIM_UP far-view clamp's exact helpers ------------
 * vcAdjustWatchYLimitHighWhenFarView (vc_main.c:1817-1833, 0x800835E0) reads
 * the watch target's XZ distance through vwRet3DLength (vc_main.c:2944-2955
 * — Math_MagnitudeShiftGet + SquareRoot0, the overflow-safe floor-sqrt
 * magnitude). The vcam twin ports the pair as statics in sh1_vcam.c (LATER
 * in the unity TU — unreachable from here), so this is the same law mirrored
 * locally, exactly like r2_ratan2 mirrors vc_ratan2.                            */
static uint32_t r2_sqrt0(uint32_t a) {
    /* SquareRoot0 (libgte): the exact integer floor(sqrt(a)) */
    uint32_t r = (uint32_t)sqrt((double)a);
    while (r > 0 && r * r > a) r--;
    while ((uint64_t)(r + 1) * (r + 1) <= a) r++;
    return r;
}
/* Math_MagnitudeShiftGet (player_control.c:9390) */
static int32_t r2_magnitude_shift_get(int32_t mag) {
    if (mag < R2_Q12(4.0)) return 0;
    if (mag > (R2_Q12(64.0) - 1)) {
        if (mag > (R2_Q12(1024.0) - 1)) return 12;
        return 8;
    }
    return 4;
}
/* vwRet3DLength (vc_main.c:2944-2955) — the overflow-safe q19.12 magnitude */
static int32_t r2_ret_3d_length(int32_t x, int32_t y, int32_t z) {
    int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, az = z < 0 ? -z : z;
    int32_t mag = ax > ay ? (ax > az ? ax : az) : (ay > az ? ay : az);
    int32_t shift = r2_magnitude_shift_get(mag);
    x >>= shift; y >>= shift; z >>= shift;
    return (int32_t)r2_sqrt0((uint32_t)x * (uint32_t)x + (uint32_t)y * (uint32_t)y +
                             (uint32_t)z * (uint32_t)z) << shift;
}
/* vcAdjustWatchYLimitHighWhenFarView (vc_main.c:1817-1833, 0x800835E0) —
 * VERBATIM, mapped from the engine's y-down frame to this file's y-up world
 * (engine vy = -PoC y; the x axes are shared and the z negation of the frame
 * map cancels — the law reads only the y components and the XZ LENGTH, which
 * is negation-invariant):
 *   engine max_cam_ang_x = ratan2(cam_vy + Q12(5), Q12(13))
 *                        - ratan2(gsScreenHeight/2, sy)
 *                        = ratan2(Q12(5) - camPos[1], Q12(13)) - ratan2(112, sy)
 *   engine cam_ang_x     = ratan2(-watch_vy + cam_vy, dist)
 *                        = ratan2(watchTgt[1] - camPos[1], dist)   [the PoC delta]
 *   engine watch_vy      = cam_vy - ofs_y
 *                        => watchTgt[1] = camPos[1] + ofs_y
 * The write caps the view's UP-ness at max_cam_ang_x (a negative cap on the
 * flagged roads — the self-view watch target is pushed DOWN to it; with the
 * r2 camera ~1.5 m up and sy 224 the cap is about -11.5 deg, so the up-pan
 * is fully clamped on the 52/99 flagged town roads, camera_paths_table.json
 * MAP0_S00/MAP2_S00 overlays).
 * The ofs_y form is the engine's own Q4((FP_FROM(dist,Q4_SHIFT)*sin)/cos)
 * with the s32-mul WRAP replicated via int64 (the engine's mul/div/<<4 wrap
 * at 2^31 on hostile magnitudes; C signed overflow would be UB). The
 * cos==0 case (max_cam_ang_x exactly +/-1024 on the q3_12 grid — reachable
 * only from a hostile elevated anchor over a flagged road) is UNPREDICTABLE
 * hardware divide garbage in the engine; the port no-ops it, loudly.       */
static void r2_adjust_watch_y_limit_high_when_far_view(int32_t watch_tgt[3],
                                                       const int32_t cam_pos[3],
                                                       int32_t sy) {
    int32_t max_cam_ang_x = r2_ratan2(R2_Q12(5.0) - cam_pos[1], R2_Q12(13.0)) -
                            r2_ratan2(112, sy);   /* gsScreenHeight/2, NTSC 224 */
    int32_t dist = r2_ret_3d_length(watch_tgt[0] - cam_pos[0], 0,
                                    watch_tgt[2] - cam_pos[2]);
    int32_t cam_ang_x = r2_ratan2(watch_tgt[1] - cam_pos[1], dist);
    if (cam_ang_x > max_cam_ang_x) {
        int32_t c = sh_math_cos(max_cam_ang_x);
        if (c != 0) {
            int32_t t = (int32_t)((int64_t)(dist >> 4) *
                                  (int64_t)sh_math_sin(max_cam_ang_x));
            int32_t ofs_y = (int32_t)((uint32_t)(t / c) << 4);  /* Q4(...) */
            watch_tgt[1] = cam_pos[1] + ofs_y;
        }
    }
}

/* one engine tick of the self-view system. body = the track pose this
 * tick (the "Harry" anchor: pos = head, forward = body facing).         */
static void r2view_tick(R2View *V, const CamPose *body, int32_t dtQ12) {
    /* v43 (E18-5): the anchor's chara_mv_spd (engine vcSetSubjChara passes
     * the PLAYER's moveSpeed, vc_util.c:144-147; the PoC anchor is the
     * track pose): the per-tick Q12 displacement rescaled to m/s, tracked
     * EVERY tick so the speed is current when the view engages.
     * V46 (B6-F3): one r2view tick advances the ENGINE clock by
     * g_DeltaTime = 136 Q12 on the nominal 1/30 frame (game_main.c:292,
     * 526*1063>>12) and 273 on the 2-tick V_BLANKS_MAX stall frame (the
     * W142-B fix: the live caller passes THIS tick's vCount-chain dt, the
     * same value the chara/border/DMS ticks use; the deterministic
     * --r2shot path passes the nominal 136). i.e. 4096/136 = 30.1176
     * ticks/s, NOT 30 — the m/s implied by a per-tick displacement is
     * dist*4096/dt (the same form the vcam runtime already uses,
     * sh1_vcam.c:2058 `dist*4096/g_vc_delta_time`); the old `dist*30`
     * read the speed 0.39% low whenever the anchor moved (the
     * vcGetUseWatchAndCamMvParam yaw-accel add, vc_main.c:2550-2553,
     * ported at the R2_WA_Y blend below).                            */
    {
        int32_t hx = R2_Q12((double)body->pos.x),
                hy = R2_Q12((double)body->pos.y),
                hz = R2_Q12((double)body->pos.z);
        if (V->hasPrevHead) {
            int64_t dx = hx - V->prevHead[0];
            int64_t dy = hy - V->prevHead[1];
            int64_t dz = hz - V->prevHead[2];
            int32_t dist = (int32_t)llround(sqrt((double)dx * dx +
                                                 (double)dy * dy +
                                                 (double)dz * dz));
            /* the engine gates the whole camera update on g_DeltaTime != 0
             * (vc_main.c:802); a sub-Q12 boundary step truncates to dtQ12
             * 0 (DMS_DT_Q12 is (int32_t)(dt*4096)), so keep the previous
             * speed rather than divide by zero.                       */
            if (dtQ12 > 0)
                V->mvSpd = (int32_t)((int64_t)dist * 4096 / dtQ12);
            /* W194 (P2-1): the movement heading for the road resolve — the
             * engine receives the player's headingAngle every tick and KEEPS
             * the last one while standing (vcSetSubjChara's input,
             * vc_util.c:144-147); the >1 cm XZ motion gate is the same
             * player-state rule vcam_zone_flare_follow mirrors. The heading
             * is the ENGINE yaw of the motion: ratan2(dx, -dz) on the glTF
             * deltas (engine z = -glTF z, the ipd2gltf map — the same form
             * vcam_boot resolves Harry's facing in).                      */
            if ((int64_t)dx * dx + (int64_t)dz * dz >
                (int64_t)R2_Q12(0.01) * (int64_t)R2_Q12(0.01))
                V->mvAngY = r2_ratan2((int32_t)dx, -(int32_t)dz);
        }
        V->prevHead[0] = hx; V->prevHead[1] = hy; V->prevHead[2] = hz;
        V->hasPrevHead = 1;
    }
    /* --- button edge + mode selection (vcPreSetDataInVC_WORK +
     * vcRetCurCamMvType): SELF_VIEW when (extraViewCtrl && !held) ||
     * (!extraViewCtrl && held), gated by extraViewMode + the zone       */
    V->restricted = r2_in_restricted_zone(&body->pos);
    int want = V->featureOn && !V->restricted &&
               (V->viewCtrl ? !V->held : V->held);
    /* V46 (K1-F4): the engine's WARP_WATCH arm is a BUTTON-edge test
     * (VC_PRS_F_VIEW_F vs VC_OLD_PRS_F_VIEW_F, vc_main.c:763-786, the
     * flags maintained every tick by vcPreSetDataInVC_WORK :802-821).
     * A zone exit or featureOn flicker while the button stays engaged
     * does NOT re-arm the entry snap — the engine keeps integrating
     * ofs_cam_ang through the rate limiter (vc_main.c:2627-2631).    */
    int btnPrevEngaged = V->viewCtrl ? !V->prevHeld : V->prevHeld;
    int edge = want && !btnPrevEngaged;
    V->active = want;
    if (!want && V->returning) V->returning = 0;
    /* RELEASE = vcReturnPreAutoCamWork(true) (vc_main.c:259): the engine's
     * exit-from-view WARP — VC_WARP_CAM_F|VC_WARP_WATCH_F|VC_WARP_CAM_TGT_F
     * snap back to the auto camera (used by the user-camera maps, e.g.
     * map6_s02_2.c:75). The plain-road alternative (chase glide) has no PoC
     * equivalent: the authoritative track pose replaces the road-chase
     * ideal, and the engine's own deceleration model (dec 4.0*m, tgt_r
     * 0.1m) caps the closing speed BELOW a 1.7 m/s moving target inside
     * ~0.53m — the 0.1m arrival radius is unreachable; the snap is the
     * engine-verbatim release.                                         */
    if (!want) {
        /* while disengaged the head input relaxes to center at the same
         * engine pan rate — the Anim_BlendLinear return of the head bone
         * when the view ends (the blend's Q12(50 kf/s) is near-instant;
         * the input model uses the held-button rate uniformly)          */
        if (V->headYaw > 0) {
            V->headYaw -= R2_PAN_RATE;
            if (V->headYaw < 0) V->headYaw = 0;
        } else if (V->headYaw < 0) {
            V->headYaw += R2_PAN_RATE;
            if (V->headYaw > 0) V->headYaw = 0;
        }
        if (V->headPitch > 0) {
            V->headPitch -= R2_PAN_RATE;
            if (V->headPitch < 0) V->headPitch = 0;
        } else if (V->headPitch < 0) {
            V->headPitch += R2_PAN_RATE;
            if (V->headPitch > 0) V->headPitch = 0;
        }
        V->prevHeld = V->held;
        return;                          /* track pose (the auto camera)   */
    }

    /* --- the head-look INPUT: pan keys drive the head yaw/pitch target
     * at the engine's held-button rate (22 q3_12/tick), clamped to the
     * HB_BASE.ANM LookAround bounds; released keys re-center at the
     * same rate (the engine's anim blend returns the head)              */
    {
        int32_t dy = 0, dp = 0;
        /* V45 K1-F1: the engine's headYaw lives in the y-DOWN frame and
         * the PoC view basis (below, :643-648) is y-up — the pan keys
         * must compensate the mirror: the engine's RIGHT pad = +vy pans
         * screen-RIGHT (vwAngleToVector); feeding +dy into the y-up view
         * pans screen-LEFT (numerically proven: dot(dF,+yaw,screenRight)
         * < 0 for every yaw; --r2shot +pan renders shift RIGHT = camera
         * turning left). Swap: inL -> +dy, inR -> -dy. Pitch is correct
         * (no mirror in x). */
        if (V->inL) dy += R2_PAN_RATE;
        if (V->inR) dy -= R2_PAN_RATE;
        if (V->inU) dp += R2_PAN_RATE;
        if (V->inD) dp -= R2_PAN_RATE;
        V->headYaw += dy;
        V->headPitch += dp;
        /* W194 (P3-5): the ASYMMETRIC measured range — the mirrored
         * engine [-930, +214] (the header note at R2_HEAD_YAW_MAX)      */
        if (V->headYaw > R2_HEAD_YAW_MAX)   V->headYaw = R2_HEAD_YAW_MAX;
        if (V->headYaw < R2_HEAD_YAW_MIN)   V->headYaw = R2_HEAD_YAW_MIN;
        if (V->headPitch > R2_HEAD_PITCH_MAX)  V->headPitch = R2_HEAD_PITCH_MAX;
        if (V->headPitch < -R2_HEAD_PITCH_MAX) V->headPitch = -R2_HEAD_PITCH_MAX;
    }

    /* --- the body anchor in engine fixed point (Q12 meters, y-up kept
     * as the PoC's world — the engine's y-down is mapped at the formula
     * boundaries, documented per use)                                   */
    int32_t head[3] = { R2_Q12((double)body->pos.x),
                        R2_Q12((double)body->pos.y),
                        R2_Q12((double)body->pos.z) };
    /* eyeYaw: engine ratan2(x, z) of the body forward                    */
    int32_t eyeYaw = r2_ratan2(R2_Q12((double)body->forward.x),
                               R2_Q12((double)body->forward.z));

    if (V->active) {
        /* vcSelfViewTimer += g_DeltaTime (only while in self view)      */
        V->selfViewTimer += dtQ12;

        /* --- ideal camera position (vcMakeIdealCamPosByHeadPos,
         * extraViewMode ON branch; engine y-down +0.07 -> y-up -0.07).
         * v48 (A22-F3): the ENTRY tick takes the WARP_WATCH branch —
         * vcSetFlagsByCamMvType sets VC_WARP_WATCH_F on the press edge
         * (vc_main.c:769-786, extraViewMode-gated) alongside the every-
         * tick VC_WARP_CAM_F|VC_WARP_CAM_TGT_F (:761), and the ideal
         * builder's FIRST branch is
         *   if (w_p->flags & VC_WARP_WATCH_F) {
         *       ideal_pos->vx = w_p->chara_pos.vx;   root xz
         *       ideal_pos->vy = w_p->chara_top_y;    top height
         *       ideal_pos->vz = w_p->chara_pos.vz;
         *       return;  }                 (vc_main.c:1929-1935)
         * the character ROOT xz at the TOP height (top = root + 1.7m:
         * hero_top_y = position.vy + Q12(-1.7f), vc_util.c:132) — NO
         * 0.18m head offset, NO 140deg, NO 0.07 y. WARP_CAM/CAM_TGT then
         * glue camPos/camTgt to it for this tick (vcRenewalCamData,
         * vc_main.c:2565-2572), so the entry-tick watch pipeline
         * (vcMixSelfViewEffectToWatchTgtPos reads cam_pos, vc_main.c:
         * 1509-1511) and the WARP_WATCH angle snap below all run from
         * this first-person-at-the-top position; the flag clears at the
         * end of the tick (vc_main.c:360) and the camera moves to
         * head+0.18m@140deg from tick 2. In this PoC's camera-stands-in-
         * for-player model the anchor IS the head/top and the root xz
         * equals the anchor xz (the farWatch mapping below models
         * chara_pos.xz == head.xz), so the warp position is the anchor
         * itself.                                                        */
        int32_t camAng = eyeYaw + R2_HEAD_ANG;
        int32_t ideal[3];
        if (edge) {
            ideal[0] = head[0];
            ideal[1] = head[1];
            ideal[2] = head[2];
        } else {
            ideal[0] = head[0] + R2_MUL(sh_math_sin(camAng), R2_HEAD_DIST);
            ideal[2] = head[2] + R2_MUL(sh_math_cos(camAng), R2_HEAD_DIST);
            ideal[1] = head[1] - R2_HEAD_Y;
        }

        /* SELF_VIEW sets WARP_CAM/CAM_TGT every tick: hard glue         */
        V->camPos[0] = V->camTgt[0] = ideal[0];
        V->camPos[1] = V->camTgt[1] = ideal[1];
        V->camPos[2] = V->camTgt[2] = ideal[2];
        V->camVelo[0] = V->camVelo[1] = V->camVelo[2] = 0;

        /* --- far-watch target (vcMakeFarWatchTgtPos, VC_AREA_WIDE):
         * root = head - 1.7m (y-up; engine top offset), target y =
         * root + 0.8m = head - 0.9m                                     */
        V->farDist = R2_FAR_WIDE;      /* the town road area size        */
        int32_t farWatch[3];   /* not 'far' — MinGW's windows.h defines it */
        farWatch[0] = head[0] + R2_MUL(sh_math_sin(eyeYaw), V->farDist);
        farWatch[2] = head[2] + R2_MUL(sh_math_cos(eyeYaw), V->farDist);
        farWatch[1] = head[1] - (R2_TOP_Y - R2_WATCH_Y);

        /* --- effect rate (vcRetSelfViewEffectRate): Q8(16) full, the
         * 0.5..1.2m cam-to-head falloff (no enemies -> mul 1.0)         */
        {
            int64_t dx = V->camPos[0] - head[0];
            int64_t dyv = V->camPos[1] - head[1];
            int64_t dz = V->camPos[2] - head[2];
            int32_t dist = (int32_t)llround(sqrt((double)dx * dx +
                                                 (double)dyv * dyv +
                                                 (double)dz * dz));
            int32_t max_rate;
            if (dist >= R2_DIST_ZERO)        max_rate = 0;
            else if (dist >= R2_DIST_FULL)   max_rate = (int32_t)(
                ((int64_t)R2_EFF_MAX * (int64_t)((int32_t)R2_DIST_ZERO - dist)) /
                (int64_t)(R2_DIST_ZERO - R2_DIST_FULL));
            else                             max_rate = R2_EFF_MAX;
            V->effRate = max_rate < R2_EFF_MAX ? max_rate : R2_EFF_MAX;
        }

        /* --- the restricted pan pipeline (vcMixSelfViewEffectToWatchTgtPos
         * Idle branch — the plain-standing town behavior)               */
        int32_t delta_x = farWatch[0] - V->camPos[0];
        int32_t delta_y = farWatch[1] - V->camPos[1];
        int32_t delta_z = farWatch[2] - V->camPos[2];
        int32_t dist = (int32_t)llround(sqrt((double)delta_x * delta_x +
                                             (double)delta_y * delta_y +
                                             (double)delta_z * delta_z));
        int32_t xz = (int32_t)llround(sqrt((double)delta_x * delta_x +
                                           (double)delta_z * delta_z));
        /* vertical angle toward the far target, clamp +/-70deg (y-up:
         * positive = target above -> engine -delta_y maps to +delta_y)  */
        int32_t vang = r2_ratan2(delta_y, xz);
        if (vang > R2_VANG_CLAMP)  vang = R2_VANG_CLAMP;
        if (vang < -R2_VANG_CLAMP) vang = -R2_VANG_CLAMP;

        /* yaw: body + corrected head delta (dead zone + 1/8 slope)      */
        int32_t camVy = eyeYaw + r2_idle_yaw_correct(V->headYaw);
        /* pitch: headPitch - 8deg + vertical/2, clamp +/-80deg          */
        int32_t camVx = V->headPitch - R2_PITCH_IDLE + (vang >> 1);
        if (camVx > R2_PITCH_CLAMP)  camVx = R2_PITCH_CLAMP;
        if (camVx < -R2_PITCH_CLAMP) camVx = -R2_PITCH_CLAMP;

        /* new target along the corrected direction at the far dist      */
        int32_t nnew[3];
        nnew[0] = V->camPos[0] + R2_MUL(sh_math_cos(camVx),
                                        R2_MUL(dist, sh_math_sin(camVy)));
        nnew[2] = V->camPos[2] + R2_MUL(sh_math_cos(camVx),
                                        R2_MUL(dist, sh_math_cos(camVy)));
        nnew[1] = V->camPos[1] + R2_MUL(dist, sh_math_sin(camVx));

        /* watch_tgt = mix(far -> new, effect rate); at the full rate
         * (the 0.18m camera is always < 0.5m from the head) this is
         * exactly `new` — the pan-direction target                      */
        V->watchTgt[0] = farWatch[0] + R2_MUL(nnew[0] - farWatch[0], V->effRate);
        V->watchTgt[1] = farWatch[1] + R2_MUL(nnew[1] - farWatch[1], V->effRate);
        V->watchTgt[2] = farWatch[2] + R2_MUL(nnew[2] - farWatch[2], V->effRate);

        /* W194 (P2-1): the LIM_UP far-view clamp — the engine applies
         * vcAdjustWatchYLimitHighWhenFarView to the watch target AFTER the
         * effect-rate mix and BEFORE the view-angle extraction (vcExecCamera:
         * vcAutoRenewalWatchTgtPosAndAngZ at vc_main.c:346, the clamp at
         * :348-352 inside the !VC_USER_WATCH_F block, then vcRenewalCamMatAng
         * at :355 — the WARP_WATCH entry snap reads the CLAMPED target too).
         * The gate's second disjunct (cur_cam_mv_type == VC_MV_SELF_VIEW,
         * vc_main.c:350) holds by construction here — this pipeline only
         * runs in self view — so the clamp rides on the resolved road's
         * VC_RD_LIM_UP_FAR_VIEW_F flag alone (52/99 roads in the town
         * overlays carry it; the r2 restricted zone sits inside the flagged
         * main street). sy is the live projection carrier — the same
         * vcWork.geom_screen_dist the engine's SetGeomScreen renders with
         * (vc_main.c:314; 224 standing, the cutscene feed/zoom when a
         * cutscene session drives it).                                       */
        if (V->roads) {
            sh1_vcam_r2_road_resolve(&V->roadWork, V->roads, &body->pos,
                                     V->mvAngY);
            if (V->roadWork.cur_near_road.road_p->flags & VC_RD_LIM_UP_FAR_VIEW_F) {
                /* sy = the live projection carrier. The ENGINE's carrier
                 * is ALWAYS >= 224 (vcStartCameraSystem sets SCREEN_GEOM_DIST
                 * at game boot (vc_main.c:91-101; vcReturnPreAutoCamWork :269 the
                 * twin write) — every mode); the PoC's
                 * vc_work.geom_screen_dist is zero until vcam_boot or a
                 * cutscene feed writes it, so a non-positive carrier is
                 * the PoC's own uninitialized state — fold it to the
                 * engine's standing 224, the same guard the _fov consumer
                 * applies (sh1_vcam_cutscene_projection_fov).            */
                int32_t sy = sh1_vcam_cutscene_projection();
                if (sy <= 0) sy = 224;
                r2_adjust_watch_y_limit_high_when_far_view(V->watchTgt,
                                                           V->camPos, sy);
            }
        }

        /* --- view-angle target = direction to the watch target         */
        int32_t tgtYaw = r2_ratan2(V->watchTgt[0] - V->camPos[0],
                                   V->watchTgt[2] - V->camPos[2]);
        int32_t wxz = (int32_t)llround(
            sqrt((double)(V->watchTgt[0] - V->camPos[0]) *
                 (V->watchTgt[0] - V->camPos[0]) +
                 (double)(V->watchTgt[2] - V->camPos[2]) *
                 (V->watchTgt[2] - V->camPos[2])));
        int32_t tgtPitch = r2_ratan2(V->watchTgt[1] - V->camPos[1], wxz);

        /* entry edge: WARP_WATCH — the view snaps to the target         */
        if (edge) {
            V->viewYaw = tgtYaw;
            V->viewPitch = tgtPitch;
            V->viewSpdY = V->viewSpdX = 0;
        }

        /* --- the engine angle dynamics (vcAdjCamOfsAngByOfsAngSpd with
         * the effect-rate-blended watch params)                         */
        int32_t waX = R2_WA_X_D + R2_MUL(R2_WA_X_SV - R2_WA_X_D, V->effRate);
        int32_t waY = R2_WA_Y_D + R2_MUL(R2_WA_Y_SV - R2_WA_Y_D, V->effRate);
        /* v43 (E18-5): the engine's chara_mv_spd yaw-accel add
         * (vcGetUseWatchAndCamMvParam, vc_main.c:2550-53), applied AFTER
         * the blend exactly like the engine:
         *   add = clamp(Q12_MULT_PRECISE(mv_spd, Q12_ANGLE(360)),
         *               Q12_ANGLE(0), Q12_ANGLE(720))
         * Q12_ANGLE(360)=4096 -> the multiply is the identity on the Q12
         * speed; the clamp bounds it to [0, 8192]. The yaw deceleration
         * (ang_accel_y*3.0, R2_WDEC_Y) derives from the POST-add value
         * (vcAdjCamOfsAngByOfsAngSpd reads vcWatchMvPrmSt).               */
        {
            int32_t addAngAccelY = R2_MUL(V->mvSpd, fx_q12_angle(360.0f));
            if (addAngAccelY < 0) addAngAccelY = 0;                       /* Q12_ANGLE(0)   */
            if (addAngAccelY > fx_q12_angle(720.0f))
                addAngAccelY = fx_q12_angle(720.0f);
            waY += addAngAccelY;
        }
        int32_t wsX = R2_WS_X_D + R2_MUL(R2_WS_X_SV - R2_WS_X_D, V->effRate);
        int32_t wsY = R2_WS_Y_D + R2_MUL(R2_WS_Y_SV - R2_WS_Y_D, V->effRate);
        V->viewSpdY = r2_ang_spd_to_target(V->viewSpdY, V->viewYaw, tgtYaw,
                                           waY, wsY, R2_WDEC_Y(waY), dtQ12);
        V->viewSpdX = r2_ang_spd_to_target(V->viewSpdX, V->viewPitch, tgtPitch,
                                           waX, wsX, R2_WDEC_X(waX), dtQ12);
        V->viewYaw = R2_ANGNORM(V->viewYaw + R2_MUL(V->viewSpdY, dtQ12));
        V->viewPitch = R2_ANGNORM(V->viewPitch + R2_MUL(V->viewSpdX, dtQ12));
    }
    V->prevHeld = V->held;
}

/* build the render pose for the active/returning self-view state:
 * the engine noise (angle terms verbatim + the w12 basis-row terms)
 * applied on the view angles/basis, then the look-at quaternion        */
static CamPose r2view_pose(const R2View *V, const CamPose *body) {
    CamPose cp = *body;                  /* keep fov + ev                 */
    int32_t t = V->selfViewTimer;
    /* angle noise: vy w2, vx w4 (vcSetDataToVwSystem) — applied while in
     * self view only (the returning camera uses the clean auto matrix)  */
    int32_t nVy = V->active ? r2_cam_mat_noise(2, R2_NS1_VY, R2_NS2_VY, t) : 0;
    int32_t nVx = V->active ? r2_cam_mat_noise(4, R2_NS1_VX, R2_NS2_VX, t) : 0;
    int32_t yaw = R2_ANGNORM(V->viewYaw + nVy);
    int32_t pitch = R2_ANGNORM(V->viewPitch + nVx);

    /* view basis (engine vwAngleToVector convention mapped to y-up):
     * F = (cos(vx)sin(vy), sin(vx), cos(vx)cos(vy)) — positive pitch up */
    double f[3] = {
        (double)R2_MUL(sh_math_cos(pitch), sh_math_sin(yaw)) / 4096.0,
        (double)sh_math_sin(pitch) / 4096.0,
        (double)R2_MUL(sh_math_cos(pitch), sh_math_cos(yaw)) / 4096.0 };
    double up0[3] = { 0.0, 1.0, 0.0 };
    if (pitch > 1024 || pitch < -1024) { /* near poles: engine SVECTOR up */
        up0[0] = (double)sh_math_sin(yaw) / 4096.0;
        up0[2] = (double)sh_math_cos(yaw) / 4096.0;
        up0[1] = 0.0;
    }
    double right[3] = {
        f[1] * up0[2] - f[2] * up0[1],
        f[2] * up0[0] - f[0] * up0[2],
        f[0] * up0[1] - f[1] * up0[0] };
    double rl = sqrt(right[0] * right[0] + right[1] * right[1] +
                     right[2] * right[2]);
    if (rl > 1e-12) {
        right[0] /= rl; right[1] /= rl; right[2] /= rl;
    }
    double up[3] = {
        right[1] * f[2] - right[2] * f[1],
        right[2] * f[0] - right[0] * f[2],
        right[0] * f[1] - right[1] * f[0] };

    /* the w12 matrix-element noise terms (vcSetDataToVwSystem rows 0/1)
     * applied to the right/up basis rows before orthonormalization —
     * the rotational content is preserved, the pure-shear part is
     * sub-GTE-pixel at 320x224 (documented approximation)              */
    if (V->active) {
        /* v43 (E18-3): the m-row argument PAIRS corrected to the engine's
         * vcSetDataToVwSystem call sites (vc_main.c:2915-2920):
         * m00=(70deg,180deg) m01=(60deg,-160deg) m02=(60deg,80deg)
         * m10=(50deg,50deg)  m11=(180deg,40deg)  m12=(65deg,-170deg)  */
        int32_t m00 = r2_cam_mat_noise(12, R2_NS_M00, R2_NS_M01, t);
        int32_t m01 = r2_cam_mat_noise(12, R2_NS_M02, R2_NS2_VY, t);
        int32_t m02 = r2_cam_mat_noise(12, R2_NS_M02, R2_NS2_VX, t);
        int32_t m10 = r2_cam_mat_noise(12, R2_NS_M10, R2_NS_M10, t);
        int32_t m11 = r2_cam_mat_noise(12, R2_NS_M01, R2_NS1_VY, t);
        int32_t m12 = r2_cam_mat_noise(12, R2_NS_M12, R2_NS_M1X, t);
        right[0] += (double)m00 / 4096.0;
        right[1] += (double)m01 / 4096.0;
        right[2] += (double)m02 / 4096.0;
        up[0]    += (double)m10 / 4096.0;
        up[1]    += (double)m11 / 4096.0;
        up[2]    += (double)m12 / 4096.0;
        /* re-orthonormalize (Gram-Schmidt from F) — keep BOTH noised
         * rows (V46 K1-F3: the old code recomputed up = right x f,
         * wiping the m10..m12 additions before anything consumed them) */
        rl = sqrt(right[0] * right[0] + right[1] * right[1] +
                  right[2] * right[2]);
        if (rl > 1e-12) { right[0] /= rl; right[1] /= rl; right[2] /= rl; }
        double dr = right[0]*f[0] + right[1]*f[1] + right[2]*f[2];
        right[0] -= dr * f[0]; right[1] -= dr * f[1]; right[2] -= dr * f[2];
        rl = sqrt(right[0] * right[0] + right[1] * right[1] +
                  right[2] * right[2]);
        if (rl > 1e-12) { right[0] /= rl; right[1] /= rl; right[2] /= rl; }
        double du = up[0]*f[0] + up[1]*f[1] + up[2]*f[2];
        up[0] -= du * f[0]; up[1] -= du * f[1]; up[2] -= du * f[2];
        double du2 = up[0]*right[0] + up[1]*right[1] + up[2]*right[2];
        up[0] -= du2 * right[0]; up[1] -= du2 * right[1]; up[2] -= du2 * right[2];
        double ul = sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        if (ul > 1e-12) { up[0] /= ul; up[1] /= ul; up[2] /= ul; }
    }

    /* position + the model quaternion from the NOISED basis              */
    cp.pos.x = (float)((double)V->camPos[0] / 4096.0);
    cp.pos.y = (float)((double)V->camPos[1] / 4096.0);
    cp.pos.z = (float)((double)V->camPos[2] / 4096.0);
    /* V46 (K1-F3): the model quaternion from the NOISED basis — the
     * engine submits cam_mat*noise_mat as the view matrix (vc_main.c:
     * 2921-2926); the noised right/up/f rows carry the m-terms'
     * rotational content into the render (the pure-shear part is
     * dropped — sub-GTE-pixel at 12/4096 per element). */
    cp.q = quat_from_basis(
        (v3){ (float)right[0], (float)right[1], (float)right[2] },
        (v3){ (float)up[0],    (float)up[1],    (float)up[2] },
        (v3){ (float)-f[0],    (float)-f[1],    (float)-f[2] });
    v3 X, Y, Z;
    quat_axes(cp.q, &X, &Y, &Z);
    cp.forward = v3_scale(Z, -1.0f);
    return cp;
}

