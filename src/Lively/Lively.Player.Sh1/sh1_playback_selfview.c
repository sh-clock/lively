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

/* one playback frame: advances time + turn filter, returns the camera */
static CamPose playback_step(Playback *P, const CamTrack *tr, double dt,
                             float modelDiag, const CamOverrideFixed *ovr) {
    if (dt > 0.1) dt = 0.1;                 /* Math.min(clock.getDelta(), 0.1) */
    if (dt < 0) dt = 0;
    double T = camtrack_cycle_duration(tr);
    if (!P->paused && dt > 0) {
        P->t += dt * P->speed;
        P->sessionT += dt * P->speed;   /* v10: monotonic — never wraps */
        if (isfinite(T) && T > 0) {
            /* v40 audit (B-B1): camtrack.html tickPlayback (:7315-7317)
             * — `once` tracks STOP at the end pose and the player holds
             * (setPlaying(false)); only loop/pingPong wrap. The old code
             * wrapped `once` unconditionally, so every finite once-track
             * replayed in an endless loop in the engine/wallpaper while
             * the editor previewed a single pass — the format doc:
             * "loopMode: loop wraps, pingPong mirrors at ends, once
             * stops at end". Held at T, cam_phase01(once, u>=1) = 1 —
             * the end pose, exactly the editor's hold. */
            if (tr && tr->loopMode == LOOP_ONCE) {
                if (P->t >= T) P->t = T;      /* once: stop at the end */
            } else if (P->t >= T) {
                P->t = fmod(P->t, T);          /* tickPlayback wrap     */
            }
        }
        if (P->t < 0) P->t = 0;
    }
    if (ovr && ovr->useFixed) {
        /* fixed debug camera: the POSE bypasses the track, but the SESSION
         * CLOCK still advances (v6 fix). The engine runs Gfx_EffectsUpdate
         * (the flashlight ramp) and the particle system on the GAME CLOCK
         * regardless of where the camera pose comes from; v5 froze P->t
         * here, which (a) hung the --shot fast-forward loop forever under
         * --cam and (b) froze the env/snow simulation at its boot state
         * (the flashlight never ramped up with a fixed camera).           */
        CamPose cp;
        memset(&cp, 0, sizeof(cp));
        cp.pos = ovr->eye;
        cp.q = quat_from_lookat(ovr->eye, ovr->target);
        cp.fovDeg = ovr->fovDeg;
        v3 X, Y, Z;
        quat_axes(cp.q, &X, &Y, &Z);
        cp.forward = v3_scale(Z, -1.0f);
        return cp;
    }
    return cam_update_track(&P->turn, tr, P->t, (!P->paused && dt > 0) ? dt : 0.0,
                            modelDiag);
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
/*      HarryAnim_LookAround kf 248..320 head sweep = yaw [-81.81deg,    */
/*      +18.86deg] (magnitude bound 82deg), pitch [-7.7deg, +7.7deg]     */
/*      (scripts/anm_head_bounds.py). Input beyond the bound CLAMPS.     */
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
/*      matrix-element shear terms are applied to the camera right/up    */
/*      basis rows before orthonormalization — the rotational content    */
/*      is preserved, the pure-shear part is beneath the GTE integer     */
/*      snap at 320x224 and has no quaternion equivalent).              */
/*  - extraViewCtrl Normal/Reverse (savegame.h:100): Normal = self view  */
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
                                     * (game_main.c:289, H_BLANKS_PER_TICK=263) */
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
/* head-pan bounds from HB_BASE.ANM (HarryAnim_LookAround kf 248..320) */
#define R2_HEAD_YAW_MAX   932     /* 81.81deg -> 932 q3_12 (data magnitude)   */
#define R2_HEAD_PITCH_MAX 88      /* 7.7deg   -> 88 q3_12                     */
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

/* vwRetNewVelocityToTargetVal 0x8004914C (verbatim fixed point).
 * v43 (E18-1): the deceleration cap is MIN(spd_lim, new_spd) on the
 * positive branch / MAX(-spd_lim, new_spd) on the negative — the engine
 * keeps new_spd only when spd_lim >= new_spd (vw_calc.c:151-168); the
 * old inverted comparison made it a floor (MAX) and could exceed
 * max_spd since spd_lim = dec*|diff| is unbounded.                       */
static int32_t r2_vel_to_target(int32_t now_spd, int32_t pos, int32_t tgt,
                                int32_t accel, int32_t max_spd,
                                int32_t dec_lim_spd) {
    int32_t pos_diff = tgt - pos;
    int32_t new_spd;
    if (pos_diff >= 0)
        new_spd = now_spd + R2_MUL(accel, R2_DT_Q12);
    else
        new_spd = now_spd - R2_MUL(accel, R2_DT_Q12);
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
                                    int32_t max_spd, int32_t dec_lim_spd) {
    return r2_vel_to_target(now_spd, 0, R2_ANGNORM(tgt_ang - now_ang),
                            accel, max_spd, dec_lim_spd);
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

/* one engine tick of the self-view system. body = the track pose this
 * tick (the "Harry" anchor: pos = head, forward = body facing).         */
static void r2view_tick(R2View *V, const CamPose *body) {
    /* v43 (E18-5): the anchor's chara_mv_spd (engine vcSetSubjChara passes
     * the PLAYER's moveSpeed, vc_util.c:144-147; the PoC anchor is the
     * track pose): the per-tick Q12 displacement magnitude * 30 (one
     * tick = 1/30 s), tracked EVERY tick so the speed is current when
     * the view engages.                                                */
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
            V->mvSpd = R2_MUL(dist, R2_Q12(30.0));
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
    int edge = want && !V->active;      /* the entry transition           */
    V->active = want;
    if (!want && V->returning) V->returning = 0;
    /* RELEASE = vcReturnPreAutoCamWork(true) (vc_main.c:254): the engine's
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
        if (V->inL) dy -= R2_PAN_RATE;
        if (V->inR) dy += R2_PAN_RATE;
        if (V->inU) dp += R2_PAN_RATE;
        if (V->inD) dp -= R2_PAN_RATE;
        V->headYaw += dy;
        V->headPitch += dp;
        if (V->headYaw > R2_HEAD_YAW_MAX)   V->headYaw = R2_HEAD_YAW_MAX;
        if (V->headYaw < -R2_HEAD_YAW_MAX)  V->headYaw = -R2_HEAD_YAW_MAX;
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
        V->selfViewTimer += R2_DT_Q12;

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
            else if (dist >= R2_DIST_FULL)   max_rate = R2_MUL(R2_EFF_MAX,
                        ((int32_t)R2_DIST_ZERO - dist) /
                        (R2_DIST_ZERO - R2_DIST_FULL));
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
                                           waY, wsY, R2_WDEC_Y(waY));
        V->viewSpdX = r2_ang_spd_to_target(V->viewSpdX, V->viewPitch, tgtPitch,
                                           waX, wsX, R2_WDEC_X(waX));
        V->viewYaw = R2_ANGNORM(V->viewYaw + R2_MUL(V->viewSpdY, R2_DT_Q12));
        V->viewPitch = R2_ANGNORM(V->viewPitch + R2_MUL(V->viewSpdX, R2_DT_Q12));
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
        /* re-orthonormalize (Gram-Schmidt from F) */
        rl = sqrt(right[0] * right[0] + right[1] * right[1] +
                  right[2] * right[2]);
        if (rl > 1e-12) { right[0] /= rl; right[1] /= rl; right[2] /= rl; }
        up[0] = right[1] * f[2] - right[2] * f[1];
        up[1] = right[2] * f[0] - right[0] * f[2];
        up[2] = right[0] * f[1] - right[1] * f[0];
    }

    /* position + look point (10m along the noisy forward)               */
    cp.pos.x = (float)((double)V->camPos[0] / 4096.0);
    cp.pos.y = (float)((double)V->camPos[1] / 4096.0);
    cp.pos.z = (float)((double)V->camPos[2] / 4096.0);
    v3 tgt = { cp.pos.x + (float)f[0] * 10.0f,
               cp.pos.y + (float)f[1] * 10.0f,
               cp.pos.z + (float)f[2] * 10.0f };
    cp.q = quat_from_lookat(cp.pos, tgt);
    v3 X, Y, Z;
    quat_axes(cp.q, &X, &Y, &Z);
    cp.forward = v3_scale(Z, -1.0f);
    (void)up;
    return cp;
}

/* ==================================================================== */

/* w8-audit (D5-1): in LIVELY_PLAYER builds stdout IS the JSON IPC wire
 * (the C# host tolerates non-JSON lines by logging them, but the seam's
 * own contract — see the printf-silencing reroute — is a CLEAN wire).
 * The live_* helpers sit ABOVE the old macro position, so their printf
 * chatter compiled ACTIVE: lp_wndproc routes the light keys straight
 * into user_light_nudge/user_light_aim, whose "[userlight]" printfs (and
 * the [env]/[r2view] peers on the live paths) hit the pipe. Silence
 * printf from the top of the live helper region in LIVELY builds only;
 * the plain CLI's terminal output is untouched (LIVELY-only guard).   */
#ifdef LIVELY_PLAYER
#define printf(...) ((void)0)   /* chatter silenced; stderr untouched    */
#endif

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
} LiveApp;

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
    K_LPITUP, K_LPITDN, K_LYAWL, K_LYAWR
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
 * tick: GameState_InGame_Update (game_sys_states.c:93) sets
 * g_IntervalVBlanks = 2 -> the loop waits 2 VBlanks per tick (30 fps
 * in-game; menus use the screen_data.c:71 default of 1 = 60 fps), and
 * per iteration the state update (vcMoveAndSetCamera -> camera,
 * Gfx_EffectsUpdate -> Gfx_FlashlightPositionUpdate -> light pose,
 * particleSystemUpdate -> snow) and the OT build + GsDrawOt ALL run once,
 * in lockstep, on the same tick state. There are NO intermediate camera
 * positions to render — a 30 fps game frame displays for 2 VBlank
 * periods.
 *
 * THE FIX (verbatim engine update model, no rendering math touched):
 * the playback session advances ONLY on whole 30 Hz tick boundaries
 * (playback_step dt=1/30 — the engine tick dt, turn filter included);
 * every output frame rendered before the next boundary re-renders the
 * LAST tick state (byte-identical duplication at 60 fps: F(2k)==F(2k+1)),
 * exactly the real game's 30 fps content on a 60 Hz display. The pending
 * accumulator is capped at 2 ticks (the engine's V_BLANKS_MAX = 4
 * catch-up clamp, game_main.c:280-282).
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
        cp.q = quat_from_lookat(ovr->eye, ovr->target);
        cp.fovDeg = ovr->fovDeg;
    } else {
        TrackEv ev = camtrack_eval(tr, P->t);
        cp.ev = ev;
        cp.pos = ev.pos;
        cp.fovDeg = ev.fovDeg;
        cp.q = P->turn.hasQ ? P->turn.q
                            : cam_ev_target_quat(&ev, ev.pos);
    }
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
    const double tickDt = 1.0 / 30.0;
    if (!A->play.paused) {
        A->tickPending += dt;
        if (A->tickPending > 2.0 * tickDt)      /* V_BLANKS_MAX mirror */
            A->tickPending = 2.0 * tickDt;
    }
    CamPose cp = live_current_pose(A);          /* the held tick state */
    int fired = 0;
    while (!A->play.paused && A->tickPending >= tickDt - 1e-9) {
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
         * the duration-boundary clamp is wrapped AROUND stepT — a
         * clamped (partial) step is no longer a full stall frame
         * (stall = 0), and the epsilon hold still fires NOTHING. */
        int stall = (A->tickPending >= 2.0 * tickDt - 1e-9);
        double stepT = stall ? 2.0 * tickDt : tickDt;
        /* V42 D-2 (PR #67, gate RE-DERIVED — the branch's own form hung
         * the window: clamping the FRAME dt to a boundary epsilon left
         * dt > 0 with no tick able to fire, and live_done's exact >=
         * never terminated — D=3/4/5/6 spun forever, SIGKILL-only). The
         * gate's root-cause trace: 180 whole ticks accumulate
         * sessionT = 5.9999999999999885 < 6.0 — one EXTRA tick fired
         * past the requested duration (window != --shot t=D). The
         * correct form: the boundary tick fires the REMAINING dt only
         * (never past the requested duration — the --shot tick-grid
         * parity); an epsilon remainder (<= 1e-12 s) fires NOTHING (the
         * state holds at the last whole tick = exactly what --shot
         * renders) and the epsilon-tolerant live_done below ends the
         * run. All three window loops (win32/sdl/x11) run through HERE. */
        if (A->duration > 0 && A->play.sessionT + stepT > A->duration) {
            stepT = A->duration - A->play.sessionT;
            if (stepT <= 1e-12) break;   /* the boundary epsilon: hold   */
            stall = 0;   /* a clamped partial step is not a stall frame  */
        }
        fired = 1;
        A->tickPending -= stepT;
        cp = playback_step(&A->play, A->track, stepT,
                           A->sc->bounds.diag, &A->ovr);
        /* v23: the engine SELF_VIEW tick (vcExecCamera discipline — one
         * camera update per game tick, on the same tick as the env/light
         * and snow). While active/returning the RENDERED pose becomes the
         * self-view camera; the env light + snow then anchor to it exactly
         * like the engine (the light follows the active camera). The
         * non-active path is untouched — bit-identical to v22. */
        r2view_tick(&A->r2, &cp);
        if (A->r2.active || A->r2.returning)
            cp = r2view_pose(&A->r2, &cp);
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
         * weather particle update, game_sys_states.c:171/184) */
        if (A->fire.enabled) {
            if (stall) fire_sync_live_stall(&A->fire, A->play.t);
            else       fire_sync_live(&A->fire, A->play.t);
        }
        A->R.fire = A->fire.enabled ? &A->fire : NULL;
        sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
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
     * v23: a between-tick frame while the R2 view is engaged must HOLD the
     * self-view pose (the held state), not flip back to the track pose.  */
    if (!fired && (A->r2.active || A->r2.returning))
        cp = r2view_pose(&A->r2, &cp);
    A->R.snow = A->snow.enabled ? &A->snow : NULL;
    sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
    sh_env_sync_live(&A->env, A->play.t, cp.pos, cp.q, 0);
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
     * too — with the env light + snow anchored to it (Gfx_EffectsUpdate uses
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
     * (Gfx_EffectsUpdate) uses the same 30Hz tick discipline           */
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
        "[ ] preset  , . pair  H hud  |  v23: %c R2 self-view (Y toggle, arrows pan)",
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
        A->r2.viewKey);
    /* v22 diagnostics: FOGPOC_FPSDBG prints the true presentation-rate
     * meter to stderr (proof the 30 fps lock reports ~30.0, not the old
     * busy-throughput "111"). No effect when unset.                     */
    if (getenv("FOGPOC_FPSDBG"))
        fprintf(stderr, "FPSDBG t=%.3f presented=%.1f fps (cap %g)\n",
                A->play.t, A->play.fps, A->maxFps);
}

