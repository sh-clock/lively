/* ====================================================================
 * sh1_vcam.h — the game's PER-TICK CAMERA RUNTIME (W82, branch w82-camsys)
 *
 * A verbatim fixed-point port of the Silent Hill view-camera system:
 *   src/bodyprog/view/vc_main.c   (vcExecCamera 0x80080FBC and everything
 *                                  it reaches: the near-road array + the
 *                                  cur-road hysteresis, the ideal camera
 *                                  position makers, the target movement with
 *                                  its max-speed clamp, the spring/velocity
 *                                  follow of the camera position, the base
 *                                  angle + offset angle smoothing, the
 *                                  camera matrix, the lens-flare read)
 *   src/bodyprog/view/vw_calc.c   (the vwRenewalXZVelocityToTargetPos /
 *                                  vwLimitOverLimVector /
 *                                  vwDecreaseSideOfVector /
 *                                  vwRetNewVelocityToTargetVal spring family,
 *                                  vwVectorToAngle / vwAngleToVector /
 *                                  vwMatrixToAngleYXZ / vwOresenHokan)
 *   include/bodyprog/view/structs.h (VC_WORK, VC_NEAR_ROAD_DATA,
 *                                  VC_ROAD_DATA, VC_LIMIT_AREA)
 *   include/bodyprog/view/enums.h   (VC_FLAGS, VC_CAM_MV_TYPE, ...)
 *
 * The engine's fixed-point domains are kept exactly as the decomp runs
 * them: q19.12 lengths (4096 = 1 m, Y-DOWN, yaw 0 = +Z, 90 = +X),
 * q3.12 angles (4096 = 360 deg), q11.4 limit areas (the Q4 grid the
 * camera_paths tables store), q0.8 fix angles (the table's Q8_ANGLE), the
 * truncating shifts (Q12 = (s32)(x*4096), Q12_MULT = 32-bit product >> 12,
 * Q12_MULT_PRECISE / Math_MulFixed = 64-bit product >> 12) and the PSYQ
 * MATRIX (s16 3x3 + s32 t[3]). Every function cites its decomp address.
 *
 * Where the PoC necessarily departs from the binary, the deviation is
 * documented AT THE SITE (the libgte primitives the decomp links in but
 * does not ship sources for: ratan2 / SquareRoot0 / ApplyMatrixSV /
 * MulMatrix0 / MulMatrix2 / TransposeMatrix — see sh1_vcam.c "libgte
 * primitives"). The engine's sine table is the PoC's verbatim g_SineTable
 * (sh_sine_table.h); Math_RotMatrixZxyNeg is the PoC's register-exact
 * libkmath.s port (sh1x_rot_matrix_zxy_neg, sh1_render.c).
 *
 * Consumers: the opt-in `--vcam` mode (sh1_main.c) drives the runtime with
 * a moving Harry (the camdat track pose, or a static --vcam-harry spot) and
 * the booted GLB's SH1X.cameras.zones table (the verbatim decomp
 * camera_paths records the ripper ships per room — parsed into VcRoadData
 * by sh1_scene.c). The default camera paths are untouched.
 * ==================================================================== */
#ifndef FOG_POC_SH1_VCAM_H
#define FOG_POC_SH1_VCAM_H

/* ---- the engine's fixed-point records (structs.h) ------------------- */

/** VC_LIMIT_AREA (structs.h:9-15): q11.4 XZ rectangle. */
typedef struct {
    int16_t min_hx, max_hx, min_hz, max_hz;
} VcLimitArea;

/** VC_ROAD_DATA (structs.h:50-65) — one camera path record of the
 *  g_MapOverlayHdr.cameraPaths table (SH1: compiled into the map overlay
 *  header; the GLB's SH1X.cameras.zones carries the same records). */
typedef struct {
    /* 0x0  */ VcLimitArea lim_sw;        /**< switch zone (q11.4)          */
    /* 0x8  */ VcLimitArea lim_rd;        /**< camera road area (q11.4)     */
    /* 0x10 */ uint8_t     flags;         /**< VC_ROAD_FLAGS (enums.h:16-28) */
    /* 0x11 */ uint8_t     area_size_type;/**< VC_AREA_SIZE_TYPE            */
    /* 0x11 */ uint8_t     rd_type;       /**< VC_ROAD_TYPE                  */
    /* 0x11 */ uint8_t     mv_y_type;     /**< VC_CAM_MV_TYPE (the Y mover)  */
    /* 0x12 */ int8_t      lim_rd_max_hy; /**< q27_4 :8 — the Q4 height band */
    /* 0x13 */ int8_t      lim_rd_min_hy;
    /* 0x14 */ int8_t      ofs_watch_hy;  /**< q27_4 :8                      */
    /* 0x14 */ uint8_t     lens_flare;    /**< e_LensFlareType (4 bits)      */
    /* 0x14 */ int8_t      cam_mv_type;   /**< VC_CAM_MV_TYPE (s16:4)        */
    /* 0x16 */ int8_t      fix_ang_x;     /**< q0_7 — the table's Q8_ANGLE   */
    /* 0x17 */ int8_t      fix_ang_y;
} VcRoadData;

/** VC_NEAR_ROAD_DATA (structs.h:80-91) — one nearby path collision. */
typedef struct {
    const VcRoadData *road_p;
    uint8_t  rd_dir_type;         /**< VC_ROAD_DIR_TYPE                  */
    uint8_t  use_priority;
    int32_t  chara2road_sum_dist; /**< q19_12                            */
    int32_t  chara2road_vec_x;
    int32_t  chara2road_vec_z;
    VcLimitArea rd;
    VcLimitArea sw;
} VcNearRoadData;

/** VC_WATCH_MV_PARAM (structs.h:29-35). */
typedef struct {
    int32_t ang_accel_x, ang_accel_y;   /**< q19_12                       */
    int16_t max_ang_spd_x, max_ang_spd_y; /**< q3_12                      */
} VcWatchMvParam;

/** VC_CAM_MV_PARAM (structs.h:38-44). */
typedef struct {
    int32_t accel_xz, accel_y, max_spd_xz, max_spd_y;   /**< q19_12       */
} VcCamMvParam;

/** VC_THROUGH_DOOR_CAM_PARAM (structs.h:68-77). */
typedef struct {
    uint8_t active_f;
    int32_t timer;
    int16_t rail_ang_y;
    int32_t rail_sta_pos[3];
    int32_t rail_sta_to_chara_dist;
} VcThroughDoorCamParam;

/** VECTOR3 (q19_12) / SVECTOR (q3_12) / MATRIX (libgte.h:138-151). */
typedef struct { int32_t vx, vy, vz; } VcVec3;
typedef struct { int16_t vx, vy, vz; } VcSVec;
typedef struct {
    int16_t m[3][3];
    int32_t t[3];
} VcMatrix;

#define VC_CAMERA_PATH_COLL_COUNT_MAX 10   /** structs.h:6 */

/** VC_WORK (structs.h:94-152) — the camera workspace, field for field. */
typedef struct {
    uint8_t      view_cam_active_f;
    const VcRoadData *vc_road_ary_list;
    uint32_t     flags;                     /**< VC_FLAGS                    */
    uint8_t      through_door_activate_init_f;
    VcThroughDoorCamParam through_door;
    int16_t      scr_half_ang_wy;           /**< structs.h:0x1C (wy first)   */
    int16_t      scr_half_ang_wx;
    int16_t      geom_screen_dist;
    VcCamMvParam user_cam_mv_prm;
    VcVec3       cam_tgt_pos;
    VcVec3       cam_pos;
    int16_t      cam_mv_ang_y;
    VcVec3       cam_velo;
    int32_t      old_cam_excl_area_r;
    VcWatchMvParam user_watch_mv_prm;
    VcVec3       watch_tgt_pos;
    int32_t      watch_tgt_max_y;
    int16_t      watch_tgt_ang_z;
    VcSVec       cam_mat_ang;
    VcMatrix     cam_mat;
    VcSVec       ofs_cam_ang;
    VcSVec       ofs_cam_ang_spd;
    VcSVec       base_cam_ang;
    VcSVec       old_base_cam_ang;          /**< @unused (name from SH2)     */
    uint8_t      updateLookAtPoint;
    VcMatrix     lookAtMat;
    uint8_t      updateLookAtMat;
    int16_t      cam_chara2ideal_ang_y;
    VcVec3       cam_tgt_velo;
    int16_t      cam_tgt_mv_ang_y;
    int32_t      cam_tgt_spd;
    VcVec3       chara_pos;
    int32_t      chara_bottom_y;
    int32_t      chara_top_y;
    int32_t      chara_center_y;
    int32_t      chara_grnd_y;
    VcVec3       chara_head_pos;
    int32_t      chara_mv_spd;
    int16_t      chara_mv_ang_y;
    int16_t      chara_ang_spd_y;
    int16_t      chara_eye_ang_y;
    int16_t      chara_eye_ang_wy;
    int32_t      chara_watch_xz_r;
    VcNearRoadData near_road_ary[VC_CAMERA_PATH_COLL_COUNT_MAX];
    int32_t      near_road_suu;
    VcNearRoadData cur_near_road;
    /* W103-A: the nearest-enemy scan state — the engine's `s_SubCharacter*
     * nearest_enemy` pointer is a record reference; the PoC's instances
     * live in the ANM system, so the workspace carries the record's VALUE
     * (position q19_12 + the CHARA_FILE_INFOS key charaId) + the presence
     * flag. The scan: vcSetNearestEnemyDataInVC_WORK (vc_main.c:871-963). */
    int32_t      nearest_enemy_xz_dist;     /**< ENEMY_DIST_MAX when none */
    int          nearest_enemy_f;           /**< the pointer != NULL      */
    VcVec3       nearest_enemy_pos;         /**< s_SubCharacter.position  */
    int32_t      nearest_enemy_chara_id;    /**< model.charaId            */
    int32_t      watch_pos_y;
    /* the matrix the last vcSetDataToVwSystem handed to the view system
     * (vwViewPointInfo.vwcoord.coord — the camera WORLD matrix: rotation
     * Ry(vy)Rx(vx)Rz(vz) of cam_mat_ang, translation = cam_pos in Q8)   */
    VcMatrix     view_mat;
} VcWork;

/* ---- the enums (enums.h) -------------------------------------------- */
enum {
    VC_RD_NOFLAG            = 0,
    VC_RD_END_DATA_F        = 1 << 0,
    VC_RD_WARP_IN_F         = 1 << 1,
    VC_RD_WARP_OUT_F        = 1 << 2,
    VC_RD_WARP_IN_OUT_FS    = VC_RD_WARP_IN_F | VC_RD_WARP_OUT_F,
    VC_RD_NO_FRONT_FLIP_F   = 1 << 3,
    VC_RD_LIM_UP_FAR_VIEW_F = 1 << 4,
    VC_RD_USE_NO_ENEMY_F    = 1 << 5,
    VC_RD_USE_NEAR_ENEMY_F  = 1 << 6,
    VC_RD_MARGE_ROAD_F      = 1 << 7
};
enum {
    VC_NOFLAG                = 0,
    VC_USER_CAM_F            = 1 << 0,
    VC_USER_WATCH_F          = 1 << 1,
    VC_WARP_CAM_F            = 1 << 2,
    VC_WARP_WATCH_F          = 1 << 3,
    VC_WARP_CAM_TGT_F        = 1 << 4,
    VC_SWITCH_NEAR_RD_DATA_F = 1 << 5,
    VC_PROJ_MOMENT_CHANGE_F  = 1 << 6,
    VC_VISIBLE_CHARA_F       = 1 << 7,
    VC_INHIBIT_FAR_WATCH_F   = 1 << 8,
    VC_PRS_F_VIEW_F          = 1 << 9,
    VC_OLD_PRS_F_VIEW_F      = 1 << 10
};
enum {
    VC_MV_CHASE        = 0,
    VC_MV_SETTLE       = 1,
    VC_MV_FIX_ANG      = 2,
    VC_MV_SELF_VIEW    = 3,
    VC_MV_THROUGH_DOOR = 4,
    VC_MV_SUU          = 5
};
enum {
    VC_CHK_NEAREST_ROAD_TYPE   = 0,
    VC_CHK_NEAREST_SWITCH_TYPE = 1
};
enum {
    VC_RD_TYPE_ROAD           = 0,
    VC_RD_TYPE_EFFECT         = 1,
    VC_RD_TYPE_EVENT          = 2,
    VC_RD_TYPE_ROAD_PRIO_LOW  = 3,
    VC_RD_TYPE_ROAD_PRIO_HIGH = 4,
    VC_RD_TYPE_SV_ONLY        = 5
};
enum {
    VC_RD_DIR_Z = 0,
    VC_RD_DIR_X = 1
};
enum {
    VC_AREA_TINY    = 0,
    VC_AREA_SMALL   = 1,
    VC_AREA_WIDE    = 2,
    VC_AREA_OUTDOOR = 3
};
enum {
    VC_TDSC_START = 0,
    VC_TDSC_END   = 1,
    VC_TDSC_MAIN  = 2
};

/* ---- the engine-side API (sh1_vcam.c) -------------------------------- */
/** Resolve one VC_CAM_MV_TYPE name ("VC_MV_CHASE" ...) or -1. */
int vc_cam_mv_type_from_name(const char *s);

/** W84: Map_TypeGet() for the runtime — the GLB's SH1X.mapData mapType tag
 *  (the e_MapType member name: "THR"/"SC"/.../"HP"/"HU") + the overlay name
 *  ("MAP7_S02" -> the ER2 row of the shared ER grid). Drives the through-door
 *  rail constants (ER2/HP/HU vs the rest) and the self-view restricted zones. */
void vcam_set_map_type(const char *mapType, const char *overlay);

/* ---- the --vcam runtime glue (sh1_vcam.c section E; opaque here — the
 *      header is included by sh1_scene.c, before the PoC's camera types) */
typedef struct Sh1Vcam Sh1Vcam;

/** One SH1X.cameras.zones record (the ripper's decoded metres / degrees /
 *  enum tokens) -> the engine's VcRoadData on its exact grids. Returns 0 on
 *  a malformed record (the caller skips it).                           */
int vcam_zone_from_json(const float sw[4], const float rd[4], const char *flags,
                        const char *area, const char *rd_type, const char *mv_y_type,
                        const char *cam_mv_type, float max_hy, float min_hy, float ofs_watch_hy,
                        const char *lens_flare, float fix_x, float fix_y, int end,
                        VcRoadData *out);

/* ---- W94-E: the ZONE-DRIVEN LENS FLARE (the W93 queue item 3) --------
 * The unconsumed per-zone flare: on zone/camera change the engine reads
 * the zone's lens_flare index exactly as the game does (the verbatim
 * vcSetNearRoadAryByCharaPos + vcSetCurNearRoadInVC_WORK + Vc_LensFlareTypeGet
 * chain, vc_main.c:965-1046 / 1066-1185 / 108-111) at the playback
 * subject position (GLB metres, y-up). Runs on a SCRATCH workspace — the
 * --vcam runtime (its own vc_work) and the cutscene runtime are
 * untouched; the hysteresis persists across calls like the game's vcWork.
 * Returns the resolved zone's e_LensFlareType 0..5 (no covering zone ->
 * the null road's Custom, screen/data.c:29 — the game's own fallback). */
int vcam_zone_flare_follow(const VcRoadData *roads, v3 posGlb);

/* ---- W194 (P2-1): the R2/self-view path's cur-road resolve -----------
 * The engine's SELF_VIEW watch pipeline gates its LIM_UP far-view clamp
 * (vcAdjustWatchYLimitHighWhenFarView, vc_main.c:1817-1833; the gate at
 * :348-352 — the flag test + `cur_cam_mv_type == VC_MV_SELF_VIEW`) on the
 * near road resolved from the character position every vcExecCamera tick.
 * The r2 runtime (sh1_playback_selfview.c, EARLIER in the unity TU) calls
 * this on its OWN persistent VcWork: one call = one engine tick's road
 * half (the near-array scan + the full cur-road arbitration, the same
 * verbatim pair vcam_zone_flare_follow runs). mv_ang_y_q12 is the
 * movement heading in ENGINE q3_12 (the caller's own >1 cm motion gate). */
void sh1_vcam_r2_road_resolve(VcWork *w, const VcRoadData *roads,
                              const v3 *posGlb, int32_t mv_ang_y_q12);

/* ---- W133 (C2): the cutscene-border projection zoom + ev_cam_rate law --
 * cutscene_border.c:179-182: while a border draws WITHOUT SysFlag_
 * CutsceneActive, vcChangeProjectionValue(SCREEN_GEOM_DIST + Q12_MULT(377
 * - SCREEN_GEOM_DIST, shade)) — the letterbox fade ZOOMS the projection
 * 224 -> 377 (fov 53.1 -> 32.7 deg).  cutscene_border.c:120: vcSetEvCam-
 * Rate(g_Screen_BlackBorderShade) every border frame; the consumer is
 * vcMoveAndSetCamera's normal-play branch (vc_util.c:132-142):
 * hero_bottom_y = feet + Q12_MULT(ev_cam_rate, Q12(-0.5)) and the
 * VC_INHIBIT_FAR_WATCH_F toggle (rate>0 sets, else clears).            */
void    sh1_vcam_change_projection_value(int32_t scr_y);

/* ---- W134-A6/D1: THE CUTSCENE PROJECTION CONSUMER ---------------------
 * The live vcWork.geom_screen_dist the tick wrote (the DMS lerp's
 * vcChangeProjectionValue first, the border's no-flag 224->377 zoom
 * override after — cutscene_border.c:179-182) — the value the engine's
 * SetGeomScreen(vcWork.geom_screen_dist) (vc_main.c:314) renders with.
 * The cutscene render path (sh1_playback_selfview.c's compose + the
 * dynamics tick, sh1_preview.c's pose source) reads THIS, not the DMS
 * sample: in a no-flag letterbox cutscene the effective projection is
 * 224 + (377-224)*shade, NOT the DMS projectionDistance (A5_camera.md
 * 3.2). The _fov form is the PoC's own conversion, fovDeg =
 * 2*atan(112/projDist) (the 224-line NTSC half-height; 53.1301 deg
 * fallback for a non-positive carrier).                                  */
int32_t sh1_vcam_cutscene_projection(void);
float   sh1_vcam_cutscene_projection_fov(void);

/* ---- W134-A6/D7: THE CUTSCENE EXIT RESTORE STACK ----------------------
 * vcReturnPreAutoCamWork (vc_main.c:259-270) — the drivers' default-step
 * cutscene end: clear the user flags, re-arm the warp flags (the auto
 * camera SNAPS to the map road camera's ideal position), reset the
 * projection to SCREEN_GEOM_DIST. vcam_cutscene_end() runs the warp form;
 * the disarm (sh1_main.c live_cutscene_disarm) calls it.                 */
void    vcam_return_pre_auto_cam_work(int warp_f);
void    vcam_cutscene_end(void);

#endif /* FOG_POC_SH1_VCAM_H */
