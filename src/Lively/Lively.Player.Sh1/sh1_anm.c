/* ==================================================================== */
/* W94-F2 — THE .ANM SKELETAL PLAYBACK SYSTEM + THE CUTSCENE CHARA        */
/*                                                                        */
/* The verbatim port of the engine's ANM skeletal system:                */
/*   silent-hill-decomp/src/bodyprog/chara/anim.c                          */
/*     - Anim_TimestepGet            anim.c:17-29                         */
/*     - Anim_BonesInit    0x800445A4 anim.c:31-69                        */
/*     - Anim_BonesUpdate  0x800446D8 anim.c:71-179                        */
/*     - Anim_InfoGet       0x80044918 anim.c:181-203                      */
/*     - Anim_CharaUpdate  0x80044950 anim.c:205-211                      */
/*     - Anim_DurationGet  0x800449AC anim.c:213-221                      */
/*     - Anim_PlayOnce      0x800449F0 anim.c:223-282                     */
/*     - Anim_PlayLoop      0x80044B38 anim.c:284-341                     */
/*     - Anim_BlendLinear   0x80044CA4 anim.c:343-400                     */
/*     - Anim_BlendEaseOut  0x80044DF0 anim.c:402-458                     */
/*   + the format include/bodyprog/formats/anm.h (s_AnmHeader, 20 B +     */
/*     6 B/bone bind poses), the HARRY_BASE_ANIM_INFOS[57] status table   */
/*     (player_control.c:206-264), the HarryBone enum (harry.h:81-100),   */
/*     the HARRY_UPPER/LOWER_BODY_BONE_MASKs (player.h:23-24) and the      */
/*     two-pass upper/lower player update (player_control.c:1248-1262).   */
/*                                                                        */
/* The chara GLB binding (F1b's contract, tools/ilm2gltf.py:1345-1400):     */
/* one node per ANM bone (extras.sh1xAnmBone = the bone index, node TRS   */
/* = the bind locals, hierarchy = bindPoses[].parentBone), skin.joints    */
/* in bone order, IBM = inverse(bind world) (identity rotations at bind), */
/* JOINTS_0/WEIGHTS_0 per corner (WEIGHTS_0 == 1.0). The playback:       */
/*   1. Anim_BonesInit/Anim_BonesUpdate drive the per-bone LOCAL          */
/*      matrices VERBATIM (rotation Q12 3x3 + translation Q8 meters,     */
/*      engine y-down frame) in GsCOORDINATE2 form.                        */
/*   2. bone 0 (the actor root) carries the actor TRS exactly like the    */
/*      engine: boneCoords[0].coord.m = Math_RotMatrixZxyNegGte(rotation) */
/*      + coord.t = Q12_TO_Q8(position) (characters/player.c:226-228,     */
/*      cheryl.c:94-96, alessa.c:242-243 — every chara does this per       */
/*      tick). Math_RotMatrixZxyNegGte (libkmath.s:490-511) computes the  */
/*      same 9 matrix slots as Math_RotMatrixZxyNeg (libkmath.s:360-382): */
/*      its GTE products (GPL: MAC_i = (MAC_i*4096 + IR_i*IR0) >> 12 =   */
/*      the P4/P3/P2 triple, swanstation gte.c:905-918; GPF:             */
/*      MAC_i = IR_i*IR0 >> 12 = RotMatrix1's t5/t6/t7, gte.c:920-931)    */
/*      reproduce RotMatrix0/1's P-values exactly, and the final          */
/*      store maps t1/t3/t5/t6/t7/t8/t0/t2/t4 to                          */
/*      0x0/0x2/0x4/0x6/0x8/0xA/0xC/0xE/0x10 — the same slot->value map   */
/*      as the non-Gte form's R0.t2/R0.t4/R1.t1/R1.t2/R1.t3/R0.t0/R0.t1/  */
/*      R0.t3/R1.t0. The engine's own register-exact port                 */
/*      sh1x_rot_matrix_zxy_neg (sh1_render.c:2880-2914) is therefore the      */
/*      bone-0 builder here too.                                          */
/*   3. The world matrices compose down the parent chain exactly like     */
/*      GsGetLws (parent_world * local, integer Q12 rotation + Q8         */
/*      translation — the MulMatrix0 discipline).                        */
/*   4. The skinned write maps each bone's engine-frame world to the GLB   */
/*      frame with the project-wide S = diag(1,-1,-1) conjugation         */
/*      (M_gl = S*M_eng*S, t_gl = (x,-y,-z); the same idiom the item      */
/*      binder uses — sh1_render.c:2810-2858), then skins the GLB's       */
/*      vertices through the joint's inverseBindMatrices exactly like a   */
/*      glTF skinning viewer (skinned = W_j * IBM_j * v).                 */
/*                                                                        */
/* The actor TRS sources, in the engine's own precedence:                 */
/*   - --cutscene (W93-D): Dms_CharacterTransformGet per tick for the     */
/*     chara's DMS entry (the drivers' own API — map0_s00_2.c:229).       */
/*   - the room's charaSpawns (the Game_NpcRoomInitSpawn exec,            */
/*     sh1_mapdata.c:614-656) when the cutscene has no record for the     */
/*     chara — one instance per spawn, at the spawn position + the q0_8   */
/*     heading (npc_main.c:147-151).                                      */
/*   - --chara-pos/--chara-rot (the standalone render path; an explicit
 *     --chara-pos/--chara-rot OVERRIDES both sources above — the port's
 *     sh1_chara_set_standalone_trs clears dmsIdx/hasSpawn first).        */
/* ==================================================================== */

#include <strings.h>  /* strcasecmp (the map-table registry lookups) */
#include <stdbool.h>   /* the HARRY_BASE_ANIM_INFOS table's true/false */
#include "sh1_anm.h"   /* W134-A3: the runtime's public API face (signature-checked) */

#define ANM_Q12_SHIFT 12
#define ANM_Q12(x) ((int32_t)((x) * (float)(1 << ANM_Q12_SHIFT)))
#define ANM_Q12_MULT_PRECISE(a, b) \
    ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> ANM_Q12_SHIFT))
#define ANM_Q12_FRACT(x) ((x) & 0xFFF)
#define ANM_FP_FROM(x, shift) ((x) >> (shift))
#define ANM_NO_VALUE (-1)

#define ANM_Q12_ANGLE_360 4096          /* Q12_ANGLE(360.0f) — anim.c:64 */
#define ANM_DT_Q12 136   /* g_DeltaTime @ interval 2 (game_main.c:289-292:
                          * 526 hblanks * 1063 >> 12 = 136 per 30 Hz tick) */

/* W135-A3: the WEAPON ANM region's keyframe extent in the unified space —
 * FS_BUFFER_12 - FS_BUFFER_0 = 89012 = dataOffset + 568*keyframeDataSize
 * (fs_queue.h:23 "Used for weapon anim" — the first row past HB_BASE.ANM's
 * own 568 rows); the region ends at FS_BUFFER_4's map boundary 676
 * (fs_queue.h:24) — 108 rows total. GameFs_WeaponInfoUpdate's
 * Fs_QueueStartRead(FILE_ANIM_HB_WEP*_ANM, FS_BUFFER_12) sites:
 * player_control.c:8427-8464. (sh1_anm_map_infos.h's SH1_ANM_WEAPON_KF_*
 * twins state the same law at the generated table.) */
#define ANM_WEP_KF_BASE 568
#define ANM_WEP_KF_END 676

/* HARRY_UPPER_BODY_BONE_MASK = BITMASK_RANGE(HarryBone_Root,
 * HarryBone_RightHand) = bits 0..10 (player.h:23); LOWER = bits 11..17
 * (player.h:24). */
#define ANM_HARRY_UPPER_MASK 0x000007FFu
#define ANM_HARRY_LOWER_MASK 0x0001F800u

/* ANIM_STATUS (anim.h:50-51): status = (animIdx << 1) | isActive */
#define ANIM_STATUS(animIdx, isActive) \
    (((animIdx) << 1) | ((isActive) ? 1 : 0))

#define ANM_MAX_BONES 64
#define ANM_MAX_CHARAS 6  /* W111: the decomp's own NPC_COUNT_MAX (chara.h:14) — the 6-slot NPC work array the finale roster fills */
#define ANM_MAX_INSTANCES 16

/* defined later in the unity build (sh1_mapdata.c:678, non-static) — the
 * main room's own floor plane, the charaSpawn vy datum */
extern float g_mapdataPlaneY;
/* W188: the spawn-floor probe (sh1_mapdata.c's seam -- the boot scene's
 * own Collision_SurfaceGet stand-in) */
extern float sh1x_floor_at_engine(float x, float zEngine);
/* W143 (the owner's log prune): the verbose tier accessor (sh1_main.c). */
#include "sh1_log.h" /* W155: the canonical log law */
extern int sh1_log_verbose(void);

/* ==================================================================== */
/* the .ANM file (s_AnmHeader, anm.h:5-28)                                */
/* ==================================================================== */
typedef struct {
    uint8_t *buf;
    size_t   size;
    int32_t  dataOffset;           /* 0x0  u16 */
    int32_t  rotationBoneCount;    /* 0x2  u8  */
    int32_t  translationBoneCount;  /* 0x3  u8  */
    int32_t  keyframeDataSize;     /* 0x4  u16 == rot*9 + tra*3 */
    int32_t  boneCount;            /* 0x6  u8  */
    uint32_t activeBoneFlags;      /* 0x8  u32 */
    int32_t  fileSize;             /* 0xC  u32 (validated, informational) */
    int32_t  keyframeCount;        /* 0x10 u16 */
    int32_t  scaleLog2;            /* 0x12 u8  */
    int32_t  rootYOffset;          /* 0x13 u8  */
    /* s_AnmBindPose per bone (anm.h:5-11): parentBone, rotationDataIdx,
     * translationDataIdx, translationInitial[3] */
    int8_t parent[ANM_MAX_BONES];
    int8_t rotIdx[ANM_MAX_BONES];
    int8_t traIdx[ANM_MAX_BONES];
    int8_t traInit[ANM_MAX_BONES][3];
    /* W96: the headerless MAP ANM block (HB_M0S00.ANM etc.) — the engine
     * loads it raw at FS_BUFFER_4 (player_control.c:8290-8304) = global
     * keyframe 676 in the unified space the anim tables index (the map
     * rows' kf 676-1026, map0_s00_anim_info.c). No header, no bind poses —
     * the BASE file's bone tables apply (one skeleton, two buffers). */
    uint8_t *mapBuf;              /* NULL = not loaded */
    size_t   mapSize;
    int32_t  mapKfBase;           /* the global kf where the block sits (676) */
    int32_t  mapKfCount;           /* usable kf = size / keyframeDataSize */
    char mapPath[512];
    /* W135-A3: the headerless WEAPON ANM block (HB_WEP1..53.ANM) — the
     * engine's FS_BUFFER_12 (fs_queue.h:23 "Used for weapon anim";
     * GameFs_WeaponInfoUpdate reads the equipped weapon's file there,
     * player_control.c:8427-8464) = global keyframe 568 in the unified
     * space (FS_BUFFER_12 - FS_BUFFER_0 = 89012 = dataOffset + 568*
     * keyframeDataSize — the first row past HB_BASE.ANM's own 568 rows;
     * the region ends at FS_BUFFER_4's 676). No header, no bind poses —
     * the BASE file's bone tables apply (one skeleton, three buffers:
     * base + weapon + map). */
    uint8_t *wepBuf;              /* NULL = no weapon equipped */
    size_t   wepSize;
    int32_t  wepKfBase;           /* 568 (the FS_BUFFER_12 boundary) */
    int32_t  wepKfCount;           /* usable kf = size / keyframeDataSize */
    char wepPath[512];
    char path[512];
} Sh1Anm;

static int sh1_anm_load_buf(Sh1Anm *a, uint8_t *buf, size_t len,
                            const char *label) {
    /* the parse core — the FILE loader and the GLB's embedded anmRaw both
     * land here (W110: a player needs ONLY the GLB; the extras' anmRaw IS
     * the byte-exact ANIM/<animFile> file) */
    memset(a, 0, sizeof(*a));
    snprintf(a->path, sizeof(a->path), "%s", label);
    if (len < 26) {
        LOG_ERR("anm: %s: %zu B is not an ANM file\n", label, len);
        free(buf);
        return 0;
    }
    a->buf = buf;
    a->size = len;
    const uint8_t *b = buf;
    a->dataOffset           = b[0] | (b[1] << 8);
    a->rotationBoneCount    = b[2];
    a->translationBoneCount = b[3];
    a->keyframeDataSize     = b[4] | (b[5] << 8);
    a->boneCount            = b[6];
    a->activeBoneFlags      = (uint32_t)b[8] | ((uint32_t)b[9] << 8) |
                              ((uint32_t)b[10] << 16) | ((uint32_t)b[11] << 24);
    a->fileSize             = (uint32_t)b[12] | ((uint32_t)b[13] << 8) |
                              ((uint32_t)b[14] << 16) | ((uint32_t)b[15] << 24);
    a->keyframeCount        = b[16] | (b[17] << 8);
    a->scaleLog2            = b[18];
    a->rootYOffset          = b[19];
    if (a->boneCount < 2 || a->boneCount > ANM_MAX_BONES) {
        LOG_ERR("anm: %s: boneCount %d out of range\n", label, a->boneCount);
        free(buf); a->buf = NULL;
        return 0;
    }
    if (a->keyframeCount < 1 ||
        a->keyframeDataSize !=
            a->rotationBoneCount * 9 + a->translationBoneCount * 3) {
        LOG_ERR("anm: %s: header inconsistent (keyframeDataSize %d "
                "!= %d*9+%d*3)\n", label, a->keyframeDataSize,
                a->rotationBoneCount, a->translationBoneCount);
        free(buf); a->buf = NULL;
        return 0;
    }
    if ((size_t)(20 + a->boneCount * 6) > a->size ||
        (size_t)a->dataOffset +
            (size_t)a->keyframeDataSize * (size_t)a->keyframeCount > a->size) {
        LOG_ERR("anm: %s: data overruns the %zu B buffer "
                "(header fileSize %d)\n", label, a->size, a->fileSize);
        free(buf); a->buf = NULL;
        return 0;
    }
    for (int i = 0; i < a->boneCount; i++) {
        const uint8_t *p = b + 20 + 6 * i;
        a->parent[i]      = (int8_t)p[0];
        a->rotIdx[i]      = (int8_t)p[1];
        a->traIdx[i]      = (int8_t)p[2];
        a->traInit[i][0]  = (int8_t)p[3];
        a->traInit[i][1]  = (int8_t)p[4];
        a->traInit[i][2]  = (int8_t)p[5];
        /* B2-F8: the bind-table channel indices must address the loaded
         * tables — the engine indexes boneCoords[]/the channel arrays
         * raw (anim.c:46) and trusts the file; the PoC's exact-size
         * tables make an out-of-range index a wild read, so reject it */
        if (a->parent[i] >= a->boneCount ||
            a->rotIdx[i] >= a->rotationBoneCount ||
            a->traIdx[i] >= a->translationBoneCount) {
            LOG_ERR("anm: %s: bone %d's bind index out of range "
                    "(parent %d / rot %d / tra %d vs %d bones, %d rot, "
                    "%d tra channels)\n", label, i, a->parent[i],
                    a->rotIdx[i], a->traIdx[i], a->boneCount,
                    a->rotationBoneCount, a->translationBoneCount);
            free(buf); a->buf = NULL;
            return 0;
        }
    }
    LOG_DBG("[anm] %s: %d bones (%d rot + %d tra channels), %d keyframes, "
           "kfDataSize %d, scaleLog2 %d, rootYOffset %d, activeBoneFlags "
           "0x%08X\n", a->path, a->boneCount, a->rotationBoneCount,
           a->translationBoneCount, a->keyframeCount, a->keyframeDataSize,
           a->scaleLog2, a->rootYOffset, a->activeBoneFlags);
    return 1;
}

static int sh1_anm_load(Sh1Anm *a, const char *path) {
    long len = 0;
    uint8_t *buf = (uint8_t *)read_whole_file(path, &len);
    if (!buf) {
        LOG_ERR("anm: cannot open %s (not an ANM file?)\n", path);
        return 0;
    }
    return sh1_anm_load_buf(a, buf, (size_t)len, path);
}

static void sh1_anm_free(Sh1Anm *a) {
    free(a->buf);
    a->buf = NULL;
    /* B2-F2: the map-ANM block is owned here too — the old form leaked
     * the ~54 KB block per player chara at every free/shutdown; the
     * W135-A3 weapon block (FS_BUFFER_12) is the same owned class */
    free(a->mapBuf);
    a->mapBuf = NULL;
    a->mapKfBase = 0;
    a->mapKfCount = 0;
    free(a->wepBuf);
    a->wepBuf = NULL;
    a->wepKfBase = 0;
    a->wepKfCount = 0;
}

/* ==================================================================== */
/* the GsCOORDINATE2 port: rotation Q12 3x3 (row-major, v' = M*v — the    */
/* GTE MulMatVec convention, swanstation gte.c) + translation Q8       */
/* meters, engine y-down frame                                           */
/* ==================================================================== */
typedef struct {
    int32_t m[9];
    int32_t t[3];
    int32_t flg;
} AnmBoneCoord;

/* ==================================================================== */
/* the s_Model port (the anim-relevant subset of game.h s_Model /         */
/* s_ModelAnim). The engine's Anim_BonesUpdate identifies the player by  */
/* pointer identity (boneCoords == &g_SysWork.playerBoneCoords[Root],    */
/* anim.c:100) and reads PLAYER_EXTRA().disabledAnimBoneFlags (anim.c:   */
/* 103) — the port carries both as model fields the caller owns          */
/* (player_control.c:1250-1260 sets the mask between the two passes);    */
/* identical semantics for the player, and NPCs (isPlayer 0) ignore the  */
/* mask exactly like the engine's else-branch (anim.c:107).              */
/* ==================================================================== */
typedef struct {
    int32_t  time;        /* Q19.12 keyframe time */
    int32_t  keyframeIdx;
    int32_t  alpha;       /* Q12 */
    uint8_t  status;      /* packed ANIM_STATUS */
} AnmModelState;

typedef struct {
    AnmModelState anim;
    uint32_t flags;        /* e_AnimFlags (anim.h:10-15) */
    int      isPlayer;
    uint32_t disabledMask;
} AnmModel;

/* e_AnimFlags (include/bodyprog/chara/anim.h:10-15, VERBATIM) */
enum { AnmFlag_None = 0, AnmFlag_Unlocked = 1 << 0, AnmFlag_Visible = 1 << 1 };

struct AnmInfoS;
typedef void (*AnmPlaybackFn)(AnmModel *model, const Sh1Anm *anmHdr,
                              AnmBoneCoord *boneCoords,
                              const struct AnmInfoS *animInfo, int32_t dtQ12);
typedef struct AnmInfoS {
    AnmPlaybackFn playbackFunc;
    uint8_t  status;
    int8_t   hasVariableDuration;
    uint8_t  linkStatus;
    int32_t  duration;     /* q19_12 (the neutral constant where variable) */
    int16_t  startKeyframeIdx;
    int16_t  endKeyframeIdx;
} AnmInfo;

/* Anim_TimestepGet (anim.c:17-29, VERBATIM — g_DeltaTime as a param) */
static int32_t anm_timestep_get(const AnmModel *model, const AnmInfo *info,
                                int32_t dtQ12) {
    if (model->flags & AnmFlag_Unlocked)
        return ANM_Q12_MULT_PRECISE(info->duration, dtQ12);
    return 0;
}

/* Anim_BonesInit (anim.c:31-69, VERBATIM) — bone 0 carries the IDENTITY
 * GsInitCoordinate2 writes (anim.c:39): GsInitCoordinate2(NULL, boneCoords)
 * copies GsIDMATRIX — the unit matrix: rotation diag Q12(360) = 4096,
 * zero translation, flg 0 (libgs matrix.o @0x8009507C; GsIDMATRIX is the
 * .bss unit matrix GsInitGraph2 fills, gs_001.o @0x80094900; the decomp's
 * own comment at items/item_screens_3.c:3529: "base->coord is set to
 * identity matrix (GsIDMATRIX)").  The memset gives t = 0 / flg = 0; the
 * diagonal below completes the GsIDMATRIX copy.  The super chain lives
 * in the header's parent table (the port composes by index). */
static void anm_bones_init(const Sh1Anm *a, AnmBoneCoord *bc) {
    memset(&bc[0], 0, sizeof(AnmBoneCoord));
    for (int i = 0; i < 3; i++)
        bc[0].m[i * 3 + i] = ANM_Q12_ANGLE_360;   /* the GsIDMATRIX diag */
    for (int boneIdx = 1; boneIdx < a->boneCount; boneIdx++) {
        /* no translation channel: copy translationInitial (anim.c:49-55) */
        if (a->traIdx[boneIdx] < 0) {
            for (int i = 0; i < 3; i++)
                bc[boneIdx].t[i] =
                    (int32_t)a->traInit[boneIdx][i] << a->scaleLog2;
        }
        /* no rotation channel: identity matrix (anim.c:58-67) */
        if (a->rotIdx[boneIdx] < 0) {
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++)
                    bc[boneIdx].m[i * 3 + j] =
                        (j == i) ? ANM_Q12_ANGLE_360 : 0;
        }
    }
}

/* W96: the unified keyframe addressing — the engine's ONE keyframe space
 * (Anim_BonesUpdate: anmHdr + dataOffset + kfDataSize*kf, anim.c:94-96
 * — anmHdr is the base file; the weapon rows' kf 568+ live in the
 * FS_BUFFER_12 weapon block and the map rows' kf 676+ in the FS_BUFFER_4
 * map block instead). kf < keyframeCount -> the base file; 568..675 ->
 * the weapon block (the FS_BUFFER_12 mirror, W135-A3); kf >= mapKfBase
 * -> the map block (the base file's own kf 0-567 stays base-file-only,
 * exactly the engine's own buffers). */
static const uint8_t *anm_frame_data(const Sh1Anm *a, int32_t kf) {
    /* B2-F1: the kf is CLAMPED into the loaded blocks — the engine's
     * own arithmetic is unclamped (anim.c:94-97 `frame0Data = anmHdr +
     * dataOffset + kfDataSize*keyframe0`) and survives only because the
     * FS buffers are sector-padded (the map read is 55,296 B for the
     * 54,784-B file, inside FS_BUFFER_0's 0x2E630 slack); the PoC's
     * exact-size heap would over-read ~71 KB on the PlayOnce end+1
     * sample of a map row ending at the block's last kf. The clamp is
     * the engine's own CLAMP discipline (dms.c:316) applied to the
     * frame index; kfs in the UNLOADED weapon gap 568..675 (no weapon
     * equipped — the engine's own uncopied FS_BUFFER_12 state) clamp to
     * the base file's last kf. */
    if (kf < 0) kf = 0;
    /* W135-A3: the weapon region — FS_BUFFER_12's 108-row extent
     * (kf 568..675, fs_queue.h:23/:24; every weapon row's authored
     * range lies inside its own file's rows, verified per weapon: the
     * axe 568..635 = local 0..67 of the 68-row HB_WEP1.ANM, etc.).
     * (sh1_anm_map_infos.h is included below the playback fn defs —
     * its SH1_ANM_WEAPON_* twins state the same law at the table.) */
    if (a->wepBuf && kf >= ANM_WEP_KF_BASE && kf < ANM_WEP_KF_END) {
        if (kf < a->wepKfBase + a->wepKfCount)
            return a->wepBuf +
                (size_t)a->keyframeDataSize * (size_t)(kf - a->wepKfBase);
        kf = a->wepKfBase + a->wepKfCount - 1;   /* the pad-slack read */
        return a->wepBuf +
            (size_t)a->keyframeDataSize * (size_t)(kf - a->wepKfBase);
    }
    if (a->mapBuf && kf >= a->mapKfBase) {
        if (kf < a->mapKfBase + a->mapKfCount)
            return a->mapBuf +
                (size_t)a->keyframeDataSize * (size_t)(kf - a->mapKfBase);
        kf = a->mapKfBase + a->mapKfCount - 1;   /* the pad-slack read */
        return a->mapBuf +
            (size_t)a->keyframeDataSize * (size_t)(kf - a->mapKfBase);
    }
    if (a->keyframeCount > 0 && kf > a->keyframeCount - 1)
        kf = a->keyframeCount - 1;
    return a->buf + a->dataOffset +
        (size_t)a->keyframeDataSize * (size_t)kf;
}

/* Anim_BonesUpdate (anim.c:71-179, VERBATIM; the player identity + the
 * disabled mask come from the model — see the AnmModel note above). */
static void anm_bones_update(const Sh1Anm *a, const AnmModel *model,
                             AnmBoneCoord *boneCoords,
                             int32_t keyframe0, int32_t keyframe1,
                             int32_t alpha) {
    const uint8_t *frame0Data = anm_frame_data(a, keyframe0);
    const uint8_t *frame0RotData = frame0Data + a->translationBoneCount * 3;
    const uint8_t *frame1Data = anm_frame_data(a, keyframe1);
    const uint8_t *frame1RotData = frame1Data + a->translationBoneCount * 3;
    uint32_t activeBoneFlags = model->isPlayer
        ? ~model->disabledMask    /* anim.c:103 */
        : a->activeBoneFlags;     /* anim.c:107 */

    for (int boneIdx = 1; boneIdx < a->boneCount; boneIdx++) {
        /* anim.c:119's gate is `activeBoneFlags & (1 << boneIdx)` — on the
         * MIPS target that is SLLV, which masks the variable shift amount
         * to the low 5 bits: the engine tests bit (boneIdx & 31), so bones
         * 32..63 re-test bits 0..31 of the mask (the >32-bone charas' own
         * law — MTH.ANM 44 bones / WRM.ANM 53, activeBoneFlags
         * 0xFFFFFFFF: every channel-bearing bone past 31 rides its WRAPPED
         * bit, e.g. the Floatstinger's tentacle segments 32..43). The bare
         * `1u << boneIdx` was UB in ISO C for boneIdx >= 32 — x86-64's SHL
         * happens to apply the same 5-bit count mask (the accidental match,
         * now the guaranteed law), but AArch64's LSL does NOT mask and
         * yields 0, so bones 32+ would never take their channels there.
         * The `& 31` spells the engine's own wrap as defined C (the W194
         * #993 class: the hardware wrap replicated, not modernized). */
        if (activeBoneFlags & (1u << (boneIdx & 31))) {
            AnmBoneCoord *c = &boneCoords[boneIdx];
            c->flg = 0;
            int32_t scaleLog2 = a->scaleLog2;

            int32_t traIdx = a->traIdx[boneIdx];
            if (traIdx >= 0) {
                const int8_t *f0 = (const int8_t *)frame0Data + traIdx * 3;
                const int8_t *f1 = (const int8_t *)frame1Data + traIdx * 3;
                for (int i = 0; i < 3; i++) {
                    /* anim.c:135-136 */
                    c->t[i] = (int32_t)(*f0 << scaleLog2) +
                        ((((*f1) - (*f0)) * alpha) >> (ANM_Q12_SHIFT - scaleLog2));
                    f0++; f1++;
                }
                if (traIdx == 0)
                    c->t[1] -= a->rootYOffset;   /* anim.c:142-145 */
            }
            int32_t rotIdx = a->rotIdx[boneIdx];
            if (rotIdx >= 0) {
                const int8_t *f0 = (const int8_t *)frame0RotData + rotIdx * 9;
                const int8_t *f1 = (const int8_t *)frame1RotData + rotIdx * 9;
                for (int i = 0; i < 3; i++) {
                    for (int j = 0; j < 3; j++) {
                        /* anim.c:160-161 */
                        c->m[i * 3 + j] = (int32_t)(*f0 << 5) +
                            ((((*f1) - (*f0)) * alpha) >> 7);
                        f0++; f1++;
                    }
                }
            }
        }
    }
    /* copy player hips translation to torso (anim.c:171-178) —
     * HarryBone_Torso = 1, HarryBone_Hips = 11 (harry.h:82/:92) */
    if (model->isPlayer) {
        for (int i = 0; i < 3; i++)
            boneCoords[1].t[i] = boneCoords[11].t[i];
    }
}

/* Anim_InfoGet (anim.c:181-203) — the base table only (mapAnimInfos NULL
 * is the engine's own pre-overflow state, ModelAnim_AnimInfoSet
 * shared.h:425-429) */
static const AnmInfo *anm_info_get(const AnmModel *model,
                                   const AnmInfo *baseAnimInfos) {
    return &baseAnimInfos[model->anim.status];
}

/* Anim_PlayOnce (anim.c:223-282, VERBATIM) */
static void anm_play_once(AnmModel *model, const Sh1Anm *anmHdr,
                          AnmBoneCoord *boneCoords, const AnmInfo *animInfo,
                          int32_t dtQ12) {
    int setNewAnimStatus = 0;
    int32_t timestep = anm_timestep_get(model, animInfo, dtQ12);
    int32_t newTime = model->anim.time;
    int32_t newKeyframeIdx = ANM_FP_FROM(newTime, ANM_Q12_SHIFT);
    if (timestep != 0) {
        newTime += timestep;
        int32_t endTime = ANM_Q12((float)animInfo->endKeyframeIdx);
        if (newTime >= endTime) {
            newTime = endTime;
            setNewAnimStatus = 1;
        } else {
            int32_t startTime = ANM_Q12((float)animInfo->startKeyframeIdx);
            if (newTime <= startTime) {
                newTime = startTime;
                setNewAnimStatus = 1;
            }
        }
        newKeyframeIdx = ANM_FP_FROM(newTime, ANM_Q12_SHIFT);
    }
    int32_t alpha = ANM_Q12_FRACT(newTime);
    if ((model->flags & AnmFlag_Unlocked) || (model->flags & AnmFlag_Visible))
        anm_bones_update(anmHdr, model, boneCoords, newKeyframeIdx,
                         newKeyframeIdx + 1, alpha);
    model->anim.time = newTime;
    model->anim.keyframeIdx = newKeyframeIdx;
    model->anim.alpha = 0;
    if (setNewAnimStatus)
        model->anim.status = animInfo->linkStatus;
}

/* Anim_PlayLoop (anim.c:284-341, VERBATIM) */
static void anm_play_loop(AnmModel *model, const Sh1Anm *anmHdr,
                          AnmBoneCoord *boneCoords, const AnmInfo *animInfo,
                          int32_t dtQ12) {
    int32_t startKeyframeIdx = animInfo->startKeyframeIdx;
    int32_t endKeyframeIdx = animInfo->endKeyframeIdx;
    int32_t nextStartKeyframeIdx = endKeyframeIdx + 1;
    int32_t keyframeCount = nextStartKeyframeIdx - startKeyframeIdx;
    int32_t startTime = ANM_Q12((float)startKeyframeIdx);
    int32_t nextStartTime = ANM_Q12((float)nextStartKeyframeIdx);
    int32_t duration = ANM_Q12((float)keyframeCount);
    int32_t timestep = anm_timestep_get(model, animInfo, dtQ12);
    int32_t newTime = model->anim.time + timestep;
    while (newTime < startTime) newTime += duration;
    while (newTime >= nextStartTime) newTime -= duration;
    int32_t newKeyframeIdx0 = ANM_FP_FROM(newTime, ANM_Q12_SHIFT);
    int32_t newKeyframeIdx1 = newKeyframeIdx0 + 1;
    if (newKeyframeIdx1 == nextStartKeyframeIdx)
        newKeyframeIdx1 = startKeyframeIdx;
    int32_t alpha = ANM_Q12_FRACT(newTime);
    if ((model->flags & AnmFlag_Unlocked) || (model->flags & AnmFlag_Visible))
        anm_bones_update(anmHdr, model, boneCoords, newKeyframeIdx0,
                         newKeyframeIdx1, alpha);
    model->anim.time = newTime;
    model->anim.keyframeIdx = newKeyframeIdx0;
    model->anim.alpha = 0;
}

/* Anim_BlendLinear (anim.c:343-400, VERBATIM) */
static void anm_blend_linear(AnmModel *model, const Sh1Anm *anmHdr,
                             AnmBoneCoord *boneCoords, const AnmInfo *animInfo,
                             int32_t dtQ12) {
    int setNewAnimStatus = 0;
    int32_t startKeyframeIdx = animInfo->startKeyframeIdx;
    int32_t endKeyframeIdx = animInfo->endKeyframeIdx;
    if (startKeyframeIdx == ANM_NO_VALUE)
        startKeyframeIdx = model->anim.keyframeIdx;    /* anim.c:356-359 */
    int32_t timestep = anm_timestep_get(model, animInfo, dtQ12);
    int32_t alpha = model->anim.alpha;
    alpha += timestep;
    if (alpha >= ANM_Q12(0.5f))
        model->anim.time = ANM_Q12((float)endKeyframeIdx);
    else
        model->anim.time = ANM_Q12((float)startKeyframeIdx);
    if (alpha >= ANM_Q12(1.0f)) {
        startKeyframeIdx = endKeyframeIdx;
        model->anim.keyframeIdx = endKeyframeIdx;
        alpha = 0;
        setNewAnimStatus = 1;
    }
    if ((model->flags & AnmFlag_Unlocked) || (model->flags & AnmFlag_Visible))
        anm_bones_update(anmHdr, model, boneCoords, startKeyframeIdx,
                         endKeyframeIdx, alpha);
    model->anim.alpha = alpha;
    if (setNewAnimStatus)
        model->anim.status = animInfo->linkStatus;
}

/* Anim_BlendEaseOut (anim.c:402-458, VERBATIM; Math_Sin is the raw LUT
 * lookup — sh_sin_q12, sh1_scene.c:901-906). The decomp's own table has
 * NO BlendEaseOut row (anim.h's "@unused?" doc note) — HARRY_BASE_ANIM_
 * INFOS never calls it either; kept for the complete Anim_* chain. */
#if defined(__GNUC__)
__attribute__((unused))
#endif
static void anm_blend_ease_out(AnmModel *model, const Sh1Anm *anmHdr,
                               AnmBoneCoord *boneCoords,
                               const AnmInfo *animInfo, int32_t dtQ12) {
    int32_t startKeyframeIdx = animInfo->startKeyframeIdx;
    int32_t endKeyframeIdx = animInfo->endKeyframeIdx;
    int32_t timestep = 0;
    if (model->flags & AnmFlag_Unlocked)
        timestep = ANM_Q12_MULT_PRECISE(animInfo->duration, dtQ12);
    int32_t newAlpha = model->anim.alpha;
    int32_t alpha = newAlpha + timestep;
    model->anim.alpha = alpha;
    /* anim.c:433: sinVal = Math_Sin((alpha / 2) - Q12(0.25f)) */
    int32_t sinVal = sh_sin_q12((alpha / 2) - ANM_Q12(0.25f));
    newAlpha = (sinVal / 2) + ANM_Q12(0.5f);
    int32_t newTime;
    if (newAlpha >= ANM_Q12(0.5f))
        newTime = ANM_Q12((float)startKeyframeIdx);
    else
        newTime = ANM_Q12((float)endKeyframeIdx);
    alpha = newAlpha;
    model->anim.time = newTime;
    if ((model->flags & AnmFlag_Unlocked) || (model->flags & AnmFlag_Visible))
        anm_bones_update(anmHdr, model, boneCoords, startKeyframeIdx,
                         endKeyframeIdx, alpha);
    model->anim.keyframeIdx = ANM_FP_FROM(newTime, ANM_Q12_SHIFT);
}

/* ==================================================================== */
/* HARRY_BASE_ANIM_INFOS[57] — player_control.c:206-264, VERBATIM         */
/* (indexed by the packed status; ANIM_STATUS is anim.h:50-51). The      */
/* four variable-duration rows carry hasVariableDuration = true with     */
/* Player_VariableAnimDurationGet (player_control.c:344-483) — the PoC   */
/* has no controller/savegame, so duration holds that function's own      */
/* NEUTRAL branch (no stick, no grab, full health): WalkForward          */
/* Q12(22.0f) (player_control.c:427), RunForward Q12(30.0f) (:450),      */
/* WalkBackward Q12(23.0f) (:465). W217-E2: IdleExhausted has NO engine  */
/* constant — the live branch returns the exhaustion timer itself        */
/* (player_control.c:469-477: health < Q12(30) -> Q12(40)-health, else   */
/* Q12(exhaustionTimer>>12)); the row first becomes eligible at timer    */
/* >= Q12(10) (:3268, boot 0 at :8212), so the stand-in holds the        */
/* FIRST-ELIGIBLE value Q12(10.0f) — the floor of both live branches     */
/* (the W148 matched-branch law; the old 'engine 30 kf/s' cited no       */
/* decomp constant — 30 is the health threshold and the RunForward       */
/* rate). NO corpus driver writes state 55 (the cutscene_anim_status    */
/* census), so the stand-in is inert today.                              */
/* W99 re-audit F3: RunForward's neutral is 30.0 (the :449-450 no-stick  */
/* branch), not 32.0 (:441 is the stick-HELD branch) — corrected with    */
/* the citation.                                                          */
/* ==================================================================== */
#define HA_Still 0
#define HA_TransitionToStill 1
#define HA_WalkForward 2
#define HA_RunForward 3
#define HA_WalkBackward 4
#define HA_SidestepLeft 5
#define HA_SidestepRight 6
#define HA_RunLeft 7
#define HA_RunRight 8
#define HA_RunForwardWallStopRight 9
#define HA_RunForwardWallStopLeft 10
#define HA_RunForwardStumble 11
#define HA_TurnLeft 12
#define HA_TurnRight 13
#define HA_QuickTurnRight 14
#define HA_QuickTurnLeft 15
#define HA_JumpBackward 16
#define HA_LookAround 17
#define HA_RunLeftWallStop 18
#define HA_RunLeftStumble 19
#define HA_RunRightWallStop 20
#define HA_RunRightStumble 21
#define HA_FallForward 22
#define HA_FallBackward 23
#define HA_Kick 24
#define HA_Stomp 25
#define HA_Idle 26
#define HA_IdleExhausted 27

static AnmInfo HARRY_BASE_ANIM_INFOS[156] = {   /* 56 base + 20 weapon-gap + 80 map slots */
    /* rows 0-56: the base table VERBATIM (player_control.c:206-264). The
     * W96 map rows 76+ (the func_8007E8C0 copy of the map tables) are
     * appended at the table tail below; slots 56-75 are RUNTIME-ARMED per
     * equipped weapon (the W135-A3 GameFs_WeaponInfoUpdate copy law,
     * player_control.c:8409-8412 — sh1_anm_weapon_table_arm) and stay
     * zero-filled when no weapon is equipped, exactly the engine's own
     * uncopied slots for a weaponless Harry. */
    { anm_blend_linear, ANIM_STATUS(HA_Still,                   false), 0, ANIM_STATUS(HA_Still,                   true),  ANM_Q12(10.0f), ANM_NO_VALUE, 0   },
    { anm_play_loop,    ANIM_STATUS(HA_Still,                   true),  0, ANM_NO_VALUE,                                      ANM_Q12(30.0f), ANM_NO_VALUE, 1   },
    { anm_blend_linear, ANIM_STATUS(HA_TransitionToStill,       false), 0, ANIM_STATUS(HA_TransitionToStill,       true),  ANM_Q12(10.0f), ANM_NO_VALUE, 0   },
    { anm_play_loop,    ANIM_STATUS(HA_TransitionToStill,       true),  0, ANM_NO_VALUE,                                      ANM_Q12(0.0f),  0,           0   },
    { anm_blend_linear, ANIM_STATUS(HA_WalkForward,             false), 0, ANIM_STATUS(HA_WalkForward,             true),  ANM_Q12(50.0f), ANM_NO_VALUE, 1   },
    { anm_play_loop,    ANIM_STATUS(HA_WalkForward,             true),  1, ANM_NO_VALUE,                                      ANM_Q12(22.0f), 1,           23  },
    { anm_blend_linear, ANIM_STATUS(HA_RunForward,              false), 0, ANIM_STATUS(HA_RunForward,              true),  ANM_Q12(20.0f), ANM_NO_VALUE, 26  },
    { anm_play_loop,    ANIM_STATUS(HA_RunForward,              true),  1, ANM_NO_VALUE,                                      ANM_Q12(30.0f), 26,          45  },
    { anm_blend_linear, ANIM_STATUS(HA_WalkBackward,            false), 0, ANIM_STATUS(HA_WalkBackward,            true),  ANM_Q12(20.0f), ANM_NO_VALUE, 46  },
    { anm_play_loop,    ANIM_STATUS(HA_WalkBackward,            true),  1, ANM_NO_VALUE,                                      ANM_Q12(23.0f), 46,          69  },
    { anm_blend_linear, ANIM_STATUS(HA_SidestepLeft,            false), 0, ANIM_STATUS(HA_SidestepLeft,            true),  ANM_Q12(50.0f), ANM_NO_VALUE, 70  },
    { anm_play_loop,    ANIM_STATUS(HA_SidestepLeft,            true),  0, ANM_NO_VALUE,                                      ANM_Q12(30.0f), 70,          94  },
    { anm_blend_linear, ANIM_STATUS(HA_SidestepRight,           false), 0, ANIM_STATUS(HA_SidestepRight,           true),  ANM_Q12(50.0f), ANM_NO_VALUE, 95  },
    { anm_play_loop,    ANIM_STATUS(HA_SidestepRight,           true),  0, ANM_NO_VALUE,                                      ANM_Q12(30.0f), 95,          119 },
    { anm_blend_linear, ANIM_STATUS(HA_RunLeft,                 false), 0, ANIM_STATUS(HA_RunLeft,                 true),  ANM_Q12(20.0f), ANM_NO_VALUE, 121 },
    { anm_play_loop,    ANIM_STATUS(HA_RunLeft,                 true),  0, ANM_NO_VALUE,                                      ANM_Q12(20.0f), 121,         133 },
    { anm_blend_linear, ANIM_STATUS(HA_RunRight,                false), 0, ANIM_STATUS(HA_RunRight,                true),  ANM_Q12(20.0f), ANM_NO_VALUE, 136 },
    { anm_play_loop,    ANIM_STATUS(HA_RunRight,                true),  0, ANM_NO_VALUE,                                      ANM_Q12(20.0f), 136,         148 },
    { anm_blend_linear, ANIM_STATUS(HA_RunForwardWallStopRight, false), 0, ANIM_STATUS(HA_RunForwardWallStopRight, true),  ANM_Q12(50.0f), ANM_NO_VALUE, 150 },
    { anm_play_once,    ANIM_STATUS(HA_RunForwardWallStopRight, true),  0, ANIM_STATUS(HA_RunForwardWallStopRight, true),  ANM_Q12(15.0f), 150,         159 },
    { anm_blend_linear, ANIM_STATUS(HA_RunForwardWallStopLeft,  false), 0, ANIM_STATUS(HA_RunForwardWallStopLeft,  true),  ANM_Q12(50.0f), ANM_NO_VALUE, 160 },
    { anm_play_once,    ANIM_STATUS(HA_RunForwardWallStopLeft,  true),  0, ANIM_STATUS(HA_RunForwardWallStopLeft,  true),  ANM_Q12(15.0f), 160,         169 },
    { anm_blend_linear, ANIM_STATUS(HA_RunForwardStumble,       false), 0, ANIM_STATUS(HA_RunForwardStumble,       true),  ANM_Q12(50.0f), ANM_NO_VALUE, 170 },
    { anm_play_once,    ANIM_STATUS(HA_RunForwardStumble,       true),  0, ANIM_STATUS(HA_RunForwardStumble,       true),  ANM_Q12(15.0f), 170,         179 },
    { anm_blend_linear, ANIM_STATUS(HA_TurnLeft,                false), 0, ANIM_STATUS(HA_TurnLeft,                true),  ANM_Q12(50.0f), ANM_NO_VALUE, 180 },
    { anm_play_loop,    ANIM_STATUS(HA_TurnLeft,                true),  0, ANM_NO_VALUE,                                      ANM_Q12(15.0f), 180,         192 },
    { anm_blend_linear, ANIM_STATUS(HA_TurnRight,               false), 0, ANIM_STATUS(HA_TurnRight,               true),  ANM_Q12(50.0f), ANM_NO_VALUE, 193 },
    { anm_play_loop,    ANIM_STATUS(HA_TurnRight,               true),  0, ANM_NO_VALUE,                                      ANM_Q12(15.0f), 193,         205 },
    { anm_blend_linear, ANIM_STATUS(HA_QuickTurnRight,          false), 0, ANIM_STATUS(HA_QuickTurnRight,          true),  ANM_Q12(50.0f), ANM_NO_VALUE, 206 },
    { anm_play_once,    ANIM_STATUS(HA_QuickTurnRight,          true),  0, ANIM_STATUS(HA_QuickTurnRight,          true),  ANM_Q12(28.0f), 206,         217 },
    { anm_blend_linear, ANIM_STATUS(HA_QuickTurnLeft,           false), 0, ANIM_STATUS(HA_QuickTurnLeft,           true),  ANM_Q12(50.0f), ANM_NO_VALUE, 219 },
    { anm_play_once,    ANIM_STATUS(HA_QuickTurnLeft,           true),  0, ANIM_STATUS(HA_QuickTurnLeft,           true),  ANM_Q12(28.0f), 219,         230 },
    { anm_blend_linear, ANIM_STATUS(HA_JumpBackward,            false), 0, ANIM_STATUS(HA_JumpBackward,            true),  ANM_Q12(10.0f), ANM_NO_VALUE, 240 },
    { anm_play_once,    ANIM_STATUS(HA_JumpBackward,            true),  0, ANIM_STATUS(HA_JumpBackward,            true),  ANM_Q12(10.0f), 240,         247 },
    { anm_blend_linear, ANIM_STATUS(HA_LookAround,              false), 0, ANIM_STATUS(HA_LookAround,              true),  ANM_Q12(50.0f), ANM_NO_VALUE, 248 },
    { anm_play_loop,    ANIM_STATUS(HA_LookAround,              true),  0, ANM_NO_VALUE,                                      ANM_Q12(7.0f),  248,         320 },
    { anm_blend_linear, ANIM_STATUS(HA_RunLeftWallStop,         false), 0, ANIM_STATUS(HA_RunLeftWallStop,         true),  ANM_Q12(50.0f), ANM_NO_VALUE, 321 },
    { anm_play_once,    ANIM_STATUS(HA_RunLeftWallStop,         true),  0, ANIM_STATUS(HA_RunLeftWallStop,         true),  ANM_Q12(20.0f), 321,         336 },
    { anm_blend_linear, ANIM_STATUS(HA_RunLeftStumble,          false), 0, ANIM_STATUS(HA_RunLeftStumble,          true),  ANM_Q12(50.0f), ANM_NO_VALUE, 337 },
    { anm_play_once,    ANIM_STATUS(HA_RunLeftStumble,          true),  0, ANIM_STATUS(HA_RunLeftStumble,          true),  ANM_Q12(15.0f), 337,         349 },
    { anm_blend_linear, ANIM_STATUS(HA_RunRightWallStop,        false), 0, ANIM_STATUS(HA_RunRightWallStop,        true),  ANM_Q12(50.0f), ANM_NO_VALUE, 350 },
    { anm_play_once,    ANIM_STATUS(HA_RunRightWallStop,        true),  0, ANIM_STATUS(HA_RunRightWallStop,        true),  ANM_Q12(20.0f), 350,         365 },
    { anm_blend_linear, ANIM_STATUS(HA_RunRightStumble,         false), 0, ANIM_STATUS(HA_RunRightStumble,         true),  ANM_Q12(50.0f), ANM_NO_VALUE, 366 },
    { anm_play_once,    ANIM_STATUS(HA_RunRightStumble,         true),  0, ANIM_STATUS(HA_RunRightStumble,         true),  ANM_Q12(15.0f), 366,         378 },
    { anm_blend_linear, ANIM_STATUS(HA_FallForward,             false), 0, ANIM_STATUS(HA_FallForward,             true),  ANM_Q12(30.0f), ANM_NO_VALUE, 387 },
    { anm_play_once,    ANIM_STATUS(HA_FallForward,             true),  0, ANIM_STATUS(HA_FallForward,             true),  ANM_Q12(20.0f), 387,         417 },
    { anm_blend_linear, ANIM_STATUS(HA_FallBackward,            false), 0, ANIM_STATUS(HA_FallBackward,            true),  ANM_Q12(30.0f), ANM_NO_VALUE, 418 },
    { anm_play_once,    ANIM_STATUS(HA_FallBackward,            true),  0, ANIM_STATUS(HA_FallBackward,            true),  ANM_Q12(20.0f), 418,         456 },
    { anm_blend_linear, ANIM_STATUS(HA_Kick,                    false), 0, ANIM_STATUS(HA_Kick,                    true),  ANM_Q12(5.0f),  ANM_NO_VALUE, 457 },
    { anm_play_once,    ANIM_STATUS(HA_Kick,                    true),  0, ANIM_STATUS(HA_Kick,                    true),  ANM_Q12(20.0f), 457,         484 },
    { anm_blend_linear, ANIM_STATUS(HA_Stomp,                   false), 0, ANIM_STATUS(HA_Stomp,                   true),  ANM_Q12(5.0f),  ANM_NO_VALUE, 485 },
    { anm_play_once,    ANIM_STATUS(HA_Stomp,                   true),  0, ANIM_STATUS(HA_Stomp,                   true),  ANM_Q12(20.0f), 485,         502 },
    { anm_blend_linear, ANIM_STATUS(HA_Idle,                    false), 0, ANIM_STATUS(HA_Idle,                    true),  ANM_Q12(5.0f),  ANM_NO_VALUE, 503 },
    { anm_play_loop,    ANIM_STATUS(HA_Idle,                    true),  0, ANM_NO_VALUE,                                      ANM_Q12(10.0f), 503,         542 },
    { anm_blend_linear, ANIM_STATUS(HA_IdleExhausted,           false), 0, ANIM_STATUS(HA_IdleExhausted,           true),  ANM_Q12(5.0f),  ANM_NO_VALUE, 543 },
    { anm_play_loop,    ANIM_STATUS(HA_IdleExhausted,           true),  1, ANM_NO_VALUE,                                      ANM_Q12(10.0f), 543,         567 },
    /* W96->W135-A3: slots 56-75 = the WEAPON rows' table region — the
     * engine's GameFs_WeaponInfoUpdate copies the equipped weapon's 20
     * HARRY_WEAPON_ANIM_INFOS rows here at every weapon change
     * (player_control.c:8409-8412; weapon_anim_data.c — the generated
     * MI_WEAPON_INFOS table). Zero rows = the engine's own uncopied
     * state for a weaponless Harry (weaponAttack NO_VALUE, :8319-8321 —
     * the early return leaves whatever the prior state held; nothing
     * valid indexes them then; a PlayLoop stand-in would be INVENTED
     * engine data). The W135-A3 arm: sh1_anm_weapon_table_arm(). */
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    /* W113: rows 76+ are RUNTIME-ARMED per map — the engine's own law
     * (func_8007E8C0, player_control.c:8193-8205: the CURRENT map's
     * harryMapAnimInfos rows are copied at [76+i] at every map load; the
     * engine's real memory table is larger than the decomp's declared
     * [57] — the copy writes well past 76). The PoC previously hard-copied
     * ONLY map0_s00's 34 rows (statuses 76..109) — every OTHER map's
     * status rows fell off the end (CAFE's map0_s01 statuses 110/113/115
     * = the deterministic t>=6.2 SIGSEGV; the same class left other
     * cutscenes' map anims on stale rows). All 43 overlays' tables are
     * generated into sh1_anm_map_infos.h (tools/gen_map_anim_infos.py);
     * sh1_anm_map_table_arm() applies the copy loop verbatim. The boot
     * default arms map0_s00 (the OPEN world) at the player chara add. */
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
    { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }
    /* 80 map slots: the largest overlay table is map6_s04's 76 rows */
};

#include "sh1_anm_map_infos.h"

/* func_8007E8C0 (player_control.c:8193-8205), VERBATIM copy law: the
 * CURRENT map's rows go into HARRY_BASE_ANIM_INFOS[76+i]. Returns 1 =
 * armed, 0 = no overlay table for that file (a loud line, not silence). */
static int sh1_anm_map_table_arm(const char *mapAnmFile) {
    for (int t = 0;
         t < (int)(sizeof(g_mapAnimInfoTables) / sizeof(g_mapAnimInfoTables[0]));
         t++) {
        if (strcasecmp(g_mapAnimInfoTables[t].file, mapAnmFile) != 0) continue;
        int n = g_mapAnimInfoTables[t].count;
        if (n > 80) n = 80;
        for (int i = 0; i < n; i++)
            HARRY_BASE_ANIM_INFOS[76 + i] = g_mapAnimInfoTables[t].rows[i];
        for (int i = n; i < 80; i++)
            memset(&HARRY_BASE_ANIM_INFOS[76 + i], 0, sizeof(AnmInfo));
        if (getenv("FOGPOC_ANM_TRACE"))
            fprintf(stderr, "[anm-trace] map table %s armed: %d rows\n",
                    mapAnmFile, n);
        return 1;
    }
    LOG_WARN("[anm-chara] map table %s: no overlay table (unarmed)\n",
            mapAnmFile);
    return 0;
}
static int s_mapTableArmedDefault = 0;
static int sh1_anm_map_table_armed_default(void) { return s_mapTableArmedDefault; }
static void sh1_anm_map_table_arm_default_set(void) { s_mapTableArmedDefault = 1; }

/* W203-A: the engine's map-boot table arm, payload-INDEPENDENT —
 * g_MapOverlayHdr.harryMapAnimInfos is armed at map boot from the
 * overlay header (func_8007E8C0, player_control.c:8193-8205) and
 * re-armed per tick (Combat_AttackPerform, combat.c:124-137); the
 * func_8007FB94/func_8007FC48 status write is UNCONDITIONAL
 * (:8817-8886) and only the
 * RAW keyframe bytes ride the Fs_QueueStartRead + the synchronous
 * Fs_QueueWaitForEmpty (map7_s01_2.c:235-237). The cutscene tick's
 * payload-miss path arms the table from the compiled overlay tables
 * so the write's row stays resolvable (the playback then skips the
 * keyframe decode — the frozen-pose degradation). */
int sh1_anm_player_map_table_arm_only(const char *mapAnmFile) {
    return sh1_anm_map_table_arm(mapAnmFile);
}

/* ==================================================================== */
/* W135-A3 — THE WEAPON REGION (statuses 56..75, kf 568..675)             */
/*                                                                        */
/* THE ENGINE LAW (GameFs_WeaponInfoUpdate, player_control.c:8306-8468):  */
/* the equipped weapon's switch (:8317-8406) sets relAnimInfoIdx (the     */
/* weapon's row offset in HARRY_WEAPON_ANIM_INFOS, weapon_anim_data.c:17- */
/* 189 — the generated MI_WEAPON_INFOS) and the copy loop (:8409-8412)   */
/* overwrites HARRY_BASE_ANIM_INFOS[56..75] with that weapon's 20 rows   */
/* (the copy ALWAYS takes 20 rows — the shorter sets bleed into the next  */
/* weapon's rows, the decomp's own note weapon_anim_data.c:12-14; only   */
/* the weapon's OWN authored statuses 56..73 are ever driven).  The same  */
/* switch's Fs_QueueStartRead(FILE_ANIM_HB_WEP*_ANM, FS_BUFFER_12) sites */
/* (:8427-8464) read the weapon file's raw keyframes into the buffer at  */
/* global kf 568 (fs_queue.h:23 "Used for weapon anim") — the SECOND ANM */
/* source the engine keeps alive beside FS_BUFFER_4's map block; the     */
/* region ends at FS_BUFFER_4's 676 (fs_queue.h:24), 108 rows total.     */
/* NO CUTSCENE DRIVER FIRES THESE STATUSES (the A3 census: "none known,   */
/* but gameplay attacks do" — the equip/attack events are gameplay       */
/* input); the port's arming twin is the CLI --anm-weapon (the same      */
/* 20-row copy + the same FS_BUFFER_12 assign the engine's equip runs).  */
/* ==================================================================== */

/* the registry lookup: accepts the AttackType enum name ("Handgun"/
 * "AttackType_Handgun"), the HB_WEP file name ("HB_WEP4.ANM") or the
 * bare stem ("HB_WEP4"). HB_WEP2 binds TWO attacks (Hammer rowOffset 10,
 * SteelPipe 20 — player_control.c:8340-8357's shared case); a file-name
 * lookup takes the FIRST registry row (Hammer — the engine's own case
 * order, :8345 checks Hammer before SteelPipe). */
static const AnmWeaponInfoTable *sh1_anm_weapon_find(const char *name,
                                                    char *fileOut,
                                                    size_t fileOutLen) {
    if (!name || !name[0]) return NULL;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", name);
    /* the ".ANM" suffix is optional; "AttackType_" too */
    size_t blen = strlen(buf);
    if (blen > 4 && strcasecmp(buf + blen - 4, ".ANM") == 0) {
        buf[blen - 4] = 0;
        blen -= 4;
    }
    char atk[64];
    snprintf(atk, sizeof(atk), "AttackType_%s", buf);
    for (int t = 0;
         t < (int)(sizeof(g_weaponAnimInfoTables) /
                   sizeof(g_weaponAnimInfoTables[0])); t++) {
        const AnmWeaponInfoTable *w = &g_weaponAnimInfoTables[t];
        if (strcasecmp(w->attack, atk) == 0 ||
            strcasecmp(w->file, buf) == 0) {
            if (fileOut) snprintf(fileOut, fileOutLen, "%s", w->file);
            return w;
        }
    }
    return NULL;
}

/* the copy loop, player_control.c:8409-8412 VERBATIM:
 *   for (i = 56; i < 76; i++)
 *       HARRY_BASE_ANIM_INFOS[i] = HARRY_WEAPON_ANIM_INFOS[(i-56) + relAnimInfoIdx];
 * One engine-side divergence, the decomp's OWN @bug (weapon_anim_data.c:15
 * "AttackType_HyperBlaster will copy past the end of this array?"):
 * HyperBlaster's rowOffset 132 + the 20-row copy reads rows 150/151,
 * past the 150-row table end — the engine reads adjacent .data. The port
 * stops at the table end (the two tail slots keep their prior rows) with
 * one loud note — never an OOB read. */
static int sh1_anm_weapon_table_arm(const AnmWeaponInfoTable *w) {
    int copied = 0;
    for (int i = 0; i < 20; i++) {
        if (w->rowOffset + i >= SH1_ANM_WEAPON_ROWS_MAX) {
            LOG_WARN("[anm-chara] weapon %s: the 20-row copy's row "
                    "%d reads past HARRY_WEAPON_ANIM_INFOS' %d-row end (the "
                    "engine's own @bug, weapon_anim_data.c:15 — the slot "
                    "keeps its prior row)\n", w->attack,
                    w->rowOffset + i, SH1_ANM_WEAPON_ROWS_MAX);
            break;
        }
        HARRY_BASE_ANIM_INFOS[56 + i] = w->rows[i];
        copied++;
    }
    if (getenv("FOGPOC_ANM_TRACE"))
        fprintf(stderr, "[anm-trace] weapon table %s (%s) armed: %d rows "
                "at slots 56..%d\n", w->file, w->attack, copied,
                55 + copied);
    return copied;
}

/* ---- W118-P1a: the NPC charas' OWN s_AnimInfo tables --------------------
 * The engine resolves an NPC's anim the same way the player's resolves:
 * Anim_CharaUpdate -> Anim_InfoGet (anim.c:181-203) -> the chara's own
 * table row [status] -> the row's playbackFunc. The decomp carries the
 * principal cutscene NPCs' tables as the commented reconstructions in
 * the character headers (the census tools/chara_anim_infos.json
 * transcribes them — "animInfoSource: header transcription"); the rows
 * below are VERBATIM. The status indexes the array directly
 * (ANIM_STATUS(animIdx, isActive) = (animIdx << 1) | isActive —
 * anim.h:50-51 — the /false rows at the even, the /true rows at the
 * odd indexes, so the table count is the chara's own status range). */
/* BLOODY_LISA_ANIM_INFOS (bloody_lisa.h:23-28, the census's BLS.ANM
 * entry — 4 statuses; bloody_lisa.c:42 Chara_AnimUpdate passes it):
 *   [0] Still/false: BlendLinear rate  0 kfEnd   0 (the frozen spawn)
 *   [1] Still/true : PlayLoop   rate 30 kfEnd   1
 *   [2] Walk/false : BlendLinear rate 10 kfEnd   0 -> link [3]
 *   [3] Walk/true  : PlayOnce   rate 10 kf 0..100 -> link [3] (the
 *   self-link holds the final frame) */
static const AnmInfo NPC_BLOODY_LISA_ANIM_INFOS[] = {
    { anm_blend_linear, ANIM_STATUS(0, 0), 0, 0,
      ANM_Q12(0.0f),  ANM_NO_VALUE, 0 },
    { anm_play_loop,   ANIM_STATUS(0, 1), 0, ANM_NO_VALUE,
      ANM_Q12(30.0f), ANM_NO_VALUE, 1 },
    { anm_blend_linear, ANIM_STATUS(1, 0), 0, ANIM_STATUS(1, 1),
      ANM_Q12(10.0f), ANM_NO_VALUE, 0 },
    { anm_play_once,   ANIM_STATUS(1, 1), 0, ANIM_STATUS(1, 1),
      ANM_Q12(10.0f), 0,          100 },
};
/* LISA_ANIM_INFOS (lisa.h:63-100 VERBATIM, the commented
 * reconstruction — 36 statuses, LisaAnim_0..17 x false/true;
 * lisa.c:48 Chara_AnimUpdate passes it). The three NURSE1 rows the
 * driver writes: [3] LisaAnim_1/true PlayLoop rate 5 kf 0-9 (case 8,
 * map7_s01_2.c:293), [29] LisaAnim_14/true PlayOnce rate 10 kf
 * 437-547 (case 11, :309), [31] LisaAnim_15/true PlayOnce rate 10
 * kf 548-572 (case 17, :334) — cross-checked against the census's
 * LS.ANM subAnims idx 3/29/31 kfEnds 9/547/572. */
static const AnmInfo NPC_LISA_ANIM_INFOS[] = {
    { anm_blend_linear, ANIM_STATUS(0, 0),  0, ANIM_STATUS(0, 0),
      ANM_Q12(0.0f),   ANM_NO_VALUE, 0 },
    { anm_play_loop,    ANIM_STATUS(0, 1),  0, ANM_NO_VALUE,
      ANM_Q12(30.0f),  ANM_NO_VALUE, 1 },
    { anm_blend_linear, ANIM_STATUS(1, 0),  0, ANIM_STATUS(1, 1),
      ANM_Q12(2.0f),   ANM_NO_VALUE, 0 },
    { anm_play_loop,    ANIM_STATUS(1, 1),  0, ANM_NO_VALUE,
      ANM_Q12(5.0f),   0,            9 },
    { anm_blend_linear, ANIM_STATUS(2, 0),  0, ANIM_STATUS(2, 1),
      ANM_Q12(5.0f),   ANM_NO_VALUE, 10 },
    { anm_play_loop,    ANIM_STATUS(2, 1),  0, ANM_NO_VALUE,
      ANM_Q12(20.0f),  10,           37 },
    { anm_blend_linear, ANIM_STATUS(3, 0),  0, ANIM_STATUS(3, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 38 },
    { anm_play_once,    ANIM_STATUS(3, 1),  0, ANIM_STATUS(3, 1),
      ANM_Q12(1.5f),   38,           58 },
    { anm_blend_linear, ANIM_STATUS(4, 0),  0, ANIM_STATUS(4, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 59 },
    { anm_play_once,    ANIM_STATUS(4, 1),  0, ANIM_STATUS(4, 1),
      ANM_Q12(5.0f),   59,           72 },
    { anm_blend_linear, ANIM_STATUS(5, 0),  0, ANIM_STATUS(5, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 73 },
    { anm_play_once,    ANIM_STATUS(5, 1),  0, ANIM_STATUS(5, 1),
      ANM_Q12(9.0f),   73,           189 },
    { anm_blend_linear, ANIM_STATUS(6, 0),  0, ANIM_STATUS(6, 1),
      ANM_Q12(5.0f),   ANM_NO_VALUE, 190 },
    { anm_play_loop,    ANIM_STATUS(6, 1),  0, ANM_NO_VALUE,
      ANM_Q12(5.0f),   190,          205 },
    { anm_blend_linear, ANIM_STATUS(7, 0),  0, ANIM_STATUS(7, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 206 },
    { anm_play_once,    ANIM_STATUS(7, 1),  0, ANIM_STATUS(7, 1),
      ANM_Q12(10.0f),  206,          227 },
    { anm_blend_linear, ANIM_STATUS(8, 0),  0, ANIM_STATUS(8, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 228 },
    { anm_play_once,    ANIM_STATUS(8, 1),  0, ANIM_STATUS(8, 1),
      ANM_Q12(10.0f),  228,          248 },
    { anm_blend_linear, ANIM_STATUS(9, 0),  0, ANIM_STATUS(9, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 249 },
    { anm_play_once,    ANIM_STATUS(9, 1),  0, ANIM_STATUS(9, 1),
      ANM_Q12(8.0f),   249,          283 },
    { anm_blend_linear, ANIM_STATUS(10, 0), 0, ANIM_STATUS(10, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 284 },
    { anm_play_once,    ANIM_STATUS(10, 1), 0, ANIM_STATUS(10, 1),
      ANM_Q12(10.0f),  284,          353 },
    { anm_blend_linear, ANIM_STATUS(11, 0), 0, ANIM_STATUS(11, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 354 },
    { anm_play_once,    ANIM_STATUS(11, 1), 0, ANIM_STATUS(11, 1),
      ANM_Q12(3.5f),   354,          403 },
    { anm_blend_linear, ANIM_STATUS(12, 0), 0, ANIM_STATUS(12, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 404 },
    { anm_play_once,    ANIM_STATUS(12, 1), 0, ANIM_STATUS(12, 1),
      ANM_Q12(8.0f),   404,          415 },
    { anm_blend_linear, ANIM_STATUS(13, 0), 0, ANIM_STATUS(13, 1),
      ANM_Q12(8.0f),   ANM_NO_VALUE, 416 },
    { anm_play_once,    ANIM_STATUS(13, 1), 0, ANIM_STATUS(13, 1),
      ANM_Q12(7.5f),   416,          436 },
    { anm_blend_linear, ANIM_STATUS(14, 0), 0, ANIM_STATUS(14, 1),
      ANM_Q12(8.0f),   ANM_NO_VALUE, 437 },
    { anm_play_once,    ANIM_STATUS(14, 1), 0, ANIM_STATUS(14, 1),
      ANM_Q12(10.0f),  437,          547 },
    { anm_blend_linear, ANIM_STATUS(15, 0), 0, ANIM_STATUS(15, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 548 },
    { anm_play_once,    ANIM_STATUS(15, 1), 0, ANIM_STATUS(15, 1),
      ANM_Q12(10.0f),  548,          572 },
    { anm_blend_linear, ANIM_STATUS(16, 0), 0, ANIM_STATUS(16, 1),
      ANM_Q12(10.0f),  ANM_NO_VALUE, 573 },
    { anm_play_once,    ANIM_STATUS(16, 1), 0, ANIM_STATUS(16, 1),
      ANM_Q12(10.0f),  573,          602 },
    { anm_blend_linear, ANIM_STATUS(17, 0), 0, ANIM_STATUS(17, 1),
      ANM_Q12(2.0f),   ANM_NO_VALUE, 603 },
    { anm_play_loop,    ANIM_STATUS(17, 1), 0, ANM_NO_VALUE,
      ANM_Q12(5.0f),   603,          618 },
};
/* W124-A5/F1: the registry — EVERY staged cutscene chara's own anim-info
 * table (the generated sh1_anm_npc_infos.h: the same chara_anim_infos.json
 * rows the ripper consumes; the A5 audit's finding — the old 2-entry
 * registry left every other staged NPC on the synthetic PlayLoop default
 * = the owner's "the models play their default animations in sequence"
 * symptom).  BloodyLisa/Lisa keep the W119 hand tables (W185: Lisa's
 * row-0 linkStatus restored to the decomp/ROM self-link 0); Kaufmann/
 * Cybil/Dahlia/Parasite/GhostChild-
 * Alessa/Incubator/... all register through the generated tables. */
#include "sh1_anm_npc_infos.h"
#define ANM_CHARA_NPC_INFOS ANM_CHARA_NPC_INFOS_ALL

/* W187 (the #896 table's runtime hook): the NPC per-keyframe animation
 * SFX law table — GENERATED (tools/gen_npc_anim_sfx.py; never hand-edit).
 * The twin-law rows ("Dahlia"/"EndingDahlia"...) + the per-overlay
 * volume switch k_npcSfxVol; consumed by anm_npc_sfx_gate below. */
#include "sh1_npc_anim_sfx.h"
#include "sh1_npc_footstep.h"   /* W197: the footstep law table (GENERATED) */
#include "sh1_incubus_anim_sfx.h" /* W206: the Incubus anim-SFX tables (GENERATED) */

/* W197 (the player-half twin): the PLAYER per-keyframe animation SFX law
 * table — GENERATED (tools/gen_player_anim_sfx.py; never hand-edit).
 * func_80071620's own volume arms + the CUTSCENE-half site rows (the
 * frozen player's func_B8, sharedFunc_800CDAA8_0_s02's per-state SFX
 * switch); consumed by anm_player_sfx_gate below. */
#include "sh1_player_anim_sfx.h"

/* the chara's own NPC table (NULL = the synthetic PlayLoop class) */
static const AnmInfo *sh1_anm_npc_table(const char *charaName, int *countOut) {
    if (countOut) *countOut = 0;
    if (!charaName || !charaName[0]) return NULL;
    for (int i = 0; ANM_CHARA_NPC_INFOS[i].chara; i++)
        if (!strcmp(ANM_CHARA_NPC_INFOS[i].chara, charaName)) {
            if (countOut) *countOut = ANM_CHARA_NPC_INFOS[i].count;
            return ANM_CHARA_NPC_INFOS[i].infos;
        }
    return NULL;
}

/* the s_AnimInfo.playbackFunc call (anim.c:210, Anim_CharaUpdate) */
static void anm_playback_exec(AnmModel *model, const Sh1Anm *anmHdr,
                              AnmBoneCoord *boneCoords, const AnmInfo *info,
                              int32_t dtQ12) {
    /* W113: the terminator-row guard — the engine's own tables end at a
     * playbackFunc==NULL row its drivers never reach; the PoC's
     * reconstructed drivers may ask a status past the armed table (the
     * pre-W113 CAFE SIGSEGV class). Loud skip, never a NULL deref. */
    if (!info || !info->playbackFunc) {
        LOG_WARN("[anm] status %d: no anim-info row (past the armed "
                        "map table) — skipped\n", model->anim.status);
        return;
    }
    info->playbackFunc(model, anmHdr, boneCoords, info, dtQ12);
}
/* ==================================================================== */
/* the player's two-pass upper/lower update (player_control.c:1248-1262, */
/* VERBATIM — the !g_Player_IsInWalkToRunTransition path): pass 1 plays   */
/* the lower-body (player) status with the UPPER bones disabled, pass 2  */
/* the upper-body (extra) status with the LOWER bones disabled. The      */
/* walk-to-run transition branch (:1264-1281 — the forced-Still special */
/* case) is not reachable here: the PoC exposes the two statuses          */
/* directly (--anm-status / --anm-status-upper).                          */
/* ==================================================================== */
/* W97: the chara tick counter (the vert/bone dumps' tick column;
 * declared early for the two-pass trace below) */
static int          g_anmTick = 0;

static void anm_player_two_pass(const Sh1Anm *a, AnmBoneCoord *bc,
                                AnmModel *lower, AnmModel *upper,
                                int32_t dtQ12) {
    /* W97 trace: the live two-pass state (env-guarded, no contract change) */
    if (getenv("FOGPOC_ANM_TRACE")) {
        const AnmInfo *li = anm_info_get(lower, HARRY_BASE_ANIM_INFOS);
        const AnmInfo *ui = anm_info_get(upper, HARRY_BASE_ANIM_INFOS);
        fprintf(stderr, "[anm-trace] t%03d low st=%3d time=%7.3f kf=%4d "
                "a=%4d row[%3d] %s kf %5d..%5d | up st=%3d time=%7.3f kf=%4d "
                "a=%4d row[%3d] %s kf %5d..%5d\n",
                g_anmTick,
                lower->anim.status, lower->anim.time / 4096.0,
                lower->anim.keyframeIdx, lower->anim.alpha,
                lower->anim.status, li->playbackFunc == anm_play_once ? "ONCE" :
                li->playbackFunc == anm_play_loop ? "LOOP" : "BLEND",
                li->startKeyframeIdx, li->endKeyframeIdx,
                upper->anim.status, upper->anim.time / 4096.0,
                upper->anim.keyframeIdx, upper->anim.alpha,
                upper->anim.status, ui->playbackFunc == anm_play_once ? "ONCE" :
                ui->playbackFunc == anm_play_loop ? "LOOP" : "BLEND",
                ui->startKeyframeIdx, ui->endKeyframeIdx);
    }
    /* :1250-1254 — PLAYER_EXTRA().disabledAnimBoneFlags =
     * HARRY_UPPER_BODY_BONE_MASK, then the player model's playbackFunc */
    lower->disabledMask = ANM_HARRY_UPPER_MASK;
    anm_playback_exec(lower, a, bc, anm_info_get(lower, HARRY_BASE_ANIM_INFOS),
                      dtQ12);
    /* :1256-1260 — disabledAnimBoneFlags = HARRY_LOWER_BODY_BONE_MASK,
     * then the extra model's playbackFunc */
    upper->disabledMask = ANM_HARRY_LOWER_MASK;
    anm_playback_exec(upper, a, bc, anm_info_get(upper, HARRY_BASE_ANIM_INFOS),
                      dtQ12);
}

/* ==================================================================== */
/* W134-A3 — THE ALIAS ANM SETS + ROWS (RC-1/RC-2)                        */
/*                                                                        */
/* THE ENGINE LAW (PoC/docs/cutscene_map/A3_anm_chara.md, sections 2/6/7):*/
/* EndingCybil/EndingDahlia/EndingKaufmann/Incubator are their OWN         */
/* e_CharaId rows in CHARA_FILE_INFOS with their OWN animFileIdx           */
/* (FILE_ANIM_SBL2/DA2/KAU2_ANM — chara_file_infos.c:35/:39/:47; and     */
/* Incubator's animFileIdx IS the primary's MAR.ANM, :44 — the           */
/* anmIn=="anm" sharer class) while sharing the host's modelFileIdx        */
/* (SIBYL.ILM :34/:35, DARIA.ILM :38/:39, KAU.ILM :46/:47, MAR.ILM        */
/* :31/:44). The fold emits exactly that as ONE <ILM-stem>.glb whose       */
/* extras.chara.charaIds.rows[] carry the rows and whose                  */
/* extras.chara.aliasAnms[] carry the rows' OWN ANM bytes (the anmRaw of    */
/* SBL2/DA2/KAU2 — and the factory's four *_LAST runtimeOverride files     */
/* land there too; treated uniformly here as alias sets).                 */
/*                                                                        */
/* THE MODEL (Q-1's contract, A3 §8.1: "stage the alias rows as their own    */
/* AnmChara (anmRaw from aliasAnms) + apply the finale swap at the         */
/* driver's Chara_Load step"):                                            */
/*  - an ALIAS SET = one aliasAnms entry: its chara name + its file + its   */
/*    OWN Sh1Anm parse (the SAME parse the primary's anmRaw takes — the    */
/*    RC-2 decode law). A set carries NO anim-info table of its own:      */
/*    A3's Q-2 — "the LAST files bind the same CYBIL/KAUFMANN tables ...  */
/*    an implementation only needs the raw ANM swap, not new tables".     */
/*  - an ALIAS ROW = one identity (a non-primary charaIds row): the name,   */
/*    the STATIC set (the row's own animFileIdx — the SBL2 set for          */
/*    EndingCybil; the primary parse for the anmIn=="anm" sharers like     */
/*    Incubator) + the anim-info table by the NAME-KEYED lookup into       */
/*    ANM_CHARA_NPC_INFOS (EndingCybil 64 / EndingDahlia 52 /              */
/*    EndingKaufmann 46 rows — already registered in                        */
/*    src/sh1_anm_npc_infos.h).                                            */
/*  - the CURRENT SET pointer: per-instance anmSet — the engine reads      */
/*    CHARA_FILE_INFOS[charaId].animFileIdx through every load            */
/*    (fs_queue.c:102-112 -> Fs_CharaAnimDataAlloc, chara_anim.c:164);     */
/*    the runtime rewrite (func_800E94C0, map7_s03_3.c:8106-8117) swaps    */
/*    the resolved file to the *_LAST set and func_800E94F4 (:8122-8140)    */
/*    restores the static rows.                                            */
/* ==================================================================== */
#define ANM_MAX_ALIAS_SETS 8
typedef struct {
    char     chara[32];        /* the entry's own charaId-row name */
    int      charaId;
    char     file[24];          /* "SBL2.ANM" / "SBL_LAST.ANM" ... */
    Sh1Anm   anm;               /* its OWN parse (RC-2's decode law) */
    int      runtimeOverride;  /* the factory's *_LAST landing marker */
} AnmAliasSet;
typedef struct {
    char     name[32];          /* the charaId row's name ("EndingCybil") */
    int      charaId;
    char     animFile[24];      /* the row's STATIC animFileIdx file */
    int      defSet;           /* the row's static set: -1 = the host
                                * primary parse (the anmIn=="anm"
                                * class); k = aliasSets[k] */
    int      curSet;           /* the CURRENTLY resolved set (the
                                * CHARA_FILE_INFOS[.animFileIdx] cell —
                                * swap rewrites it, restore resets) */
    int      noAnm;            /* anmMissing: the row's own ANIM file is
                                * not staged under the rip (the loud skip) */
    const AnmInfo *infos;      /* the name-keyed anim-info table */
    int      infoCount;
} AnmAliasRow;

/* ==================================================================== */
/* the chara: the GLB skin binding + the per-instance ANM state           */
/* ==================================================================== */
typedef struct {
    int      loaded;
    char     name[32];           /* scene extras.chara.name ("Harry"...) */
    int      charaId;            /* e_CharaId (chara.h:73-121) */
    Sh1Anm   anm;
    int      hasAnm;
    int      isPlayer;           /* the Harry skeleton + the player table */
    /* the skin binding (F1b's contract) */
    int      boneCount;
    float   *ibm;               /* boneCount * 16, GLB frame */
    int      vertCount;
    float   *bindPos;           /* vertCount * 3, GLB frame */
    float   *bindNrm;           /* vertCount * 3, GLB frame */
    uint8_t *joint;             /* vertCount — the bone idx per vertex */
    /* the no-ANM bind fallback (the GLB's own skeleton, engine frame) */
    int8_t   glbParent[ANM_MAX_BONES];     /* parent bone (-1 = none) */
    int32_t  glbBindT[ANM_MAX_BONES][3];   /* node translation, Q8 y-down */
    /* the anim drive */
    int      lowerStatus, upperStatus;   /* packed (HARRY table) or -1 */
    int      kfStart, kfEnd, kfRate;     /* the synthetic NPC range */
    AnmInfo  kfInfo;            /* the synthetic NPC entry */
    char     anmFile[64];       /* the GLB's own CHARA_FILE_INFOS animFile */
    /* W110: the GLB's OWN embedded ANM bytes (extras.chara.anm.anmRaw,
     * base64-decoded at the skin parse — a player needs ONLY the GLB) */
    uint8_t *anmRaw;
    size_t   anmRawSize;
    /* W113: the GLB's OWN embedded MAP ANMs (extras.chara.mapAnims[] —
     * the Harry GLB carries every HB_M-slash-HBM file's bytes; the owner's
     * GLB-only law: "the room GLBs and the character GLBs the only file
     * that needs to be produced"). Decoded once at the skin parse. */
    char     mapFiles[64][24];
    uint8_t *mapBytes[64];
    size_t   mapSizes[64];
    int      mapCount;
    /* W127: the GLB's OWN map-ANM clips in the DEDICATED animations[]
     * field (the owner's #1 law: ALL animations in the glTF animations[]
     * field — the W124 A5-F2 gap closed; tools/ilm2gltf.py's
     * _emit_map_anm_animations). Parsed once at the skin parse: the
     * "<STEM>_st<animIdx>_<playback>" clip roster (the W118 <ANM-STEM>_
     * namespace + the W114-R3 rowname idiom). mapClipPB[s][idx] = the
     * playback enum of anim idx's clip (0 = no clip); mapClipCount[s] =
     * the stem's clip total. The runtime's GLB-first resolution reads
     * THESE before the extras payload (the W114-R2 law's map twin);
     * the verbatim int8 decode itself rides the raw payload above (the
     * W110-C dual raw+parsed law — the base ANMs' anmRaw precedent:
     * a float32 quaternion round-trip can NOT re-quantize the int8
     * blocks bit-exactly, the raw block is the decode law). */
    char     mapClipStem[72][24];
    uint8_t  mapClipPB[72][78];
    int      mapClipCount[72];
    int      mapClipN;   /* W135-A3: 46 map/registry stems + the 10 HB_WEP
                           * weapon stems (Hammer+SteelPipe share HB_WEP2's
                           * roster row) — the cap 56 -> 72 */
    /* W118-P1a: the chara's OWN s_AnimInfo table (the NPC twin of the
     * player's HARRY_BASE_ANIM_INFOS) — the driver's NPC SetState rows
     * (sh1_dms.c's k_dmsNpcSetStateFiles) write the instance's
     * anim.status and THIS table resolves it (Anim_InfoGet, anim.c:181-
     * 203 — the status indexes the table). NULL = the synthetic
     * PlayLoop range stands (the table-less NPC class). */
    const AnmInfo *npcAnimInfos;
    int            npcAnimCount;
    /* W134-A3 (RC-1/RC-2): the GLB's OWN folded alias rows + sets — the
     * AnmAliasSet/AnmAliasRow block comment above (the staging happens
     * at the skin parse: every extras.chara.aliasAnms entry decodes into
     * its own Sh1Anm, the charaIds rows stage as their own identities). */
    AnmAliasSet aliasSets[ANM_MAX_ALIAS_SETS];
    int         aliasSetCount;
    AnmAliasRow aliasRows[ANM_MAX_ALIAS_SETS];
    int         aliasRowCount;
    int         curSet;         /* the PRIMARY row's current set (-1 = its
                                * own parse) — the same animFileIdx cell
                                * the alias rows carry */
    /* the dump row name */
    char     dumpName[32];
    /* W130: the STAGED GLB path this registry entry was loaded from —
     * sh1_anm_npc_rebind's slice-load source (the re-bind merges the TO
     * chara's own staged GLB; the pre-W130 form probed the chara NAME as
     * a path, which is no file — the re-bind could never fire). */
    char     glbPath[512];
    /* W179: THE REGISTERED-MODEL TRANSPARENCY — the port twin of the
     * engine's registeredCharaModels[charaId] state written by
     * WorldGfx_CharaModelTransparentSet (draw.c:1034-1070: EVERY prim's
     * isTransparent bit, materials.c:18-37, + the all-256-entry CLUT
     * STP rewrite). transpState: -1 = never touched (the file-shipped
     * material class stands — the ILM's own baked STP prims), 0 =
     * TransparentSet(false) (the AB bit AND the CLUT STP bits cleared:
     * fully opaque, even the STP-baked ghosts), 1 = TransparentSet(true)
     * (the whole model blends). abrOverride: the MaterialSet write's
     * tpage ABR bits (draw.c:1072-1079; -1 = none — the CHARA_FILE_INFOS
     * materialBlendMode % 4 of the load, draw.c:1238, carried by the
     * GLB's sh1xBlendMode material extra). EVERY instance of the entry
     * renders through it (the engine keys the REGISTERED MODEL, not the
     * SubCharacter — draw.c:1043). */
    int      transpState;
    int      abrOverride;
} AnmChara;

typedef struct {
    AnmChara *c;
    AnmModel  lower, upper;
    AnmBoneCoord bones[ANM_MAX_BONES];
    int32_t   posQ12[3];        /* engine frame, Q19.12 m (y-down) */
    int32_t   rotQ312[3];       /* engine frame, Q3.12 */
    int       dmsIdx;           /* >= 0: driven by the DMS entry */
    float     spawnX, spawnZ, spawnRotDeg;  /* the charaSpawn fallback */
    float     spawnFloorY;      /* the walkable-floor Y (npc_main.c:149-150) */
    int       hasSpawn;
    /* W103-B: the last skin write's composed bone WORLDS — the engine's
     * Vw_CoordHierarchyMatrixCompute product (GsGetLws: world R Q12 + t Q8,
     * engine frame). Persisted for the PLAYER insts (isPlayer) only — the
     * camera runtime's head law (vcMakeHeroHeadPos,
     * sh1_vcam.c) reads bone 2 = HarryBone_Head exactly like the engine
     * reads g_SysWork.playerBoneCoords[HarryBone_Head].workm; the non-player
     * charas' worlds stay in the skin-write locals (nothing consumes them).
     * worldCount = the bones composed by the LAST write (0 before the first). */
    int32_t   worldT[ANM_MAX_BONES][3];   /* Q8 meters, engine frame */
    int32_t   worldR[ANM_MAX_BONES][9];   /* Q12, engine frame */
    int       worldCount;
    /* W134-A3: the instance's identity row + its CURRENT ANM set.
     * idRow: -1 = the host's primary row (the GLB's own extras.chara
     * name); k = c->aliasRows[k] (an Ending-asterisk/Incubator identity).
     * anmSet: the instance's "current ANM set" — the CHARA_FILE_INFOS
     * [charaId].animFileIdx indirection the engine's load chain bakes
     * into the anim-data slot (Fs_CharaAnimDataAlloc ->
     * Fs_CharaAnimDataUpdate, chara_anim.c:190-229): -1 = the host's
     * primary parse, k = c->aliasSets[k]. The finale's runtime swap
     * (func_800E94C0) re-points it; restore (func_800E94F4) returns it
     * to the row's static set. */
    int       idRow;
    int       anmSet;
    /* the render target: this instance's merged vertex slice (the last
     * scene_merge realloc rule: recorded AFTER the final merge) */
    float   *sceneVerts;        /* the Scene.verts pointer (8 floats/v) */
    int      sceneVertBase;     /* this instance's first vertex index */
    /* W148: the SubCharacter's OWN timer_C6 fade factor (chara.h:160 —
     * the ending drivers' per-tick ramp; npc_main.c:364 passes the
     * slot's own value at EVERY WorldGfx_CharaDraw). The renderer's
     * vcol dim consumes it (draw.c:1250-1292: the chara dims to
     * (1 - timer) * the tint while timer != 0). */
    int32_t  timerC6;
    /* W159: THE DESPAWN — chara->model.charaId == Chara_None. The engine's
     * Game_NpcUpdate skips such a slot ENTIRELY (`if (curNpc->model.
     * charaId == Chara_None || curNpc->model.charaId == Chara_Padlock)
     * continue;`, npc_main.c:256-260) — no charaUpdateFunc (no animation
     * advance) and no WorldGfx_CharaDraw (npc_main.c:362-364). Set by
     * Chara_ModelCharaIdClear (spawn.c:139) and func_800E9490
     * (map7_s03_3.c:8089); cleared again by Chara_Spawn's own
     * `model.charaId = charaId` + `anim.flags |= AnimFlag_Visible`
     * (spawn.c:117-121) / func_800E9444 (map7_s03_3.c:8078-8085). */
    int      despawned;
    /* W187 (the Npc_SfxPlay runtime hook): the SubCharacter's OWN NPC
     * control/flags words — the engine's properties.npc.controlState
     * (written by Chara_AnimStateSet, chara_util.c:58-66 — the driver's
     * SetState row; zeroed by the spawn bzero, func_800E9444) and
     * properties.npc.flags (the PlayerFlag_SfxActive 1<<13 latch the
     * per-keyframe SFX gate rides, player.h:47; zeroed by the same
     * bzero). The port never modelled either word before: the SetState
     * rows resolved straight to the anim status through k_npcStateMap,
     * so the controllers' per-frame SFX switches had no state to gate
     * on (the #802/#896 law's missing runtime half). */
    int      npcControlState;
    uint32_t npcFlags;
    /* W197 (the player-half anim SFX): the SubCharacter's PLAYER props
     * flags word — the engine's PLAYER_PROPS().flags (properties.player
     * .flags), of which the runtime models the ONE bit func_80071620
     * rides: PlayerFlag_SfxActive = 1 << 13 (player.h:47), the shared
     * once-per-pass latch (set on fire, player_control.c:867; cleared
     * only by a below-the-mark tick of the SELECTED arm's own mark,
     * :872).  PLAYER-only (the NPC twin is npcFlags above). */
    uint32_t plFlags;
} AnmCharaInst;

static AnmChara     g_anmCharas[ANM_MAX_CHARAS];
static Scene        *g_anmHostScene;   /* W127/F10: the host scene sh1_chara_add merges into (the rebind target) */
static int          g_anmCharaCount = 0;
static AnmCharaInst g_anmInsts[ANM_MAX_INSTANCES];
static int          g_anmInstCount = 0;
static FILE        *g_anmDump = NULL;

/* ==================================================================== */
/* W134-A3 (RC-2): THE ALIAS STAGING + THE NAME-KEYED RESOLUTION           */
/* ==================================================================== */

/* the alias staging — the skin parse's tail (every extras.chara.aliasAnms
 * entry decodes into its own Sh1Anm — the SAME parse the primary's
 * anmRaw takes — and the charaIds rows stage as their own identities).
 * THE GLB-FIRST LAW: only the GLB's OWN payloads are read here (no disk
 * reads anywhere on this path); a missing/malformed entry is the loud
 * skip, never a crash (the reject-not-crash law). */
static void sh1_anm_alias_stage(AnmChara *c, const JValue *chInfo,
                                const char *path) {
    /* (1) THE SETS: one per aliasAnms entry — SBL2/DA2/KAU2 today, the
     * factory's four *_LAST runtimeOverride landings when they arrive
     * (treated uniformly: a set is a set). A set carries its OWN parse
     * and NO anim-info table (A3 Q-2: "an implementation only needs the
     * raw ANM swap, not new tables"). */
    const JValue *sets = jarr(chInfo, "aliasAnms");
    int nSets = jcount(sets);
    for (int si = 0; si < nSets; si++) {
        const JValue *ent = jat(sets, si);
        const char *chara = jstr(ent, "chara", "");
        const char *file  = jstr(ent, "file", "");
        const char *b64   = jstr(ent, "anmRaw", NULL);
        if (!b64 || !b64[0])
            b64 = jstr(ent, "bytes", NULL);   /* the mapAnims key idiom */
        if (!chara[0] || !file[0] || !b64 || !b64[0]) {
            LOG_WARN("[anm-chara] %s: aliasAnms entry %d carries no "
                    "chara/file/anmRaw payload — skipped\n", path, si);
            continue;
        }
        if (c->aliasSetCount >= ANM_MAX_ALIAS_SETS) {
            LOG_WARN("[anm-chara] %s: the alias-set roster is full "
                    "(%d) — '%s' (%s) dropped\n", path, ANM_MAX_ALIAS_SETS,
                    chara, file);
            continue;
        }
        int need = (int)(strlen(b64) * 3 / 4) + 4;
        uint8_t *raw = (uint8_t *)malloc((size_t)need);
        if (!raw) continue;
        int nb = sh_b64_decode(b64, raw, need);
        if (nb <= 0) { free(raw); continue; }
        AnmAliasSet *set = &c->aliasSets[c->aliasSetCount];
        memset(set, 0, sizeof(*set));
        char label[300];
        snprintf(label, sizeof(label), "%s (extras.chara.aliasAnms[%s])",
                 path, file);
        if (!sh1_anm_load_buf(&set->anm, raw, (size_t)nb, label)) {
            /* the parse's own loud reject freed the buffer — the entry
             * is skipped, the chara's primary parse stands */
            continue;
        }
        /* the skin-compat gate: the ANM's own boneCount drives the
         * engine's bone loop (anim.c:85) against the SAME boneCoords
         * array the host's skin binds — a mismatched skeleton is refused
         * (reject-not-crash), not played */
        if (set->anm.boneCount != c->boneCount) {
            LOG_WARN("[anm-chara] %s: alias set '%s' (%s) boneCount "
                    "%d != the skin's %d joints — the set is refused "
                    "(reject-not-crash)\n", path, chara, file,
                    set->anm.boneCount, c->boneCount);
            sh1_anm_free(&set->anm);
            continue;
        }
        snprintf(set->chara, sizeof(set->chara), "%s", chara);
        set->charaId = jint(ent, "charaId", 0);
        snprintf(set->file, sizeof(set->file), "%s", file);
        set->runtimeOverride = jintb(ent, "runtimeOverride", 0) ||
                               jintb(ent, "override", 0);
        c->aliasSetCount++;
        if (sh1_log_verbose())
        LOG_DBG("[anm-chara] %s: alias set '%s' (%s) decoded — its own "
               "parse (%d kf, %d bones)%s\n", path, chara, file,
               set->anm.keyframeCount, set->anm.boneCount,
               set->runtimeOverride ? " [runtimeOverride]" : "");
    }

    /* (2) THE ROWS: the charaIds metadata's non-primary rows (the
     * Ending-name/Incubator identities), each with its STATIC set (its own
     * animFileIdx — the SBL2 set for EndingCybil; the primary's own
     * parse for the anmIn=="anm" sharers, the MAR.ANM class) + its
     * anim-info table by the NAME-KEYED lookup (EndingCybil's own 64
     * rows / EndingDahlia 52 / EndingKaufmann 46 — the generated
     * src/sh1_anm_npc_infos.h registry). */
    const JValue *rows = jarr(jget(chInfo, "charaIds"), "rows");
    int nRows = jcount(rows);
    for (int ri = 0; ri < nRows; ri++) {
        const JValue *r = jat(rows, ri);
        if (jintb(r, "primary", 0)) continue;   /* the host's own row */
        if (jintb(r, "runtimeOverride", 0) || jintb(r, "override", 0)) {
            /* the factory's override LANDING descriptor: the static row
             * for the name is another row here (or already staged); the
             * BYTES ride aliasAnms (the set above) — never a second row */
            continue;
        }
        const char *name = jstr(r, "name", "");
        if (!name[0]) continue;
        int dup = 0;
        for (int k = 0; k < c->aliasRowCount && !dup; k++)
            if (!strcmp(c->aliasRows[k].name, name)) dup = 1;
        if (dup) continue;
        if (c->aliasRowCount >= ANM_MAX_ALIAS_SETS) {
            LOG_WARN("[anm-chara] %s: the alias-row registry is full "
                    "(%d) — '%s' dropped\n", path, ANM_MAX_ALIAS_SETS, name);
            continue;
        }
        const char *animFile = jstr(r, "animFile", "");
        const char *anmIn    = jstr(r, "anmIn", "");
        int anmMissing       = jintb(r, "anmMissing", 0);
        /* the row's STATIC set: the aliasAnms set with (chara == name &&
         * file == animFile) — a non-override set first (an override set
         * never becomes a row's static default) */
        int def = -1;
        for (int k = 0; k < c->aliasSetCount && def < 0; k++)
            if (!strcmp(c->aliasSets[k].chara, name) &&
                !strcmp(c->aliasSets[k].file, animFile) &&
                !c->aliasSets[k].runtimeOverride)
                def = k;
        if (def < 0)
            for (int k = 0; k < c->aliasSetCount && def < 0; k++)
                if (!strcmp(c->aliasSets[k].chara, name) &&
                    !strcmp(c->aliasSets[k].file, animFile))
                    def = k;
        /* the row's own-parse note (the anmIn=="anm" sharer class: the
         * row's animFileIdx IS the primary's own ANM file — DUMMY.ANM
         * for DummyDoctor, chara_file_infos.c:27; MAR.ANM for
         * Incubator, :44 — the primary parse serves, def stays -1) */
        const char *note;
        if (def >= 0)
            note = "its own alias parse";
        else if (anmMissing)
            note = "NO own ANM staged (the loud skip)";
        else if (anmIn[0] && strcmp(anmIn, "anm") == 0)
            note = "the primary's own parse (the anmIn==\"anm\" sharer)";
        else
            note = "no own alias set decoded — the primary's parse serves";
        AnmAliasRow *row = &c->aliasRows[c->aliasRowCount];
        memset(row, 0, sizeof(*row));
        snprintf(row->name, sizeof(row->name), "%s", name);
        row->charaId = jint(r, "charaId", 0);
        snprintf(row->animFile, sizeof(row->animFile), "%s", animFile);
        row->defSet = def;
        row->curSet = def;
        row->noAnm  = anmMissing;
        int cnt = 0;
        row->infos = sh1_anm_npc_table(name, &cnt);
        row->infoCount = cnt;
        c->aliasRowCount++;
        if (sh1_log_verbose())
        printf("[anm-chara] %s: alias row '%s' (charaId %d) staged — "
               "anmFile %s, %s (%d statuses)%s\n", path, name,
               row->charaId, animFile, note, row->infoCount,
               row->noAnm ? " — the row cannot animate" : "");
    }

    /* (3) the defensive synthesis: an aliasAnms entry whose chara name
     * has NO row and is NOT the host's own primary name stages a row of
     * its own (a GLB carrying aliasAnms without the charaIds metadata).
     * An override-marked set never synthesizes a row (its static row is
     * another row's business — the factory's landing contract). */
    for (int k = 0; k < c->aliasSetCount; k++) {
        const char *nm = c->aliasSets[k].chara;
        if (!nm[0] || !strcmp(nm, c->name)) continue;
        if (c->aliasSets[k].runtimeOverride) continue;
        int have = 0;
        for (int rr = 0; rr < c->aliasRowCount && !have; rr++)
            if (!strcmp(c->aliasRows[rr].name, nm)) have = 1;
        if (have) continue;
        if (c->aliasRowCount >= ANM_MAX_ALIAS_SETS) {
            LOG_WARN("[anm-chara] %s: the alias-row registry is full "
                    "(%d) — '%s' dropped\n", path, ANM_MAX_ALIAS_SETS, nm);
            continue;
        }
        AnmAliasRow *row = &c->aliasRows[c->aliasRowCount];
        memset(row, 0, sizeof(*row));
        snprintf(row->name, sizeof(row->name), "%s", nm);
        row->charaId = c->aliasSets[k].charaId;
        snprintf(row->animFile, sizeof(row->animFile), "%s",
                 c->aliasSets[k].file);
        row->defSet = k;
        row->curSet = k;
        int cnt = 0;
        row->infos = sh1_anm_npc_table(nm, &cnt);
        row->infoCount = cnt;
        c->aliasRowCount++;
        if (sh1_log_verbose())
        printf("[anm-chara] %s: alias row '%s' (charaId %d) staged from the "
               "aliasAnms payload alone — anmFile %s (%d statuses)\n",
               path, nm, row->charaId, row->animFile, row->infoCount);
    }
}

/* the file-stem compare ("SBL_LAST" == "SBL_LAST.ANM", case-insensitive) */
static int anm_file_stem_eq(const char *file, const char *stem) {
    if (!file || !stem) return 0;
    size_t L = strlen(file);
    if (L >= 4 && strcasecmp(file + L - 4, ".ANM") == 0) L -= 4;
    return strlen(stem) == L && strncasecmp(file, stem, L) == 0;
}

/* the row helpers — row -1 is the host's PRIMARY row (the GLB's own
 * extras.chara name); k >= 0 is c->aliasRows[k] */
static const Sh1Anm *sh1_anm_set_anm(const AnmChara *c, int set) {
    if (set >= 0 && set < c->aliasSetCount) return &c->aliasSets[set].anm;
    return &c->anm;
}
static int sh1_anm_row_cur_set(const AnmChara *c, int row) {
    if (row >= 0 && row < c->aliasRowCount) return c->aliasRows[row].curSet;
    return c->curSet;
}
static const char *sh1_anm_row_static_file(const AnmChara *c, int row) {
    if (row >= 0 && row < c->aliasRowCount) return c->aliasRows[row].animFile;
    return c->anmFile;   /* the host's own CHARA_FILE_INFOS animFile */
}
static const char *sh1_anm_row_name(const AnmChara *c, int row) {
    if (row >= 0 && row < c->aliasRowCount) return c->aliasRows[row].name;
    return c->name;
}
static int sh1_anm_row_chara_id(const AnmChara *c, int row) {
    if (row >= 0 && row < c->aliasRowCount) return c->aliasRows[row].charaId;
    return c->charaId;
}
/* the row's CURRENTLY-resolved ANM file — the CHARA_FILE_INFOS[charaId]
 * .animFileIdx read (fs_queue.c:102-112) the engine's load chain walks */
static const char *sh1_anm_row_cur_file(const AnmChara *c, int row) {
    int cs = sh1_anm_row_cur_set(c, row);
    if (cs >= 0 && cs < c->aliasSetCount) return c->aliasSets[cs].file;
    return sh1_anm_row_static_file(c, row);
}

/* the name -> (host, row) resolution: the host's primary name, or one of
 * its alias rows' names (EndingCybil/EndingDahlia/EndingKaufmann/
 * Incubator...). rowOut -1 = the primary row. */
static AnmChara *sh1_anm_chara_find(const char *name, int *rowOut) {
    if (rowOut) *rowOut = -1;
    if (!name || !name[0]) return NULL;
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (c->name[0] && strcmp(c->name, name) == 0) return c;
        for (int k = 0; k < c->aliasRowCount; k++)
            if (strcmp(c->aliasRows[k].name, name) == 0) {
                if (rowOut) *rowOut = k;
                return c;
            }
    }
    return NULL;
}

/* the (charaName, anmStem) alias-set resolution — the engine's
 * animFileIdx indirection: the stem names the FILE, the chara the row.
 * The exact pair on the row's own host first, then the stem on the row's
 * host (a runtimeOverride landing may carry the host's own primary name
 * — BAR_LAST on the BAR host), then the exact pair on any host, then
 * the stem on any host. Returns 1 + hostOut/setOut, else 0. */
static int sh1_anm_alias_set_find(const char *charaName, const char *anmStem,
                                  AnmChara *rowHost, AnmChara **hostOut,
                                  int *setOut) {
    if (hostOut) *hostOut = NULL;
    if (setOut) *setOut = -1;
    if (!charaName || !charaName[0] || !anmStem || !anmStem[0]) return 0;
    char stem[32];
    snprintf(stem, sizeof(stem), "%s", anmStem);
    size_t L = strlen(stem);
    if (L >= 4 && strcasecmp(stem + L - 4, ".ANM") == 0) stem[L - 4] = 0;
    if (!stem[0]) return 0;
    if (rowHost) {
        for (int k = 0; k < rowHost->aliasSetCount; k++)
            if (anm_file_stem_eq(rowHost->aliasSets[k].file, stem) &&
                strcmp(rowHost->aliasSets[k].chara, charaName) == 0) {
                *hostOut = rowHost; *setOut = k; return 1;
            }
        for (int k = 0; k < rowHost->aliasSetCount; k++)
            if (anm_file_stem_eq(rowHost->aliasSets[k].file, stem)) {
                *hostOut = rowHost; *setOut = k; return 1;
            }
    }
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        for (int k = 0; k < c->aliasSetCount; k++)
            if (anm_file_stem_eq(c->aliasSets[k].file, stem) &&
                strcmp(c->aliasSets[k].chara, charaName) == 0) {
                *hostOut = c; *setOut = k; return 1;
            }
    }
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        for (int k = 0; k < c->aliasSetCount; k++)
            if (anm_file_stem_eq(c->aliasSets[k].file, stem)) {
                *hostOut = c; *setOut = k; return 1;
            }
    }
    return 0;
}

/* W134-A3 RC-2: the alias-staging query — 1 when the (charaName, anmStem)
 * alias set is staged (its own parse decoded at the skin parse). */
int sh1_anm_chara_alias_staged(const char *charaName, const char *anmStem) {
    AnmChara *host = NULL; int setIdx = -1;
    return sh1_anm_alias_set_find(charaName, anmStem, NULL, &host, &setIdx);
}

/* W134-A3 RC-1: the row's CURRENTLY-resolved ANM file (the animFileIdx
 * read) — NULL when no staged chara/row carries that name. */
const char *sh1_anm_chara_anim_file_current(const char *charaName) {
    int row = -1;
    AnmChara *host = sh1_anm_chara_find(charaName, &row);
    if (!host) return NULL;
    return sh1_anm_row_cur_file(host, row);
}

/* W134-A3 RC-1 — THE FINALE'S RUNTIME animFileIdx SWAP (func_800E94C0,
 * map7_s03_3.c:8106-8117: CHARA_FILE_INFOS[Chara_EndingCybil] =
 * FILE_ANIM_SBL_LAST_ANM, [Chara_BloodyIncubator] = BAR_LAST,
 * [Chara_EndingKaufmann] = KAU_LAST, [Chara_Incubator] = MAR_LAST —
 * the four-row rewrite the Fs_CharaAnimDataAlloc chain then reads). The
 * row's cell is rewritten AND every live instance of that row is
 * re-pointed (its "current ANM set" — the mission's per-instance
 * indirection: the SUBSEQUENT SetState decodes from the named file's
 * keyframes), each re-taking the new file's bind pose (Anim_BonesInit at
 * the load, chara_anim.c:226). */
int sh1_anm_chara_anim_file_swap(const char *charaName, const char *anmStem) {
    if (!charaName || !charaName[0] || !anmStem || !anmStem[0]) {
        LOG_WARN("[anm-chara] anim file swap: no chara/stem given — "
                "refused\n");
        return 0;
    }
    int row = -1;
    AnmChara *host = sh1_anm_chara_find(charaName, &row);
    if (!host) {
        LOG_WARN("[anm-chara] anim file swap for '%s': no staged "
                "chara row — refused (func_800E94C0's target row is not "
                "staged)\n", charaName);
        return 0;
    }
    AnmChara *setHost = NULL; int setIdx = -1;
    if (!sh1_anm_alias_set_find(charaName, anmStem, host, &setHost, &setIdx)) {
        LOG_WARN("[anm-chara] anim file swap for '%s' -> '%s': no "
                "staged alias set (the aliasAnms payload carries none) — "
                "refused (reject-not-crash)\n", charaName, anmStem);
        return 0;
    }
    char oldFile[64];
    snprintf(oldFile, sizeof(oldFile), "%s", sh1_anm_row_cur_file(host, row));
    /* the cell rewrite (the CHARA_FILE_INFOS[...].animFileIdx law) */
    if (row >= 0) host->aliasRows[row].curSet = setIdx;
    else          host->curSet = setIdx;
    /* the live instances: the "current ANM set" re-point + the new file's
     * own bind pose (Anim_BonesInit rides every Fs_CharaAnimDataUpdate,
     * chara_anim.c:226) */
    int n = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c || inst->c != host || inst->idRow != row) continue;
        inst->anmSet = setIdx;
        anm_bones_init(sh1_anm_set_anm(setHost, setIdx), inst->bones);
        n++;
    }
    LOG_DBG("[anm-chara] %s: animFileIdx %s -> %s (func_800E94C0, "
           "map7_s03_3.c:8106-8117 — the set's own keyframes, %d kf; "
           "%d instance%s re-pointed)%s\n", charaName, oldFile,
           setHost->aliasSets[setIdx].file,
           setHost->aliasSets[setIdx].anm.keyframeCount, n,
           n == 1 ? "" : "s",
           setHost != host ? " [the set rides another host's GLB]" : "");
    return 1;
}

/* W134-A3 RC-1 — THE RESTORE (func_800E94F4, map7_s03_3.c:8122-8140: the
 * four rows return to their static animFileIdx files in one call). The
 * port's synchronous form also re-points the live instances back (the
 * engine's own FS queue loads inside the 94C0..94F4 window and the
 * loaded slot KEEPS the LAST bytes past a restore — a driver wanting
 * that slot persistence wires the swap AFTER its Chara_Load-step rebind
 * instead; documented in src/sh1_anm.h). */
void sh1_anm_chara_anim_file_restore(void) {
    int rowsReturned = 0, instsRepointed = 0;
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (c->curSet != -1) rowsReturned++;
        c->curSet = -1;
        for (int k = 0; k < c->aliasRowCount; k++) {
            if (c->aliasRows[k].curSet != c->aliasRows[k].defSet)
                rowsReturned++;
            c->aliasRows[k].curSet = c->aliasRows[k].defSet;
        }
    }
    if (!rowsReturned) return;   /* nothing was swapped — a silent no-op */
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c) continue;
        int def = sh1_anm_row_cur_set(inst->c, inst->idRow);
        if (inst->anmSet != def) { inst->anmSet = def; instsRepointed++; }
    }
    LOG_DBG("[anm-chara] animFileIdx restored: %d row%s back to their static "
           "files, %d instance%s re-pointed (func_800E94F4, "
           "map7_s03_3.c:8122-8140)\n", rowsReturned,
           rowsReturned == 1 ? "" : "s", instsRepointed,
           instsRepointed == 1 ? "" : "s");
}

/* the drivers' own 4-char DMS names (Dms_CharacterTransformGet callers,
 * map0_s00_2.c:229 "HERO" etc.) -> the CHARA_FILE_INFOS chara names
 * (chara_file_infos.c:9/:19/:34/:36/:42). V46-V: the corpus's own
 * Alessa spellings join the map — the 44 staged rosters name her
 * ARSI (AMUSE2/AMUSE2B/LAST12/LOOKAR), ARIS (DWSTWY) and ALES
 * (HALLWAY) and NEVER use the "AR" ILM stem itself.
 * W189 (the HALLWAY ghost audit): ALES binds the GHOST CHILD, not
 * Alessa — the name's ONLY consumer is HALLWAY's driver func_800DF21C,
 * which loads Chara_GhostChildAlessa (map7_s02_2.c:2124, the TAR.ILM
 * trio, chara_file_infos.c:35) and feeds the ALESSA DMS track to
 * NPC_CHARA(0) (the Dms_CharacterTransformGet "ALESSA" at :2241);
 * "ALES" appears in no other driver's queries or rosters. The old
 * Alessa (AR.glb) row put the OPAQUE Alessa model on the ghost's
 * track while the real ghost (TAR.glb — 467/467 AB-flagged prims,
 * the STP-set CLUT) never bound a track: the wrong actor rendered
 * at the ghost's spot and the ghost contributed 0 pixels. */
static const struct { const char *dms; const char *chara; } ANM_DMS_NAMES[] = {
    { "HERO", "Harry" }, { "CHRY", "Cheryl" }, { "SRL",  "Cheryl" },
    { "CYBL", "Cybil" }, { "ALES", "GhostChildAlessa" }, { "AR",   "Alessa" },
    { "ARSI", "Alessa" }, { "ARIS", "Alessa" },
    /* W187 (HALLWAY): "ALES" is HALLWAY.DMS's OWN roster spelling (the
     * corpus's only one — ARSI spells her in AMUSE2/AMUSE2B/LAST12/
     * LOOKAR, ARIS in DWSTWY), and the ONLY driver call that resolves
     * through it is HALLWAY's pre-switch feed
     * Dms_CharacterTransformGet(&NPC_CHARA(0).position, ..., "ALESSA",
     * ...) (map7_s02_2.c:2241 — strncmp(call, entry, 4), dms.c:79-93).
     * NPC0 is the GhostChildAlessa the driver spawned at case 0
     * (Chara_Spawn(Chara_GhostChildAlessa, 0, Q12(100.0f), Q12(-100.0f),
     * 0, 3), map7_s02_2.c:2128) — the GHOST CHILD rides the ALES track,
     * not the adult Alessa (Chara_Alessa, the AR.ILM model). The old
     * ALES->Alessa row staged AR.glb and paired the ADULT to the track:
     * the cutscene's ghost child rendered as Alessa while the staged TAR
     * (ghost child) instance stood at the origin. GhostChildAlessa's
     * staged stem is TAR (ANM_CHARA_STEMS). */
    { "LISA", "Lisa" },
    { "BLS",  "BloodyLisa" },   /* W110: NURSE2.DMS's own roster name —
                                   * the Lisa DEATH cutscene (map7_s01_2.c:555
                                   * Dms_CharacterTransformGet(..., "BLS",
                                   * ...) — the only cutscene the BLISA
                                   * model is used in) */
    /* W111 (the content punch list's top gap): the six LIVE roster
     * spellings the corpus actually carries but the map never listed —
     * the decomp's own law is strncmp(call, entry, 4) (dms.c:79-93
     * Dms_CharacterGetIdxByName), so a roster entry "SIBY" matches the
     * map calls "SIBYL" (map7_s03_3.c:5197) and vice versa. 20
     * principal instances over 16 cutscenes were binding NOTHING:
     * Cybil invisible in 8, Dahlia in 9, the twin GhostDoctors in the
     * HIDDEN1 finale, the Flauros in AMUSE2. Each row's chara + stem is
     * grounded in CHARA_FILE_INFOS (chara_file_infos.c): Cybil ->
     * SIBYL_ILM :34, Dahlia -> DARIA_ILM :38, GhostDoctor -> DOC_ILM
     * :50, Flauros -> BFLU_ILM :48; the map-side spawn evidence:
     * HIDDEN1 loads Chara_Dahlia + Chara_Kaufmann + 2x Chara_GhostDoctor
     * (map7_s02_2.c:1824-1828, the DOC1/DOC2 DMS names :2071-2072). */
    { "SIBY", "Cybil" },        /* AQRM/AQSH1/CAFE/ENDAA/ENDC/LAST12/SIP/LAST4 */
    { "DARI", "Dahlia" },       /* AMUSE2B/CHRC* et al (map6_s01_2.c:590 "DARIA") */
    { "DAHL", "Dahlia" },       /* the "DAHLIA" calls' first-4 (map7_s02_2.c:2242) */
    { "DOC1", "GhostDoctor" },  /* HIDDEN1 (map7_s02_2.c:2071, Chara_GhostDoctor :1825) */
    { "DOC2", "GhostDoctor" },  /* HIDDEN1 (map7_s02_2.c:2072, Chara_GhostDoctor :1825) */
    { "BFLA", "Flauros" },      /* AMUSE2 (map6_s04_2.c:3244 "BFLAU"'s first-4) */
    /* W112-B (the lighting agent's Cause B — the deterministic
     * black-speck/missing-actor class): eight MORE live roster names
     * the drivers query. An unbound instance keeps its memset-zero
     * posQ12 (the origin, ~100 m off-room) — the actor renders as an
     * invisible black speck (GARAGE1's KAU measured at D=(-26139,
     * -456,4921) Q8 = 102 m from the light, L=0). Every row grounded
     * in its own Dms_CharacterTransformGet call + CHARA_FILE_INFOS:
     * Kaufmann :46, MonsterCybil :32, Parasite :51, AirScreamer :10.
     * ADOOR is deliberately NOT mapped — it drives g_WorldObject_Door
     * (a WorldObject, map7_s01_2.c:559), not a chara model. */
    { "KAU",  "Kaufmann" },    /* GARAGE1/HIDDEN1/LAST3 et al (map5_s02_2.c:835,
                                 * map5_s03_2.c:593, map7_s02_2.c:2070,
                                 * map7_s03_3.c:5209, map3_s00_2.c:458) */
    { "MSB",  "MonsterCybil" },/* AMUSE1 (map6_s04_2.c:2125/:2408/:2703-2704) */
    { "ICU",  "Parasite" },    /* AMUSE1 (map6_s04_2.c:2704) */
    { "ARSIA","Alessa" },      /* AMUSE2 (map6_s04_2.c:3221 "ARSIA") */
    { "SFLAU","Flauros" },     /* AMUSE2 (map6_s04_2.c:3230/:3234, the
                                 * g_WorldObject_SFlauros) */
    { "BIRD", "AirScreamer" }, /* the town flybys (map0_s01_events.c:751) */
    { "CAT",  "Cat" },          /* map1_s01.c:1013 */
    /* W135-A5: THE map7_s03 FINALE'S OWN DMS TRACKS — the LAST* family's
     * rosters (LAST12/LAST3/LAST4/LAST5/ENDA*: SIBYL, DARIA, ARSIA, KAU,
     * MAR, BAR, LITL, BOS — the driver_semantics dmsReads census, every
     * one the shared Map_CutsceneObjectsUpdate tail reads, map7_s03_3.c:
     * 5187-5226).  The four names below had NO row: the MAR track is THE
     * GOD's TRS source (NPC4 — the slot func_800E9444(Chara_Incubator,
     * &NPC_CHARA(4)) seeds at map7_s03_3.c:6007, driven by the "MAR"
     * Dms_CharacterTransformGet at :5213 once g_Cutscene_UpdateMar turns
     * on at case 25, :6057) — without the row the roster's MAR entry
     * bound NOTHING (the actor renders as the memset-zero black speck,
     * the W112-B class) and the god-birth's slot spawn had no live
     * instance to take the row.  The chara side of each row is the HOST
     * stem's e_CharaId-first primary (the W118 naming law: MAR.ILM ->
     * "MonsterIncubator", chara_file_infos.c:31; BAR.ILM -> "BloodyIn-
     * cubator", :45; LITL.ILM -> "LittleIncubus", :49; BOS.ILM ->
     * "Incubus", :30) — the alias-row identity (Incubator...) is the
     * walk's own row-keyed rebind's business (sh1_anm_chara_slot_spawn),
     * the DMS pairing keeps the host primary (sh1_chara_bind_dms pairs
     * by the HOST name and the rebind never un-pairs the track). */
    { "MAR",  "MonsterIncubator" }, /* map7_s03_3.c:5213 (NPC4 — the god) */
    { "BAR",  "BloodyIncubator" },  /* map7_s03_3.c:5217 (NPC5) */
    { "LITL", "LittleIncubus" },    /* map7_s03_3.c:5221 (NPC0) */
    { "BOS",  "Incubus" },          /* map7_s03_3.c:5225 (NPC2) */
    /* W167 (POOL1 audit): the Mumbler's own DMS track name — POOL1's
     * driver loads Chara_Mumbler (map5_s02_2.c:536, model FILE_CHARA_
     * CLD4_ILM per chara_file_infos.c:17) into NPC1 and reads its TRS
     * from the "CLD4" entry every tick (map5_s02_2.c:836). Without this
     * row the name resolved to NOTHING: sh1_chara_bind_dms never paired
     * the Mumbler instance to the CLD4 entry (dmsIdx stayed -1), so he
     * held his spawn pose for the whole bar-fight cutscene while the
     * Kaufmann/hero tracks played. CLD4 is the ONLY unmapped NPC-track
     * name in the 44-file DMS census (the rest are the LIGH/L_IN light
     * pair, the world-object tracks ADOO/SFLA/BIN/BABY and KITCHEN1's
     * never-queried ENEM). */
    { "CLD4", "Mumbler" },        /* POOL1 (map5_s02_2.c:836, NPC1; load :536) */
    { NULL, NULL }
};
/* e_CharaId (chara.h:69-125) — the full roster (W110: the corpus is now
 * every chara whose trio is staged; the ids feed the vcam enemy scan
 * (v50 G-F1's 2..24 gate), the DMS TRS pair law and the dump censuses) */
static const struct { const char *name; int id; } ANM_CHARA_IDS[] = {
    { "Harry", 1 }, { "AirScreamer", 2 }, { "NightFlutter", 3 },
    { "Groaner", 4 }, { "Wormhead", 5 }, { "LarvalStalker", 6 },
    { "Stalker", 7 }, { "GreyChild", 8 }, { "Mumbler", 9 },
    { "HangedScratcher", 10 }, { "Creeper", 11 }, { "Romper", 12 },
    { "Chicken", 13 }, { "SplitHead", 14 }, { "Floatstinger", 15 },
    { "PuppetNurse", 16 }, { "DummyNurse", 17 }, { "PuppetDoctor", 18 },
    { "DummyDoctor", 19 }, { "Twinfeeler", 20 },
    { "Bloodsucker", 21 }, { "Incubus", 22 }, { "MonsterIncubator", 23 },
    { "MonsterCybil", 24 }, { "LockerDeadBody", 25 }, { "Cybil", 26 },
    { "EndingCybil", 27 }, { "Cheryl", 28 }, { "Cat", 29 },
    { "Dahlia", 30 }, { "EndingDahlia", 31 }, { "Lisa", 32 },
    { "BloodyLisa", 33 }, { "Alessa", 34 }, { "GhostChildAlessa", 35 },
    { "Incubator", 36 }, { "BloodyIncubator", 37 }, { "Kaufmann", 38 },
    { "EndingKaufmann", 39 }, { "Flauros", 40 }, { "LittleIncubus", 41 },
    { "GhostDoctor", 42 }, { "Parasite", 43 },
    { NULL, 0 }
};
/* the staged chara-GLB ILM STEMS (chara_file_infos.c:9 Harry
 * FILE_CHARA_HERO_ILM, :19 Creeper FILE_CHARA_COC_ILM, :36 Cheryl
 * FILE_CHARA_SRL_ILM, :42 Alessa FILE_CHARA_AR_ILM, :41 BloodyLisa
 * FILE_CHARA_BLISA_ILM, :40 Lisa FILE_CHARA_LISA_ILM) — the corpus'
 * glbs_chara/<STEM>.glb file names (the stem-named emission law:
 * the e_CharaId-FIRST row claims the shared stems) */
static const struct { const char *chara; const char *stem; } ANM_CHARA_STEMS[] = {
    { "Harry", "HERO" }, { "Creeper", "COC" }, { "Cheryl", "SRL" },
    { "Alessa", "AR" }, { "Lisa", "LISA" }, { "BloodyLisa", "BLISA" },
    /* W111: the four charas the new roster rows bind (CHARA_FILE_INFOS'
     * own modelFileIdx rows — the staged glbs_chara/<STEM>.glb names):
     * SIBYL :34, DARIA :38, DOC :50, BFLU :48) */
    { "Cybil", "SIBYL" }, { "Dahlia", "DARIA" },
    { "GhostDoctor", "DOC" }, { "Flauros", "BFLU" },
    /* W130: THE STAGED-CORPUS STEMS — every row VERIFIED against the
     * staged GLB's own extras.chara.name (the B4/CI factory corpus: the
     * 10-speaker set + the W130 enemy set; MSB=MonsterCybil,
     * ICU=Parasite, KAU=Kaufmann, TAR=GhostChildAlessa, MAR=Monster-
     * Incubator, BAR=BloodyIncubator, ROD=Bloodsucker, CLD4=Mumbler,
     * CLD1=LarvalStalker, CLD2=Stalker, CLD3=GreyChild, DOG=Groaner,
     * DG2=Wormhead, JACK=Romper, SLT=HangedScratcher, WRM=Twinfeeler,
     * MTH=Floatstinger, FAT=SplitHead, BOS=Incubus, CKN=Chicken,
     * DEAD=LockerDeadBody, DUMMY=DummyNurse, BD2=NightFlutter,
     * BIRD=AirScreamer). Serves the boot's LOAD-ROW staging (sh1_main.c:
     * the driver's Chara_Load rows name charas the DMS roster never
     * names — NURSE1's BloodyLisa, CAFE's AirScreamer) and
     * sh1_anm_npc_rebind's TO-chara slice load. */
    { "MonsterCybil", "MSB" }, { "Parasite", "ICU" },
    { "Kaufmann", "KAU" }, { "AirScreamer", "BIRD" },
    { "GhostChildAlessa", "TAR" }, { "MonsterIncubator", "MAR" },
    { "BloodyIncubator", "BAR" }, { "Bloodsucker", "ROD" },
    { "Mumbler", "CLD4" }, { "LarvalStalker", "CLD1" },
    { "Stalker", "CLD2" }, { "GreyChild", "CLD3" },
    { "Groaner", "DOG" }, { "Wormhead", "DG2" },
    { "Romper", "JACK" }, { "HangedScratcher", "SLT" },
    { "Twinfeeler", "WRM" }, { "Floatstinger", "MTH" },
    { "SplitHead", "FAT" }, { "Incubus", "BOS" },
    { "Chicken", "CKN" }, { "LockerDeadBody", "DEAD" },
    { "DummyNurse", "DUMMY" }, { "NightFlutter", "BD2" },
    /* W135-A5: THE ALIAS-ROW STEMS — the four e_CharaId rows whose
     * modelFileIdx SHARES a host ILM (chara_file_infos.c:35 EndingCybil
     * -> SIBYL.ILM, :39 EndingDahlia -> DARIA.ILM, :47 EndingKaufmann
     * -> KAU.ILM, :44 Incubator -> MAR.ILM — the W118 fold's own rows).
     * The boot's LOAD-ROW staging (sh1_main.c's "roster ∪ spawns" law)
     * feeds the spawns2 charaIds here: the finale's modelLoad/slotSpawn
     * rows name Chara_Incubator (map7_s03_3.c:5913/:6007) and the
     * Chara_Ending* rows (:5725/:5852/:6128...) — without these stems
     * the staging skipped them ("no staged stem (the ANM_CHARA_STEMS
     * map)") and the walk's row-keyed rebind had no host instance to
     * take the row (the god never rendered). */
    { "Incubator", "MAR" }, { "EndingCybil", "SIBYL" },
    { "EndingDahlia", "DARIA" }, { "EndingKaufmann", "KAU" },
    { NULL, NULL }
};

/* V46-V (A2 M-3 / A1 F4): the DMS-roster auto-actor's name resolution —
 * the drivers' own 4-char DMS name -> the STAGED chara-GLB stem.
 * ANM_DMS_NAMES pairs the DMS name to the chara, ANM_CHARA_STEMS to the
 * ILM stem; the corpus rosters never use the stems themselves for the
 * non-Harry charas (Alessa is ARSI/ARIS, never "AR"; HALLWAY's ALES is
 * the GHOST CHILD GhostChildAlessa -> TAR, W189), so probing
 * glbs_chara/<DMS-NAME>.glb by direct name alone left TAR/AR/SRL/COC
 * unreachable (HALLWAY.DMS's ALES was silently skipped). Returns NULL
 * when the DMS name has no map entry or the chara has no staged stem
 * (the light/helper names, the unripped charas — Lisa, Cybil...). */
/* W123/E1: the DMS roster name -> the CHARA name (the mixed-case form
 * the AnmChara registry keys on) — the walk's charaStates resolution
 * (target NPCn -> roster[1+n] -> this -> the npc-state map). */
const char *sh1_anm_dms_chara_name(const char *dmsName) {
    for (int t = 0; ANM_DMS_NAMES[t].dms; t++)
        if (!strncmp(dmsName, ANM_DMS_NAMES[t].dms, 4))
            return ANM_DMS_NAMES[t].chara;
    return NULL;
}

const char *sh1_anm_dms_glb_stem(const char *dmsName) {
    for (int t = 0; ANM_DMS_NAMES[t].dms; t++)
        if (!strncmp(dmsName, ANM_DMS_NAMES[t].dms, 4))
            for (int s = 0; ANM_CHARA_STEMS[s].chara; s++)
                if (!strcmp(ANM_DMS_NAMES[t].chara,
                            ANM_CHARA_STEMS[s].chara))
                    return ANM_CHARA_STEMS[s].stem;
    return NULL;
}

/* W130: the CHARA NAME -> the staged chara-GLB STEM (the inverse of
 * sh1_anm_dms_glb_stem's chara->stem half) — the boot's LOAD-ROW staging
 * law (sh1_main.c: the driver's Chara_Load/Chara_Spawn rows name charas
 * the DMS roster never names — NURSE1's Chara_Load(1, Chara_BloodyLisa)
 * at map7_s01_2.c:344, CAFE's Chara_Load(0, Chara_AirScreamer) at
 * map0_s01_events.c:427 — the engine registers those models for their
 * LATER spawns; the PoC stages the same GLBs so the runtime re-bind has
 * its TO chara). NULL = no staged stem (the graceful skip). */
const char *sh1_anm_chara_glb_stem(const char *charaName) {
    if (!charaName || !charaName[0]) return NULL;
    for (int s = 0; ANM_CHARA_STEMS[s].chara; s++)
        if (!strcmp(charaName, ANM_CHARA_STEMS[s].chara))
            return ANM_CHARA_STEMS[s].stem;
    return NULL;
}

/* W127: the map-ANM clip name law — "<STEM>_st<animIdx>_<playback>"
 * (the W118 <ANM-STEM>_ namespace law + the W114-R3 rowname idiom; the
 * anim idx is the row's engine identity — the per-map anims have no
 * decomp enum names, harry.h:46 "Anims 38 and above are per-map").
 * Parses one animations[] entry name into (stemLen, animIdx, pb: 1 once /
 * 2 loop / 3 blend); returns 0 when the name is not a map clip (the
 * base/alias clips' own name laws). The playback suffix anchors the
 * parse (the stems carry no lowercase "_st<digits>_" run — the disc
 * stems are uppercase; a mis-cut falls out at the strncmp below). */
static int sh1_anm_map_clip_name_parse(const char *nm, int *stemLen,
                                       int *animIdx, int *pb) {
    if (!nm) return 0;
    size_t len = strlen(nm);
    int p = 0;
    if (len >= 5 && !strcmp(nm + len - 5, "_once")) { p = 1; len -= 5; }
    else if (len >= 5 && !strcmp(nm + len - 5, "_loop")) { p = 2; len -= 5; }
    else if (len >= 6 && !strcmp(nm + len - 6, "_blend")) { p = 3; len -= 6; }
    else return 0;
    /* the anim-idx digits between the "_st" marker and the suffix */
    size_t d = len;
    while (d > 0 && nm[d - 1] >= '0' && nm[d - 1] <= '9') d--;
    if (d == len || d < 4) return 0;      /* no digits / no room for _st */
    if (strncmp(nm + d - 3, "_st", 3) != 0) return 0;
    if (d - 3 == 0) return 0;              /* an empty stem */
    long v = strtol(nm + d, NULL, 10);
    if (v < 0 || v > 95) return 0;        /* the map anim-idx range */
    *stemLen = (int)(d - 3);
    *animIdx = (int)v;
    *pb = p;
    return 1;
}

/* ==================================================================== */
/* the chara GLB skin parse — a parallel walk of the SAME node graph the  */
/* scene loader walks (glb_walk_node, sh1_sh1x_ot.c:53-169), with the    */
/* SAME primitive gates (POSITION+TEXCOORD_0 required, accessor success,  */
/* count/component match) so the vertex sequence is index-aligned with   */
/* the merged Scene's slice.                                             */
/* ==================================================================== */
static int sh1anm_skin_parse(Glb *g, AnmChara *c, const char *path) {
    const JValue *nodes = jarr(g->json, "nodes");
    const JValue *meshes = jarr(g->json, "meshes");
    int sceneIdx = jint(g->json, "scene", 0);
    const JValue *sceneDef = jat(jarr(g->json, "scenes"), sceneIdx);
    const JValue *roots = jarr(sceneDef, "nodes");
    int nRoots = jcount(roots);
    int meshNode = -1, meshIdx = -1, skinIdx = -1;
    for (int i = 0; i < nRoots && meshNode < 0; i++) {
        int stack[256], sp = 0;
        stack[sp++] = (int)jat(roots, i)->num;
        while (sp > 0) {
            int ni = stack[--sp];
            if (sp >= 254) break;
            const JValue *node = jat(nodes, ni);
            if (!node) continue;
            int m = jint(node, "mesh", -1);
            int sk = jint(node, "skin", -1);
            if (m >= 0 && sk >= 0) { meshNode = ni; meshIdx = m; skinIdx = sk; break; }
            const JValue *ch = jarr(node, "children");
            int nc = jcount(ch);
            for (int k = 0; k < nc && sp < 255; k++)
                stack[sp++] = (int)jat(ch, k)->num;
        }
    }
    if (meshNode < 0) {
        LOG_ERR("chara %s: no skinned mesh node (the F1b chara "
                "GLBs carry mesh+skin on one node)\n", path);
        return 0;
    }
    /* the chara name + id — the F1b emitter's scene extras (the
     * "ILM-chara" format: extras.chara at the SCENE level, with
     * charaFileInfo.animFile naming the chara's own ANM) */
    const JValue *sceneEx = jget(sceneDef, "extras");
    const JValue *chInfo = jget(sceneEx, "chara");
    snprintf(c->name, sizeof(c->name), "%s", jstr(chInfo, "name", "?"));
    for (int i = 0; ANM_CHARA_IDS[i].name; i++)
        if (!strcmp(ANM_CHARA_IDS[i].name, c->name))
            c->charaId = ANM_CHARA_IDS[i].id;
    /* the GLB's own ANM file name (CHARA_FILE_INFOS' animFile — the
     * F1b GLB carries it for exactly this resolution) */
    const char *anmFile =
        jstr(jget(chInfo, "charaFileInfo"), "animFile", "");
    snprintf(c->anmFile, sizeof(c->anmFile), "%s", anmFile);
    /* W110: the GLB's OWN embedded ANM (extras.chara.anm.anmRaw, base64 —
     * the byte-exact ANIM/<animFile> file; the engine's own payload of
     * CHARA_FILE_INFOS' animFileIdx): decoded HERE while the GLB is open,
     * so the chara add can play the animations with ONLY the GLB staged
     * (the disk ANM stays a fallback, never a requirement) */
    {
        const char *rawB64 = jstr(jget(chInfo, "anm"), "anmRaw", NULL);
        if (rawB64 && rawB64[0]) {
            int need = (int)(strlen(rawB64) * 3 / 4) + 4;
            uint8_t *raw = (uint8_t *)malloc((size_t)need);
            if (raw) {
                int nb = sh_b64_decode(rawB64, raw, need);
                if (nb > 0) {
                    c->anmRaw = raw;
                    c->anmRawSize = (size_t)nb;
                } else {
                    free(raw);
                }
            }
        }
    }
    /* W113: the GLB's embedded MAP ANMs (extras.chara.mapAnims[] =
     * [{file, bytes}] — the ripper's embed; base64 like anmRaw). Harry's
     * GLB carries the 38 live HB_M slots + the HBM6_S4B/S4C/HBM7_SLS
     * specials (+ the HB_WEP weapon files, raw-only) so the map-status
     * rows resolve with ONLY the GLB staged. */
    {
        /* the embed's own shape: {law, files:[{file, bytes, size}], count,
         * notStaged} — the FILES array is the payload (the ripper's
         * MAP_ANM_EMBED contract). */
        const JValue *maps = jarr(jget(chInfo, "mapAnims"), "files");
        int n = jcount(maps);
        if (n > 64) n = 64;
        for (int mi = 0; mi < n; mi++) {
            const JValue *ent = jat(maps, mi);
            const char *fn = jstr(ent, "file", "");
            const char *b64 = jstr(ent, "bytes", NULL);
            if (!fn[0] || !b64 || !b64[0]) continue;
            int need = (int)(strlen(b64) * 3 / 4) + 4;
            uint8_t *raw = (uint8_t *)malloc((size_t)need);
            if (!raw) continue;
            int nb = sh_b64_decode(b64, raw, need);
            if (nb > 0) {
                int k = c->mapCount;
                if (k < 64) {
                    snprintf(c->mapFiles[k], sizeof(c->mapFiles[k]), "%s", fn);
                    c->mapBytes[k] = raw;
                    c->mapSizes[k] = (size_t)nb;
                    c->mapCount++;
                } else {
                    free(raw);
                }
            } else {
                free(raw);
            }
        }
    }

    /* W127: the DEDICATED animations[] field's OWN map-ANM clips — the
     * "<STEM>_st<animIdx>_<playback>" roster (the owner's #1 law: ALL
     * animations in the glTF animations[] field, the W124 A5-F2 gap
     * closed; tools/ilm2gltf.py's _emit_map_anm_animations). Indexed
     * HERE while the GLB is open: the runtime's GLB-first map-ANM
     * resolution (sh1_anm_player_map_load_glb) reads the roster BEFORE
     * the extras payload, and the driver-fired status trace resolves the
     * clip by the anim idx (ANIM_STATUS_IDX_GET, anim.h:58-59).
     * A pre-W127 vintage GLB carries none — the roster stays empty and
     * the extras payload/raw file serve (the documented fallback). */
    {
        const JValue *anims = jarr(g->json, "animations");
        int na = jcount(anims);
        for (int ai = 0; ai < na; ai++) {
            const JValue *a = jat(anims, ai);
            const char *nm = jstr(a, "name", "");
            int stemLen = 0, animIdx = 0, pb = 0;
            if (!sh1_anm_map_clip_name_parse(nm, &stemLen, &animIdx, &pb))
                continue;      /* a base/alias clip (its own name law) */
            int s = -1;
            for (int t = 0; t < c->mapClipN; t++)
                if (strncasecmp(c->mapClipStem[t], nm,
                                (size_t)stemLen) == 0 &&
                    (int)strlen(c->mapClipStem[t]) == stemLen) {
                    s = t;
                    break;
                }
            if (s < 0) {
                if (c->mapClipN >= 72) {
                    LOG_WARN("[anm-chara] map-clip roster full at "
                            "'%s' (72 stems) — the clip is dropped from the "
                            "roster (the raw payload still serves)\n", nm);
                    continue;
                }
                s = c->mapClipN++;
                snprintf(c->mapClipStem[s], sizeof(c->mapClipStem[s]),
                         "%.*s", stemLen, nm);
            }
            if (animIdx < 78 && c->mapClipPB[s][animIdx] == 0) {
                c->mapClipPB[s][animIdx] = (uint8_t)pb;
                c->mapClipCount[s]++;
            }
        }
    }

    /* the skin: joints (node idx) -> bone idx via extras.sh1xAnmBone */
    const JValue *skin = jat(jarr(g->json, "skins"), skinIdx);
    const JValue *joints = jarr(skin, "joints");
    int nJoints = jcount(joints);
    if (nJoints < 2 || nJoints > ANM_MAX_BONES) {
        LOG_ERR("chara %s: skin has %d joints\n", path, nJoints);
        return 0;
    }
    int jointBone[ANM_MAX_BONES];
    int maxBone = 0;
    for (int k = 0; k < nJoints; k++) {
        int nodeIdx = (int)jat(joints, k)->num;
        const JValue *node = jat(nodes, nodeIdx);
        const JValue *bex = jget(jget(node, "extras"), "sh1xAnmBone");
        int boneIdx = bex ? (int)bex->num : -1;
        if (boneIdx < 0 || boneIdx >= ANM_MAX_BONES) {
            LOG_ERR("chara %s: skin joint %d (node %d) carries no "
                    "sh1xAnmBone extra\n", path, k, nodeIdx);
            return 0;
        }
        jointBone[k] = boneIdx;
        if (boneIdx > maxBone) maxBone = boneIdx;
    }
    c->boneCount = maxBone + 1;
    /* the GLB's own bind skeleton (the no-ANM fallback): each joint's
     * parent within the joint set + its node translation mapped back to
     * the engine frame (GLB (x,y,z) -> engine (x,-y,-z), Q8 meters — the
     * same S=diag(1,-1,-1) conjugation the skin write applies). F1b's
     * contract: node TRS == the ANM bind locals, so this equals
     * Anim_BonesInit's static-bone output when the ANM is present. */
    {
        int jointNode[ANM_MAX_BONES];
        for (int k = 0; k < nJoints; k++) jointNode[k] = (int)jat(joints, k)->num;
        for (int k = 0; k < nJoints; k++) {
            int b = jointBone[k];
            c->glbParent[b] = -1;
            /* walk the node's ancestors until one is a joint */
            int cur = jointNode[k];
            for (int hop = 0; hop < 64; hop++) {
                int par = -1;
                for (int n = 0; n < jcount(nodes); n++) {
                    const JValue *ch = jarr(jat(nodes, n), "children");
                    int nc = jcount(ch);
                    for (int t = 0; t < nc; t++)
                        if ((int)jat(ch, t)->num == cur) { par = n; break; }
                    if (par >= 0) break;
                }
                if (par < 0) break;
                int pb = -1;
                for (int k2 = 0; k2 < nJoints; k2++)
                    if (jointNode[k2] == par) { pb = jointBone[k2]; break; }
                if (pb >= 0) { c->glbParent[b] = (int8_t)pb; break; }
                cur = par;
            }
            const JValue *node = jat(nodes, jointNode[k]);
            const JValue *tr = jarr(node, "translation");
            double tx = jcount(tr) > 0 ? jat(tr, 0)->num : 0.0;
            double ty = jcount(tr) > 1 ? jat(tr, 1)->num : 0.0;
            double tz = jcount(tr) > 2 ? jat(tr, 2)->num : 0.0;
            c->glbBindT[b][0] = (int32_t)llround(tx * 256.0);
            c->glbBindT[b][1] = (int32_t)llround(-ty * 256.0);
            c->glbBindT[b][2] = (int32_t)llround(-tz * 256.0);
        }
    }
    /* the inverseBindMatrices (MAT4 float, GLB frame) — glb_accessor's
     * MAT4 type maps to comps 16 (one 64-byte element per joint); the
     * flat float read below walks the 16 entries of each matrix.
     * W97: the bytes are laid out per the glTF 2.0 SPEC — COLUMN-major
     * (spec 5.24.3; the translation of a pure-translation IBM sits at
     * flat[12],[13],[14]). The legacy pre-W97 files were emitted
     * ROW-major (translation at flat[3],[7],[11] — the W97-A2 oracle
     * proved a spec consumer reads those as a projective garbage
     * transform: the "noodle arms" symptom, maxDev 2.482 m). Both
     * layouts are detected here — the chara IBM is a pure translation
     * at bind (ilm2gltf.py: inverse(bind world), identity rotations, a
     * documented invariant of the emission), so exactly one of the two
     * translation slots is non-zero — and the LEGACY bytes are
     * transposed in place to the canonical spec layout, so the skin
     * write reads one layout only. */
    c->ibm = (float *)calloc((size_t)c->boneCount * 16, sizeof(float));
    {
        int ibmAcc = jint(skin, "inverseBindMatrices", -1);
        AccView v;
        if (ibmAcc < 0 || !glb_accessor(g, ibmAcc, &v) || v.comps != 16 ||
            v.compType != GL_FLOAT || v.count < nJoints) {
            LOG_ERR("chara %s: bad inverseBindMatrices\n", path);
            free(c->ibm); c->ibm = NULL;   /* B2-F5: the parse's own cleanup */
            return 0;
        }
        const uint8_t *p = v.ptr;
        for (int k = 0; k < nJoints; k++) {
            int b = jointBone[k];
            for (int e = 0; e < 16; e++) {
                float f;
                memcpy(&f, p + (size_t)k * (size_t)v.byteStride + 4u * (size_t)e, 4);
                c->ibm[b * 16 + e] = f;
            }
        }
        /* the layout verdict on the first non-identity joint (k=1: the
         * torso's IBM always carries the root translation; every joint
         * with a zero row 4th-col AND a non-zero 4th-row translation is
         * legacy). The pure-translation bind invariant makes this
         * deterministic: identity matrices are layout-agnostic. */
        int legacy = 0;
        for (int k = 0; k < nJoints && !legacy; k++) {
            const float *m = &c->ibm[jointBone[k] * 16];
            int colT = (m[12] != 0.0f || m[13] != 0.0f || m[14] != 0.0f);
            int rowT = (m[3] != 0.0f || m[7] != 0.0f || m[11] != 0.0f);
            int ident3 = (m[0] == 1.0f && m[5] == 1.0f && m[10] == 1.0f);
            if (ident3 && rowT && !colT) legacy = 1;   /* translation in row 4 = row-major bytes */
        }
        if (legacy) {
            if (sh1_log_verbose())
            LOG_DBG("[anm-chara] %s: legacy row-major inverseBindMatrices "
                   "(pre-W97 emission) - normalized to the spec layout\n", path);
            for (int k = 0; k < nJoints; k++) {
                float *m = &c->ibm[jointBone[k] * 16];
                for (int r = 0; r < 4; r++)
                    for (int cc = r + 1; cc < 4; cc++) {
                        float t = m[r * 4 + cc];
                        m[r * 4 + cc] = m[cc * 4 + r];
                        m[cc * 4 + r] = t;
                    }
            }
        }
    }
    /* the chara name print + the F1b bind check: at the bind all local
     * rotations are identity, so IBM[j] must be a pure -translation */
    LOG_DBG("[anm-chara] %s: '%s' (charaId %d), %d joints, bones 0..%d\n",
           path, c->name, c->charaId, nJoints, c->boneCount - 1);

    /* the mesh primitives — the vertex walk (the glb_walk_node gates) */
    const JValue *prims = jarr(jat(meshes, meshIdx), "primitives");
    int np = jcount(prims);
    size_t cap = 0, n = 0;
    float *pos = NULL, *nrm = NULL;
    uint8_t *jn = NULL;
    for (int p = 0; p < np; p++) {
        const JValue *prim = jat(prims, p);
        const JValue *attrs = jget(prim, "attributes");
        if (!attrs) continue;
        int posAcc = jint(attrs, "POSITION", -1);
        int uvAcc = jint(attrs, "TEXCOORD_0", -1);
        int nrmAcc = jint(attrs, "NORMAL", -1);
        int jntAcc = jint(attrs, "JOINTS_0", -1);
        if (posAcc < 0 || uvAcc < 0) continue;      /* the walk gate */
        AccView pv, uvv, nv, jv;
        if (!glb_accessor(g, posAcc, &pv) || !glb_accessor(g, uvAcc, &uvv))
            continue;
        if (pv.count != uvv.count || pv.comps != 3 || uvv.comps != 2)
            continue;
        if (jntAcc < 0 || !glb_accessor(g, jntAcc, &jv) ||
            (jv.comps != 1 && jv.comps != 4)) {
            /* W97: the spec's JOINTS_0 is VEC4 (one influence: (j,0,0,0));
             * comps 1 = the legacy pre-W97 SCALAR emission (same joint
             * index in component 0 — both read the same way) */
            LOG_ERR("chara %s: primitive %d has no JOINTS_0 — but "
                    "its POSITION+TEXCOORD_0 gate means the scene MERGE "
                    "would include it: the vertex streams would desync "
                    "(B2-F12); refusing the parse\n", path, p);
            free(pos); free(nrm); free(jn);
            free(c->ibm); c->ibm = NULL;
            return 0;
        }
        /* B2-F11: WEIGHTS_0 sanity — the engine's binding is RIGID (one
         * influence, A1 §1.5 "no per-vertex weights anywhere in the
         * pipeline"), so a spec VEC4 file must carry (1,0,0,0)-class
         * weights; a real weighted skin would silently misrender through
         * the comp-0-only read, so verify the max component sits at 0 */
        int wgtAcc = jint(attrs, "WEIGHTS_0", -1);
        if (wgtAcc >= 0 && jv.comps == 4) {
            AccView wv;
            if (glb_accessor(g, wgtAcc, &wv) && wv.count == pv.count &&
                wv.comps == 4 && wv.compType == GL_FLOAT) {
                for (int i = 0; i < pv.count; i++) {
                    float w0 = (float)acc_get(&wv, i, 0),
                          w1 = (float)acc_get(&wv, i, 1),
                          w2 = (float)acc_get(&wv, i, 2),
                          w3 = (float)acc_get(&wv, i, 3);
                    if (w1 != 0.0f || w2 != 0.0f || w3 != 0.0f ||
                        w0 < 0.999f || w0 > 1.001f) {
                        LOG_ERR("chara %s: WEIGHTS_0 vertex %d = "
                                "(%g,%g,%g,%g) — NOT the rigid 1-influence "
                                "form the engine skin read implements; "
                                "refusing\n", path, i, w0, w1, w2, w3);
                        free(pos); free(nrm); free(jn);
                        free(c->ibm); c->ibm = NULL;
                        return 0;
                    }
                }
            }
        }
        /* V46-F1 (A1-F2): the count-mismatch gate — the vertex loop below
         * reads acc_get(&jv, i, 0) at every POSITION index, but
         * glb_accessor's bounds formula (V45 B-2, sh1_scene.c:2383-2389)
         * only validates the accessor's OWN count: a JOINTS_0 count <
         * POSITION count reads past the accessor span (and past the
         * whole heap buffer when the bufferView sits at the BIN tail —
         * the pre-fix ASAN heap-buffer-overflow at the old sh1_anm.c:995
         * <- sh1_scene.c:2407). The pv/uv count gate one block up is the
         * mirror; a mismatch skips the primitive (reject/fallback, never
         * a crash). V46-V-anm (the W98 merge): kept as the branch's own
         * skip form — REFUSE (W98-B's B2-F12 discipline for the
         * missing-attribute case) would trip sh1_main's fatal
         * ci < 0 exit 1 at boot; the skip keeps the chara's remaining
         * primitives parsing/binding/rendering (RC=0, the graceful
         * gate). */
        if (jv.count != pv.count) {
            LOG_ERR("chara %s: primitive %d JOINTS_0 count %d != "
                    "POSITION count %d\n", path, p, jv.count, pv.count);
            continue;
        }
        int haveNrm = (nrmAcc >= 0 && glb_accessor(g, nrmAcc, &nv) &&
                       nv.count == pv.count && nv.comps == 3);
        if ((size_t)(n + pv.count) > cap) {
            while ((size_t)(n + pv.count) > cap) cap = cap ? cap * 2 : 2048;
            /* B2-F7: the temp-pointer realloc idiom — a failed realloc
             * used to overwrite the live pointers (leak + NULL deref) */
            float *npos = (float *)realloc(pos, cap * 3 * sizeof(float));
            float *nnrm = (float *)realloc(nrm, cap * 3 * sizeof(float));
            uint8_t *njn = (uint8_t *)realloc(jn, cap);
            if (!npos || !nnrm || !njn) {
                LOG_ERR("chara %s: out of memory\n", path);
                free(npos ? npos : pos); free(nnrm ? nnrm : nrm);
                free(njn ? njn : jn);
                free(c->ibm); c->ibm = NULL;
                return 0;
            }
            pos = npos; nrm = nnrm; jn = njn;
        }
        for (int i = 0; i < pv.count; i++) {
            pos[(n + i) * 3 + 0] = (float)acc_get(&pv, i, 0);
            pos[(n + i) * 3 + 1] = (float)acc_get(&pv, i, 1);
            pos[(n + i) * 3 + 2] = (float)acc_get(&pv, i, 2);
            if (haveNrm) {
                nrm[(n + i) * 3 + 0] = (float)acc_get(&nv, i, 0);
                nrm[(n + i) * 3 + 1] = (float)acc_get(&nv, i, 1);
                nrm[(n + i) * 3 + 2] = (float)acc_get(&nv, i, 2);
            } else {
                nrm[(n + i) * 3 + 0] = 0;
                nrm[(n + i) * 3 + 1] = 1;
                nrm[(n + i) * 3 + 2] = 0;
            }
            int sj = (int)acc_get(&jv, i, 0);   /* the skin joint idx */
            if (sj < 0 || sj >= nJoints) {
                LOG_ERR("chara %s: JOINTS_0 %d out of range\n", path, sj);
                free(pos); free(nrm); free(jn);
                free(c->ibm); c->ibm = NULL;
                return 0;
            }
            jn[n + i] = (uint8_t)jointBone[sj];
        }
        n += (size_t)pv.count;
    }
    if (n == 0) {
        LOG_ERR("chara %s: no skinned vertices parsed\n", path);
        free(pos); free(nrm); free(jn);
        free(c->ibm); c->ibm = NULL;
        return 0;
    }
    c->vertCount = (int)n;
    c->bindPos = pos;
    c->bindNrm = nrm;
    c->joint = jn;
    /* W134-A3 (RC-2): the alias rows + sets stage HERE — the skin's own
     * boneCount (the joints parse above) is the compat gate the alias
     * parses must pass. Placed at the parse tail so no later failure
     * path can leak the staged buffers (the shutdown owns them). */
    sh1_anm_alias_stage(c, chInfo, path);
    return 1;
}

/* the no-ANM bind init: the GLB's own skeleton (the F1b node TRS = the
 * ANM bind locals, so this mirrors Anim_BonesInit's static-bone output;
 * bone 0 carries the IDENTITY GsInitCoordinate2 writes (anim.c:39 — the
 * GsIDMATRIX copy: diag 4096, zero translation, flg 0; see the full law
 * note at anm_bones_init above)) */
static void anm_bones_init_glb(const AnmChara *c, AnmBoneCoord *bc) {
    memset(&bc[0], 0, sizeof(AnmBoneCoord));
    for (int i = 0; i < 3; i++)
        bc[0].m[i * 3 + i] = ANM_Q12_ANGLE_360;   /* the GsIDMATRIX diag */
    for (int b = 1; b < c->boneCount; b++) {
        for (int i = 0; i < 3; i++)
            bc[b].t[i] = c->glbBindT[b][i];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
                bc[b].m[i * 3 + j] =
                    (j == i) ? ANM_Q12_ANGLE_360 : 0;
    }
}

/* ==================================================================== */
/* the world compose + the skinned write                                  */
/* ==================================================================== */

/* bone 0's rotation: Math_RotMatrixZxyNegGte — see the header note; the
 * engine's own verbatim ZxyNeg port (sh1x_rot_matrix_zxy_neg,
 * sh1_render.c:2880-2914) writes the same 9 slots; this TU is unity-included
 * AFTER sh1_render.c, so the definition is already in scope. */

/* one instance's per-tick skin write: composes the bone worlds in the
 * engine's Q12/Q8 integers (the GsGetLws discipline), conjugates to the
 * GLB frame and skins every vertex through the joint IBM. W103-B: for the
 * PLAYER insts the composed worlds are ALSO persisted (the engine's
 * camera reads the player's bone coords off the same compose —
 * Vw_CoordHierarchyMatrixCompute in vcMakeHeroHeadPos/vcMixSelfView-
 * EffectToWatchTgtPos, vc_util.c:174-194 / vc_main.c:1409-1410) — the
 * const drops for that write. */
static void anm_inst_skin_write(AnmCharaInst *inst) {
    const AnmChara *c = inst->c;
    if (!c || !inst->sceneVerts || !c->vertCount) return;
    const Sh1Anm *a = &c->anm;
    const int boneCount = c->hasAnm ? a->boneCount : c->boneCount;

    /* bone 0: the actor TRS (characters/player.c:226-228 +
     * Math_RotMatrixZxyNegGte at alessa.c:243; the flg reset :242) */
    AnmBoneCoord bc0;
    sh1x_rot_matrix_zxy_neg(inst->rotQ312, bc0.m);
    for (int i = 0; i < 3; i++)
        bc0.t[i] = inst->posQ12[i] >> 4;    /* Q12_TO_Q8 (fixed_point.h:399) */
    bc0.flg = 0;

    /* the world compose: parent_world * local, integer Q12 R + Q8 t */
    int32_t wR[ANM_MAX_BONES][9];
    int32_t wT[ANM_MAX_BONES][3];
    int have[ANM_MAX_BONES];
    memset(have, 0, sizeof(have));
    /* iterative topological walk (parents always precede children in the
     * bind table — anim.c:46 links super = &boneCoords[parent] and the
     * GsGetLws walk only needs the ancestor chain) */
    have[0] = 1;
    memcpy(wR[0], bc0.m, sizeof(bc0.m));
    memcpy(wT[0], bc0.t, sizeof(bc0.t));
    const int boneTotal = boneCount;   /* a fixed bound (W185 rename:
                                          * the old `remaining` was never
                                          * decremented) */
    for (int pass = 0; pass < boneTotal && boneTotal > 1; pass++) {
        for (int b = 1; b < boneTotal; b++) {
            if (have[b]) continue;
            int p = c->hasAnm ? a->parent[b] : c->glbParent[b];
            if (p < 0 || !have[p]) continue;
            /* R = parentR * localR (Q12; B2-F9: the GTE MAC discipline —
             * ONE truncation of the SUMMED products, like the engine's
             * Vw_MultiplyAndTransformMatrix (gte_ldclmv + rtir: the
             * accumulator is shifted once), not a per-product shift; the
             * translation compose below already used the sum-first form) */
            const int32_t *pr = wR[p];
            const int32_t *lr = inst->bones[b].m;
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++)
                    wR[b][i * 3 + j] = (int32_t)(
                        ((int64_t)pr[i * 3 + 0] * (int64_t)lr[0 * 3 + j] +
                         (int64_t)pr[i * 3 + 1] * (int64_t)lr[1 * 3 + j] +
                         (int64_t)pr[i * 3 + 2] * (int64_t)lr[2 * 3 + j])
                        >> 12);
            /* t = parentT + parentR * localT (Q12*Q8 >> 12 = Q8) */
            const int32_t *lt = inst->bones[b].t;
            for (int i = 0; i < 3; i++) {
                int64_t acc = 0;
                for (int j = 0; j < 3; j++)
                    acc += (int64_t)pr[i * 3 + j] * (int64_t)lt[j];
                wT[b][i] = wT[p][i] + (int32_t)(acc >> 12);
            }
            have[b] = 1;
        }
    }

    /* the GLB-frame skinning: for bone b, R_gl = S*R_eng*S (entry (r,c)
     * negated iff exactly one of r,c in {1,2}), t_gl = (x,-y,-z)/256 m */
    float wRgl[ANM_MAX_BONES][9];
    float wTgl[ANM_MAX_BONES][3];
    for (int b = 0; b < boneTotal; b++) {
        if (!have[b]) continue;
        for (int r = 0; r < 3; r++)
            for (int cc = 0; cc < 3; cc++) {
                float sgn = (((r == 1 || r == 2) ^ (cc == 1 || cc == 2)))
                            ? -1.0f : 1.0f;
                wRgl[b][r * 3 + cc] =
                    sgn * (float)wR[b][r * 3 + cc] / 4096.0f;
            }
        wTgl[b][0] = (float)wT[b][0] / 256.0f;
        wTgl[b][1] = -(float)wT[b][1] / 256.0f;
        wTgl[b][2] = -(float)wT[b][2] / 256.0f;
    }
    /* skin: skinned = R_gl * (IBM * v) + t_gl (WEIGHTS_0 == 1)
     * W97: the IBM bytes are read per the glTF 2.0 SPEC — COLUMN-major
     * (spec 5.24.3), translation at flat[12],[13],[14], row r at
     * flat[r], flat[r+4], flat[r+8], flat[r+12]. The emitted GLBs are
     * re-encoded to this layout (ilm2gltf.py W97); the legacy pre-W97
     * row-major files (translation at flat[3,7,11]) are detected at
     * PARSE time — the pure-translation bind invariant in
     * sh1anm_skin_parse above — and their bytes transposed IN PLACE to
     * this spec layout there, so this write reads ONE layout for every
     * file, old or new (the committed corpus is re-emitted with this
     * change; the parse-time tolerance only covers user-held old
     * files). */
    for (int v = 0; v < c->vertCount; v++) {
        int b = c->joint[v];
        if (b < 0 || b >= boneTotal || !have[b]) continue;
        /* the spec column-major IBM: l = IBM * v with the translation at
         * flat[12..14] (row r = flat[r],flat[r+4],flat[r+8],flat[r+12]) */
        const float *ib = &c->ibm[b * 16];
        const float *pv = &c->bindPos[v * 3];
        float lx = ib[0] * pv[0] + ib[4] * pv[1] + ib[8]  * pv[2] + ib[12];
        float ly = ib[1] * pv[0] + ib[5] * pv[1] + ib[9]  * pv[2] + ib[13];
        float lz = ib[2] * pv[0] + ib[6] * pv[1] + ib[10] * pv[2] + ib[14];
        const float *R = wRgl[b];
        float *dst = inst->sceneVerts + (size_t)(inst->sceneVertBase + v) * 8;
        /* W102-C: ROW-DOT the application — dst[r] = R[r*3+0]*lx +
         * R[r*3+1]*ly + R[r*3+2]*lz + t — the SAME orientation the
         * translation compose two blocks up applies pr[i*3+j]*lt[j]
         * (the engine's gte_rtir row-dot MAC law, vw_calc.c:264-280).
         * The old COLUMN-dot form (R[0]*lx + R[3]*ly + R[6]*lz) applied
         * R-TRANSPOSED = the INVERSE rotation (a rotation matrix's
         * transpose IS its inverse): every animated limb's world
         * rotation was applied INVERTED — the "arms and movement go
         * the OPPOSITE WAY" defect, 0.668 m max deviation on the
         * t=8 OPEN pose (engine-dst -0.1705,1.3676,-0.4743 vs the old
         * code's 0.1795,1.1359,-0.9933; the row-dot form reproduces
         * the engine dst to 0.000 m). Invisible at the bind (identity
         * rotations are symmetric) and to frontal-camera walk checks
         * (the counter-phase limb cycle mirrors bilaterally). */
        dst[0] = R[0] * lx + R[1] * ly + R[2] * lz + wTgl[b][0];
        dst[1] = R[3] * lx + R[4] * ly + R[5] * lz + wTgl[b][1];
        dst[2] = R[6] * lx + R[7] * ly + R[8] * lz + wTgl[b][2];
        /* the skinned normal: the bone rotation applied to the bind
         * normal (IBM is a pure translation at bind, so the local normal
         * IS the bind normal), renormalized — ROW-dot like the position */
        const float *nv = &c->bindNrm[v * 3];
        float nx = R[0] * nv[0] + R[1] * nv[1] + R[2] * nv[2];
        float ny = R[3] * nv[0] + R[4] * nv[1] + R[5] * nv[2];
        float nz = R[6] * nv[0] + R[7] * nv[1] + R[8] * nv[2];
        float nl = sqrtf(nx * nx + ny * ny + nz * nz);
        if (nl > 1e-12f) { nx /= nl; ny /= nl; nz /= nl; }
        dst[5] = nx; dst[6] = ny; dst[7] = nz;
    }

    /* W103-B: persist the composed worlds (the player insts only — the
     * block comment at the struct). The worlds are the engine's own
     * GsGetLws product in the ENGINE frame: R Q12 + t Q8; the consumer is
     * the camera runtime's head law (sh1_vcam.c vcMakeHeroHeadPos). */
    if (c->isPlayer) {
        for (int b = 0; b < boneTotal; b++) {
            if (!have[b]) continue;
            memcpy(inst->worldT[b], wT[b], sizeof(wT[b]));
            memcpy(inst->worldR[b], wR[b], sizeof(wR[b]));
        }
        inst->worldCount = boneTotal;
    }
}

/* ==================================================================== */
/* the per-tick driver: the DMS TRS + the ANM playback + the skin write    */
/* ==================================================================== */
static void anm_chara_dump_row(const Sh1Anm *a, const char *dumpName,
                               int instIdx, const AnmBoneCoord *bones) {
    if (!g_anmDump) return;
    for (int b = 0; b < a->boneCount; b++) {
        fprintf(g_anmDump, "%d,%s,%d,%d,%d,%d,%d", g_anmTick, dumpName,
                instIdx, b, a->parent[b], a->rotIdx[b], a->traIdx[b]);
        for (int i = 0; i < 3; i++) fprintf(g_anmDump, ",%d", bones[b].t[i]);
        for (int i = 0; i < 9; i++) fprintf(g_anmDump, ",%d", bones[b].m[i]);
        fprintf(g_anmDump, "\n");
    }
}

/* W97: the post-skin WORLD vertex audit — one row per (tick x chara x
 * instance x vertex): the engine-frame world position the skin write
 * actually produced (dst[0..2], GLB frame, meters) + the per-vertex joint
 * index. For the A2-style replica cross-check: any independent compose of
 * the same dumped LOCALS must reproduce these to float rounding. */
static FILE *g_anmVertDump = NULL;
static int g_anmVertBaseSeen = -1;
void sh1_anm_vert_dump_open(const char *path) {
    if (g_anmVertDump) fclose(g_anmVertDump);
    g_anmVertDump = fopen(path, "w");
    if (!g_anmVertDump) { perror("vert-dump open"); return; }
    fprintf(g_anmVertDump,
            "# tick,chara,inst,vert,joint,wx,wy,wz (GLB frame, meters, post-skin)\n");
    g_anmVertBaseSeen = -1;
}
static void sh1_anm_vert_dump_rows(const AnmChara *c, int instIdx,
                                   const AnmCharaInst *inst) {
    if (!g_anmVertDump) return;
    if (g_anmVertBaseSeen != inst->sceneVertBase) {
        fprintf(g_anmVertDump, "# inst %d sceneVertBase %d (W97 frame-of-ref marker)\n",
                instIdx, inst->sceneVertBase);
        g_anmVertBaseSeen = inst->sceneVertBase;
    }
    for (int v = 0; v < c->vertCount; v++) {
        const float *dst = inst->sceneVerts +
                           (size_t)(inst->sceneVertBase + v) * 8;
        fprintf(g_anmVertDump, "%d,%s,%d,%d,%d,%.6f,%.6f,%.6f\n",
                g_anmTick, c->dumpName, instIdx, v, c->joint[v],
                dst[0], dst[1], dst[2]);
    }
}

int32_t sh1_dms_actor_shift_x(const Sh1DmsPlayer *p);   /* sh1_dms.c */
int32_t sh1_dms_actor_rot_y_add(const Sh1DmsPlayer *p); /* sh1_dms.c */

/* ==================================================================== */
/* W187: THE NPC PER-KEYFRAME ANIMATION SFX GATE — Npc_SfxPlay's runtime  */
/* twin (chara_util.c:466-562), consuming the #896 law table             */
/* (src/sh1_npc_anim_sfx.h, GENERATED by tools/gen_npc_anim_sfx.py).     */
/*                                                                        */
/* THE ENGINE LAW (verbatim, chara_util.c:466-562):                       */
/*   if (chara->model.anim.status == animStatus)                     :468 */
/*       if (chara->model.anim.keyframeIdx >= keyframeIdx)           :470 */
/*           if (!(chara->properties.npc.flags & PlayerFlag_SfxActive)):472 */
/*               switch (sfxId) { the per-map volume arms }     :474-550 */
/*               chara->properties.npc.flags |= PlayerFlag_SfxActive; :552 */
/*               return true;                                        :553 */
/*       else chara->properties.npc.flags &= ~PlayerFlag_SfxActive;  :558 */
/*                                                                        */
/* PlayerFlag_SfxActive = 1 << 13 (include/bodyprog/player/player.h:47).  */
/* The CALL SITE (the NPC's own controller, the per-frame SECOND switch   */
/* over properties.npc.controlState — dahlia.c:354-426) chooses its one   */
/* (keyframeIdx, sfxId) pair per frame through its own if/else arm        */
/* (`keyframeIdx < K` / `mapIdx == X`), both reading the SAME frame's     */
/* keyframeIdx the gate then tests; the branch law is the table's         */
/* branchKind/branchArm/branchArg columns.  The gate runs BEFORE the      */
/* anim advance (the placement inside sh1_chara_tick), so the keyframeIdx */
/* tested is the one the PREVIOUS tick produced — the engine's own        */
/* ControlUpdate-before-AnimUpdate order (dahlia.c:42-44).                */
/*                                                                        */
/* The fire is Sfx_WithFlagsPlay(sfxId, &chara->position, vol, flags) —   */
/* the sh1_audio_sfx_play_at_world twin (the source is the instance's     */
/* CURRENT TRS sample, the listeners the DMS HERO + camera, the same      */
/* sem_sfxpos_fire law, sh1_dms.c:5962-6016).  The volume is the          */
/* per-OVERLAY switch arm (k_npcSfxVol — the compiled arm of the ACTIVE   */
/* overlay, the room GLB's SH1X.env.overlay) with the Q8(0.5f)/None       */
/* default arm (chara_util.c:548-550).                                    */
/* ==================================================================== */
extern int sh1_audio_sfx_play_at_world(int sfxId, int volQ8,
                                       double sx, double sy, double sz,
                                       double px, double py, double pz,
                                       double cx, double cy, double cz,
                                       int flags);
extern int sh1_dms_sfx_listeners(const Sh1DmsPlayer *p,
                                 int32_t playerQ12[3], int32_t camQ12[3]);

#define ANM_NPC_SFX_LATCH (1u << 13)   /* PlayerFlag_SfxActive, player.h:47 */

/* the current overlay's volume arm for sfxId — the compiled switch arm
 * (chara_util.c:474-550), the default arm Q8(0.5f)/SfxFlag_None
 * (:548-550) for an id with no row under this overlay */
static void anm_npc_sfx_vol(int sfxId, const char *overlay,
                            int *volQ8, int *flags) {
    for (int i = 0; i < k_npcSfxVolCount; i++) {
        if (k_npcSfxVol[i].sfxId != sfxId || !k_npcSfxVol[i].maps)
            continue;
        /* the |-joined overlay list of the arm's #if/#elif guards */
        const char *m = k_npcSfxVol[i].maps;
        size_t ol = overlay ? strlen(overlay) : 0;
        if (!ol) continue;
        const char *seg = m;
        while (seg) {
            const char *bar = strchr(seg, '|');
            size_t sl = bar ? (size_t)(bar - seg) : strlen(seg);
            if (sl == ol && strncmp(seg, overlay, sl) == 0) {
                *volQ8 = k_npcSfxVol[i].volQ8;
                *flags = k_npcSfxVol[i].flags;
                return;
            }
            seg = bar ? bar + 1 : NULL;
        }
    }
    *volQ8 = K_NPC_SFX_VOL_DEFAULT_Q8;
    *flags = K_NPC_SFX_VOL_DEFAULT_FLAGS;
}

static void anm_npc_sfx_gate(AnmCharaInst *inst, const Sh1DmsPlayer *cut) {
    const AnmChara *c = inst->c;
    if (!c || !c->hasAnm) return;
    /* the instance's IDENTITY row name — the twin law's key (an
     * EndingDahlia-row instance runs the Dahlia controller exactly as
     * the engine's charaUpdateFuncs[Chara_EndingDahlia] = Dahlia_Update,
     * map7_s03/header.c:147-153) */
    const char *name = sh1_anm_row_name(c, inst->idRow);
    if (!name || !name[0]) return;
    /* the ACTIVE overlay — the volume switch's compile-time arm */
    const char *overlay =
        (g_anmHostScene && g_anmHostScene->sh1x.envOverlay[0])
            ? g_anmHostScene->sh1x.envOverlay : NULL;
    const int kf = (int)inst->lower.anim.keyframeIdx;
    const int status = (int)inst->lower.anim.status;
    for (int t = 0; t < k_npcAnimSfxCount; t++) {
        const Sh1NpcAnimSfxRow *r = &k_npcAnimSfx[t];
        if (strcmp(r->chara, name) != 0) continue;
        if (r->control != inst->npcControlState) continue;
        /* the site's #if overlay guard (NULL = compiles under every).
         * A guarded row with NO known overlay is UNPROVABLE — the engine
         * compiled the site only under its guard list, so the port must
         * NOT fire it on an overlay-less room (the no-false-positives
         * law); skip, never assume. */
        if (r->maps) {
            const char *seg = r->maps;
            int in = 0;
            while (seg && overlay) {
                const char *bar = strchr(seg, '|');
                size_t sl = bar ? (size_t)(bar - seg) : strlen(seg);
                if (sl == strlen(overlay) &&
                    strncmp(seg, overlay, sl) == 0) { in = 1; break; }
                seg = bar ? bar + 1 : NULL;
            }
            if (!in) continue;
        }
        /* the site's own if/else arm — the engine picks its ONE call of
         * the frame by the arm condition on the SAME keyframeIdx/map the
         * gate reads (dahlia.c:368-377, :382-402, :415-425) */
        if (r->branchKind == 1) {          /* `keyframeIdx < branchArg` */
            int arm = kf < r->branchArg ? 0 : 1;
            if (arm != r->branchArm) continue;
        } else if (r->branchKind == 2) {   /* `mapIdx == branchMap` */
            int arm = (overlay && strcmp(overlay, r->branchMap) == 0)
                          ? 0 : 1;
            if (arm != r->branchArm) continue;
        }
        /* THE GATE (chara_util.c:468-561, verbatim structure) */
        if (r->status >= 0 && r->status != status) continue;      /* :468 */
        if (kf >= r->keyframe) {                                  /* :470 */
            if (!(inst->npcFlags & ANM_NPC_SFX_LATCH)) {          /* :472 */
                int volQ8, sfxFlags;
                anm_npc_sfx_vol(r->sfxId, overlay, &volQ8, &sfxFlags);
                int32_t pp[3], cp[3];
                int32_t sx = inst->posQ12[0], sy = inst->posQ12[1],
                        sz = inst->posQ12[2];
                if (!cut || !sh1_dms_sfx_listeners(cut, pp, cp)) {
                    /* no cutscene feed: the source stands in for both
                     * listeners (the attenuation collapses; the engine
                     * always has PLAYER_CHARA() — the free-roam class
                     * never reaches here with a controlState set) */
                    pp[0] = sx; pp[1] = sy; pp[2] = sz;
                    cp[0] = sx; cp[1] = sy; cp[2] = sz;
                }
                sh1_audio_sfx_play_at_world(
                    r->sfxId, volQ8,
                    sx / 4096.0, sy / 4096.0, sz / 4096.0,
                    pp[0] / 4096.0, pp[1] / 4096.0, pp[2] / 4096.0,
                    cp[0] / 4096.0, cp[1] / 4096.0, cp[2] / 4096.0,
                    sfxFlags);
                inst->npcFlags |= ANM_NPC_SFX_LATCH;              /* :552 */
                if (getenv("FOGPOC_STEPTRACE"))
                    printf("[anm-sfx] t%03d %s Npc_SfxPlay: "
                           "Sfx_Unk%d at kf %d (control %d, status %d, "
                           "vol Q8 %d, flags %d) — %s\n",
                           g_anmTick, name, r->sfxId, kf,
                           inst->npcControlState, status, volQ8,
                           sfxFlags, r->cite);
            }
        } else {
            inst->npcFlags &= ~(uint32_t)ANM_NPC_SFX_LATCH;       /* :558 */
        }
        /* the engine calls Npc_SfxPlay at most ONCE per chara per frame
         * (the second switch holds one site per controlState case) */
        return;
    }
}

/* ==================================================================== */
/* W197/FOOTSTEP: THE Npc_FootstepSoundPlay RUNTIME HOOK — the #943      */
/* twin for the footstep family (chara_util.c:425-464, the generated     */
/* law table src/sh1_npc_footstep.h).                                    */
/*                                                                      */
/* THE GATE (verbatim):                                                  */
/*   :430 the status mismatch returns false — NO latch clear (unlike     */
/*        the kf < mark arms, a status change alone never resets a       */
/*        latch; the latches ride the marks only);                        */
/*   :435-447 the kf1 mark FIRST (latch 1<<4);                            */
/*   :449-461 the kf0 mark SECOND (latch 1<<5);                           */
/*   the fire = Sfx_WithPitchPlay(sfxId, &pos, Q8(0.5f), pitch) — the    */
/*   FIXED volume (no per-overlay switch) + the pitch arg.               */
/*                                                                      */
/* THE SITE PICK: the controller's case picks ONE call per frame by its  */
/* own if/elif/else arms on the SAME keyframeIdx the gate reads — the    */
/* table's kfLo/kfHi window models the arm (kf in [kfLo, kfHi), -1       */
/* open).  The rows of a case partition the axis, so at most one row     */
/* matches per frame — the resolver's own law.                           */
/*                                                                      */
/* THE LIVENESS GATE (the no-false-positives law): the row's liveMaps    */
/* carries the overlays whose compiled first-switch arm writes the       */
/* site's status (the port's status comes from k_npcStateMap — the       */
/* SAME first switch's first #if arm, overlay-blind).  A row not live    */
/* under the CURRENT overlay ("NEVER" = engine-dead everywhere) must     */
/* not fire even when the port's overlay-blind status happens to match.  */
/* ==================================================================== */
static int anm_footstep_rng(void) {
    /* the kernel LCG twin (main/rng.c: Rng_Rand32 = seed*1664525+
     * 1013904223; Rng_Rand16 = Rand32>>17).  The engine draws the
     * pitch pair from the GLOBAL stream at the controller's every
     * update — the stream position is session-wide (the whole game's
     * consumption) and unprovable in a cutscene walk; the port draws
     * at the fire from its OWN stream, the documented stand-in (the
     * DRAW LAW — the group ranges — is the exact part; the values are
     * the stand-in's own).  Fixed seed: deterministic per walk. */
    static uint32_t seed = 0x19700001u;
    seed = seed * 1664525u + 1013904223u;
    return (int)(seed >> 17);
}

static void anm_npc_footstep_gate(AnmCharaInst *inst,
                                  const Sh1DmsPlayer *cut) {
    const AnmChara *c = inst->c;
    if (!c || !c->hasAnm) return;
    const char *name = sh1_anm_row_name(c, inst->idRow);
    if (!name || !name[0]) return;
    const char *overlay =
        (g_anmHostScene && g_anmHostScene->sh1x.envOverlay[0])
            ? g_anmHostScene->sh1x.envOverlay : NULL;
    const int kf = (int)inst->lower.anim.keyframeIdx;
    const int status = (int)inst->lower.anim.status;
    for (int t = 0; t < k_npcFootstepCount; t++) {
        const Sh1NpcFootstepRow *r = &k_npcFootstep[t];
        if (strcmp(r->chara, name) != 0) continue;
        if (r->control != inst->npcControlState) continue;
        /* the case's own arm — the engine's ONE pick of the frame */
        if (r->kfLo >= 0 && kf < r->kfLo) continue;
        if (r->kfHi >= 0 && kf >= r->kfHi) continue;
        /* THE LIVENESS GATE — the engine-dead rows never fire (the
         * first switch never writes the site's status under any
         * overlay); a live row fires only under its overlays (the
         * port's status is the state map's overlay-blind first-arm
         * write — the belt-and-suspenders law) */
        if (!overlay || !r->liveMaps) return;   /* unprovable — skip */
        {
            const char *seg = r->liveMaps;
            int in = 0;
            while (seg) {
                const char *bar = strchr(seg, '|');
                size_t sl = bar ? (size_t)(bar - seg) : strlen(seg);
                if (sl == strlen(overlay) &&
                    strncmp(seg, overlay, sl) == 0) { in = 1; break; }
                seg = bar ? bar + 1 : NULL;
            }
            if (!in) return;
        }
        /* THE GATE (chara_util.c:425-464, verbatim structure) */
        if (r->status >= 0 && r->status != status) return;  /* :430 */
        /* the kf1 mark first (the 1<<4 latch) */
        if (kf >= r->kf1) {                                 /* :435 */
            if (!(inst->npcFlags & K_NPC_FOOTSTEP_LATCH1)) { /* :437 */
                /* the fire: the sfx law + the pitch draw */
                int sfxId = r->sfxId;
                if (r->sfxLaw == 2 && r->sfxIdOverlay >= 0 &&
                    overlay && strcmp(overlay, "MAP6_S01") == 0)
                    sfxId = r->sfxIdOverlay;
                int g = r->pitchGroup;
                int lo = r->pitchSel ? K_NPC_FOOTSTEP_P1_LO(g)
                                     : K_NPC_FOOTSTEP_P0_LO(g);
                int hi = r->pitchSel ? K_NPC_FOOTSTEP_P1_HI(g)
                                     : K_NPC_FOOTSTEP_P0_HI(g);
                int pitch = anm_footstep_rng() % (hi - lo + 1) + lo;
                int32_t pp[3], cp[3];
                int32_t sx = inst->posQ12[0], sy = inst->posQ12[1],
                        sz = inst->posQ12[2];
                if (!cut || !sh1_dms_sfx_listeners(cut, pp, cp)) {
                    pp[0] = sx; pp[1] = sy; pp[2] = sz;
                    cp[0] = sx; cp[1] = sy; cp[2] = sz;
                }
                sh1_audio_sfx_pitch_play_at_world(
                    sfxId, K_NPC_FOOTSTEP_VOL_Q8,
                    sx / 4096.0, sy / 4096.0, sz / 4096.0,
                    pp[0] / 4096.0, pp[1] / 4096.0, pp[2] / 4096.0,
                    cp[0] / 4096.0, cp[1] / 4096.0, cp[2] / 4096.0,
                    pitch);
                inst->npcFlags |= K_NPC_FOOTSTEP_LATCH1;    /* :440 */
                if (getenv("FOGPOC_STEPTRACE"))
                    printf("[anm-footstep] t%03d %s Npc_FootstepSoundPlay: "
                           "sfx %d at kf %d (control %d, status %d, vol Q8 "
                           "%d, pitch %d in [%d..%d], latch 1<<4) — %s\n",
                           g_anmTick, name, sfxId, kf,
                           inst->npcControlState, status,
                           K_NPC_FOOTSTEP_VOL_Q8, pitch, lo, hi, r->cite);
                return;                                     /* :441 */
            }
        } else {
            inst->npcFlags &= ~(uint32_t)K_NPC_FOOTSTEP_LATCH1;  /* :446 */
        }
        /* the kf0 mark second (the 1<<5 latch) */
        if (kf >= r->kf0) {                                 /* :449 */
            if (!(inst->npcFlags & K_NPC_FOOTSTEP_LATCH0)) { /* :451 */
                int sfxId = r->sfxId;
                if (r->sfxLaw == 2 && r->sfxIdOverlay >= 0 &&
                    overlay && strcmp(overlay, "MAP6_S01") == 0)
                    sfxId = r->sfxIdOverlay;
                int g = r->pitchGroup;
                int lo = r->pitchSel ? K_NPC_FOOTSTEP_P1_LO(g)
                                     : K_NPC_FOOTSTEP_P0_LO(g);
                int hi = r->pitchSel ? K_NPC_FOOTSTEP_P1_HI(g)
                                     : K_NPC_FOOTSTEP_P0_HI(g);
                int pitch = anm_footstep_rng() % (hi - lo + 1) + lo;
                int32_t pp[3], cp[3];
                int32_t sx = inst->posQ12[0], sy = inst->posQ12[1],
                        sz = inst->posQ12[2];
                if (!cut || !sh1_dms_sfx_listeners(cut, pp, cp)) {
                    pp[0] = sx; pp[1] = sy; pp[2] = sz;
                    cp[0] = sx; cp[1] = sy; cp[2] = sz;
                }
                sh1_audio_sfx_pitch_play_at_world(
                    sfxId, K_NPC_FOOTSTEP_VOL_Q8,
                    sx / 4096.0, sy / 4096.0, sz / 4096.0,
                    pp[0] / 4096.0, pp[1] / 4096.0, pp[2] / 4096.0,
                    cp[0] / 4096.0, cp[1] / 4096.0, cp[2] / 4096.0,
                    pitch);
                inst->npcFlags |= K_NPC_FOOTSTEP_LATCH0;    /* :454 */
                if (getenv("FOGPOC_STEPTRACE"))
                    printf("[anm-footstep] t%03d %s Npc_FootstepSoundPlay: "
                           "sfx %d at kf %d (control %d, status %d, vol Q8 "
                           "%d, pitch %d in [%d..%d], latch 1<<5) — %s\n",
                           g_anmTick, name, sfxId, kf,
                           inst->npcControlState, status,
                           K_NPC_FOOTSTEP_VOL_Q8, pitch, lo, hi, r->cite);
                return;                                     /* :455 */
            }
        } else {
            inst->npcFlags &= ~(uint32_t)K_NPC_FOOTSTEP_LATCH0;  /* :460 */
        }
        return;
    }
}

/* ==================================================================== */
/* W206: THE INCUBUS ANIM-SFX GATE — func_800DEE90's runtime twin        */
/* (incubus.c:945-967), consuming the generated tables                   */
/* (src/sh1_incubus_anim_sfx.h, tools/gen_incubus_sfx.py).               */
/*                                                                        */
/* THE ENGINE LAW (verbatim — the ONLY enemy-SFX family that runs in     */
/* BOTH branches of its Update, incubus.c:1048 live AND :1056 frozen):  */
/*   :954 prevSfxIdx = func_800DDBA4(FP_FROM(anim.time, Q12_SHIFT))       */
/*          = D_800EC8FC[anim.time >> 12]   — read BEFORE the playback    */
/*                                            advance (:954)             */
/*   :955-958 if (anim.status != ANIM_STATUS(IncubusAnim_Still, false))   */
/*              playbackFunc(&incubus->model, anmHdr, boneCoords, ...)    */
/*   :960 sfxIdx = D_800EC8FC[anim.time >> 12]  — read AFTER the advance  */
/*   :961-964 if (sfxIdx != 13 && sfxIdx != prevSfxIdx)                  */
/*              func_800DDB68(incubus, sfxIdx)                            */
/*   func_800DDB68 (:129-132): Sfx_WithFlagsPlay(D_800EC8C8[idx].id,      */
/*     &incubus->position, D_800EC8C8[idx].volume_2.val16, SfxFlag_None)  */
/*                                                                        */
/* No latch word exists (unlike the Npc_SfxPlay family): the fire IS the */
/* transition detector — the band read before the tick's playback       */
/* advance vs after it; a band crossing fires the NEW band's row ONCE,  */
/* the silent band 13 never fires, and a still anim.time never fires.    */
/* The two reads wrap the playback advance exactly as func_800DEE90     */
/* wraps its own playbackFunc call — the PREV read (this function's     */
/* anm_incubus_sfx_prev) sits BEFORE sh1_chara_tick's playback exec,     */
/* the FIRE (anm_incubus_sfx_fire below) AFTER it.  The controller is    */
/* the Incubus row's own (charaUpdateFuncs[Chara_Incubus] =              */
/* Incubus_Update, map7_s03/header.c:147-153) — LittleIncubus and the   */
/* incubator twins run OTHER controllers with no D_800EC8FC read.       */
/* ==================================================================== */

/* the :954 read — the band at the CURRENT anim keyframe (pre-advance).
 * Returns -1 when the keyframe is past the 340-row table (the engine's
 * own D_800EC8FC[idx] read is unguarded, but BOS.ANM's keyframes span
 * 0..338 — the port's reject-not-crash guard, never taken in practice). */
static int anm_incubus_sfx_prev(const AnmCharaInst *inst) {
    int32_t kf = inst->lower.anim.time >> 12;   /* FP_FROM(_, Q12_SHIFT) */
    if (kf < 0 || kf >= K_INCUBUS_SFX_BANDS_N) return -1;
    return k_incubusSfxBands[kf];
}

/* the :960-964 half — the post-advance read + the transition fire */
static void anm_incubus_sfx_fire(AnmCharaInst *inst, const Sh1DmsPlayer *cut,
                                int prevSfxIdx) {
    if (prevSfxIdx < 0) return;
    int32_t kf = inst->lower.anim.time >> 12;   /* FP_FROM(_, Q12_SHIFT) */
    if (kf < 0 || kf >= K_INCUBUS_SFX_BANDS_N) return;
    int sfxIdx = k_incubusSfxBands[kf];
    if (sfxIdx == K_INCUBUS_SFX_SILENT || sfxIdx == prevSfxIdx)
        return;                                     /* :961 */
    const Sh1IncubusSfxRow *row = &k_incubusSfx[sfxIdx];
    /* func_800DDB68 — Sfx_WithFlagsPlay(id, &pos, vol, SfxFlag_None):
     * the source is the boss's CURRENT TRS sample, the volume the table's
     * own val16 (q23_8), the flags word 0 */
    int32_t pp[3], cp[3];
    int32_t sx = inst->posQ12[0], sy = inst->posQ12[1], sz = inst->posQ12[2];
    if (!cut || !sh1_dms_sfx_listeners(cut, pp, cp)) {
        pp[0] = sx; pp[1] = sy; pp[2] = sz;
        cp[0] = sx; cp[1] = sy; cp[2] = sz;
    }
    sh1_audio_sfx_play_at_world(
        row->id, row->volQ8,
        sx / 4096.0, sy / 4096.0, sz / 4096.0,
        pp[0] / 4096.0, pp[1] / 4096.0, pp[2] / 4096.0,
        cp[0] / 4096.0, cp[1] / 4096.0, cp[2] / 4096.0,
        0);                                          /* SfxFlag_None */
    if (getenv("FOGPOC_STEPTRACE"))
        printf("[anm-incubus] t%03d Incubus func_800DEE90: sfx %d at kf "
               "%d (band %d, prev band %d, vol Q8 %d)\n",
               g_anmTick, row->id, kf, sfxIdx, prevSfxIdx, row->volQ8);
}

/* ==================================================================== */
/* W197: THE PLAYER PER-KEYFRAME ANIMATION SFX GATE — func_80071620's    */
/* runtime twin (player_control.c:817-878), consuming the generated law  */
/* table (src/sh1_player_anim_sfx.h, tools/gen_player_anim_sfx.py).      */
/*                                                                        */
/* THE ENGINE LAW (verbatim, player_control.c:817-878):                   */
/*   if (player->model.anim.status == animStatus)                    :819 */
/*       if (player->model.anim.keyframeIdx >= keyframeIdx)          :824 */
/*           if (!(PLAYER_PROPS().flags & PlayerFlag_SfxActive))     :826 */
/*               switch (sfxId) { the volume arms }            :831-865 */
/*               PLAYER_PROPS().flags |= PlayerFlag_SfxActive;       :867 */
/*               return true;                                        :868 */
/*       else PLAYER_PROPS().flags &= ~PlayerFlag_SfxActive;         :872 */
/*                                                                        */
/* PlayerFlag_SfxActive = 1 << 13 (include/bodyprog/player/player.h:47).  */
/* The CUTSCENE CALLERS are the FROZEN player's own controller — every    */
/* cutscene freezes control at its driver's case 0 (Player_ControlFreeze, */
/* player.c:245-293: g_Player_DisableControl = true, :257), and the       */
/* func_B8 branch of Player_Update (player_control.c:913-915) then runs   */
/* the overlay's sharedFunc_800CDAA8_0_s02 (wired as .func_B8 by every    */
/* map overlay header) EVERY tick (Player_Update itself runs from         */
/* GameState_InGame_Update's common tail, game_sys_states.c:161).  Its    */
/* per-state SFX switch (the SECOND switch, after Collision_SurfaceGet/   */
/* Player_FootstepSfxGet, sharedFunc :1751-1754) calls func_80071620      */
/* once per tick — the case's own if/else ladder picks the one arm — and  */
/* runs BEFORE Player_AnimUpdate (Player_Update:927), so the gate reads   */
/* the keyframeIdx the PREVIOUS tick advanced (the #943 lesson, the       */
/* engine's own ControlUpdate-before-AnimUpdate order).                   */
/*                                                                        */
/* The port's twin order: sh1_cutscene_anim_script_tick (the walk's       */
/* SetState -> p->semPlState + the status write) runs BEFORE              */
/* sh1_chara_tick (sh1_main.c:686-688) — the gate here sits after the     */
/* TRS sample and before anm_player_two_pass, the same slot the NPC gate  */
/* occupies.  The fire is Sfx_WithFlagsPlay(sfxId, &player->position,     */
/* vol, flags) — the sh1_audio_sfx_play_at_world twin (the source is the  */
/* player's CURRENT TRS sample, the listeners the DMS HERO + camera —     */
/* the engine's source IS PLAYER_CHARA().position, so the distance is 0   */
/* and the volume law reduces to the arm's own Q8 value).                 */
/* ==================================================================== */

/* PLAYER_EXTRA().state as the walk sets it (the Sh1DmsPlayer's semPlState
 * twin — sh1_dms.c's sem_player_state/sem_player_freeze_arm_fire) */
extern int sh1_dms_player_state(const Sh1DmsPlayer *p);

#define ANM_PL_SFX_LATCH (1u << 13)   /* PlayerFlag_SfxActive, player.h:47 */

/* func_80071620's own volume switch (player_control.c:831-865): the arm
 * for sfxId, the default arm Q8(0.25)/SfxFlag_NoDistAtten/field_10C=0
 * (:859-864) for an id with no row */
static void anm_player_sfx_vol(int sfxId, int *volQ8, int *flags) {
    for (int i = 0; i < k_playerSfxVolCount; i++)
        if (k_playerSfxVol[i].sfxId == sfxId) {
            *volQ8 = k_playerSfxVol[i].volQ8;
            *flags = k_playerSfxVol[i].flags;
            return;
        }
    *volQ8 = K_PLAYER_SFX_VOL_DEFAULT_Q8;
    *flags = K_PLAYER_SFX_VOL_DEFAULT_FLAGS;
}

static void anm_player_sfx_gate(AnmCharaInst *inst, const Sh1DmsPlayer *cut) {
    if (!cut || !inst->c || !inst->c->isPlayer) return;
    /* PLAYER_EXTRA().state — no cutscene state, no site (the rows are the
     * per-map case labels themselves; a state with no row writes nothing,
     * the engine's own no-case law) */
    const int state = sh1_dms_player_state(cut);
    if (state <= 0) return;
    /* the ACTIVE overlay — the case's own #ifdef HAS_PlayerState guard
     * (the shared function is compiled per map; the port's row set was
     * preprocessed per overlay, so a row match IS the guard's truth) */
    const char *overlay =
        (g_anmHostScene && g_anmHostScene->sh1x.envOverlay[0])
            ? g_anmHostScene->sh1x.envOverlay : NULL;
    if (!overlay) return;
    const int kf = (int)inst->lower.anim.keyframeIdx;
    const int status = (int)inst->lower.anim.status;
    for (int t = 0; t < k_playerAnimSfxCount; t++) {
        const Sh1PlayerAnimSfxRow *r = &k_playerAnimSfx[t];
        if (r->state != state || !overlay || strcmp(r->overlay, overlay))
            continue;
        /* the case's own ladder: the FULL condition path of this arm
         * (the engine calls func_80071620 at most ONCE per tick — the
         * first arm whose path holds is THE call of the tick) */
        int hold = 1;
        for (int k = 0; k < 3 && hold; k++) {
            if (!r->condKind[k]) break;
            int cond;
            if (r->condKind[k] == 1)        /* `kf < base+arg` */
                cond = kf < r->base + r->condArg[k];
            else                            /* `base+arg >= kf` */
                cond = r->base + r->condArg[k] >= kf;
            if (r->condSense[k]) hold = cond;
            else                hold = !cond;
        }
        if (!hold) continue;
        /* the case's ANIM_STATUS_IS_ACTIVE wrap (status & 1, anim.h:66-67):
         * the anim must be in its PLAYBACK phase (the blend's linkStatus
         * landed), not the blend-in */
        if (r->activeGate && !(status & 1)) continue;
        /* THE GATE (player_control.c:819-877, verbatim structure; the
         * sites pass player->model.anim.status as the animStatus arg, so
         * the :819 status test is a tautology at every cutscene site) */
        if (kf >= r->base + r->markOff) {                            /* :824 */
            if (!(inst->plFlags & ANM_PL_SFX_LATCH)) {               /* :826 */
                int volQ8, sfxFlags;
                anm_player_sfx_vol(r->sfxId, &volQ8, &sfxFlags);
                int32_t pp[3], cp[3];
                int32_t sx = inst->posQ12[0], sy = inst->posQ12[1],
                        sz = inst->posQ12[2];
                if (!sh1_dms_sfx_listeners(cut, pp, cp)) {
                    /* no listener feed: the source stands in (the engine
                     * always has PLAYER_CHARA() — and here the source IS
                     * the player, so the distances collapse either way) */
                    pp[0] = sx; pp[1] = sy; pp[2] = sz;
                    cp[0] = sx; cp[1] = sy; cp[2] = sz;
                }
                sh1_audio_sfx_play_at_world(
                    r->sfxId, volQ8,
                    sx / 4096.0, sy / 4096.0, sz / 4096.0,
                    pp[0] / 4096.0, pp[1] / 4096.0, pp[2] / 4096.0,
                    cp[0] / 4096.0, cp[1] / 4096.0, cp[2] / 4096.0,
                    sfxFlags);
                inst->plFlags |= ANM_PL_SFX_LATCH;                   /* :867 */
                if (getenv("FOGPOC_STEPTRACE"))
                    printf("[anm-sfx] t%03d PLAYER func_80071620: "
                           "Sfx_Unk%d at kf %d (state %d, status %d, "
                           "vol Q8 %d, flags %d) — %s\n",
                           g_anmTick, r->sfxId, kf, state, status,
                           volQ8, sfxFlags, r->cite);
            }
        } else {
            inst->plFlags &= ~(uint32_t)ANM_PL_SFX_LATCH;            /* :872 */
        }
        return;   /* the one call of the tick */
    }
}

/* W187-CULL2 (sh1_dms.c :9746): the DMS camera position sample — the
 * driver's vcUserCamTarget feed (map7_s03_3.c:5236-5238), the port's
 * vwGetViewPosition while a cutscene camera runs. */
int sh1_dms_camera_targets(const Sh1DmsPlayer *p, int32_t posQ12[3],
                           int32_t lookQ12[3], int32_t *projOut);
/* W187-CULL2 (sh1_env.c): the live WorldEnv_IsFlashlightAllowed read
 * (-1 = no env ever synced) + the preset-column fallback. */
int sh1_env_live_flashlight_allowed(void);
int sh1_env_preset_flashlight_allowed(int decompIdx);
/* W187-CULL2 (below, post-instance-block): the staged player's CURRENT TRS
 * — the port's PLAYER_CHARA().position read (npc_main.c:237-238) */
int sh1_anm_player_pos(int32_t outPosQ12[3], int32_t outRotQ312[3]);

/* ---- W187-CULL2: THE ENEMY-NPC DISTANCE CULLS (npc_main.c:323-345) --------
 * Game_NpcUpdate runs EVERY in-game tick — cutscene sysStates included —
 * from GameState_InGame_Update's common tail (game_sys_states.c:183), i.e.
 * AFTER the state func's driver rows (:119), AFTER updateWorldObjects'
 * Dms_CharacterTransformGet per-tick TRS (:139) and AFTER vcMoveAndSetCamera
 * (:151) — the cull is the LAST writer of AnimFlag_Visible in the tick, and
 * the draw gate `if (curNpc->model.anim.flags & AnimFlag_Visible)
 * WorldGfx_CharaDraw(...)` (npc_main.c:362-365) reads its verdict. For NPC
 * slots with model.charaId <= CHARA_LAST_ENEMY_ID (Chara_MonsterCybil = 24,
 * chara.h:19; the loop's own Chara_None/Chara_Padlock skip is :256-260 —
 * ids 2..24, exactly the vcam far-watch gate's enemy class):
 *
 *   UNLOAD (npc_main.c:323-332, verbatim):
 *       curDistToNpc = Q12_SQUARE_PRECISE(Q12_TO_Q6(npc.x) - Q12_TO_Q6(
 *           player.x)) + Q12_SQUARE_PRECISE(Q12_TO_Q6(npc.z) - Q12_TO_Q6(
 *           player.z))                    (whole m^2; Q12_TO_Q6 = >>6,
 *           Q12_SQUARE_PRECISE = (s64)x*x>>12 — Q6^2>>12 = m^2 exactly)
 *       if (curDistToNpc > ((!isLowVisInterior && health < Q12(0))
 *                           ? SQUARE(24) : SQUARE(40)))
 *           model.charaId = Chara_None; ... continue;
 *     — the slot leaves Game_NpcUpdate's loop PERMANENTLY (until a
 *       Chara_Spawn / func_800E9444 row refills it): no charaUpdateFunc, no
 *       draw. isLowVisInterior = Interior && (One|TwoActiveChunks)
 *       (:269-275) — the ER endings rooms are ALWAYS low-vis, so their
 *       threshold is SQUARE(40) = 1600 m^2 (40 m) unconditionally. health:
 *       the cutscene spawn func_800E9444 (map7_s03_3.c:8078-8085) bzeros
 *       the s_SubCharacter — health = 0, never < 0 — so the SQUARE(24) arm
 *       (a DEAD enemy culled closer) can never fire for a cutscene actor;
 *       the port has no other health carrier, health := 0 verbatim.
 *
 *   HIDE (npc_main.c:334-344, verbatim):
 *       if ((WorldEnv_IsFlashlightAllowed() && curDistToNpc > SQUARE(15)) ||
 *           (!WorldEnv_IsFlashlightAllowed() &&
 *            Camera_Distance2dGet(&npc->position) > SQUARE(15)))
 *           flags &= ~AnimFlag_Visible;  else  flags |= AnimFlag_Visible;
 *     — square(15) = 225 m^2. The two reference points: the PLAYER when the
 *       flashlight is allowed (WorldEnv_IsFlashlightAllowed = the live
 *       preset's SpecialEnvEventFlags bit 1, effects.h:65-66 — the endings'
 *       {9,9} pair has it SET), else the CAMERA — Camera_Distance2dGet
 *       (npc_main.c:513-523) = Q12_MULT_PRECISE(Q12_TO_Q6(camPos.vx -
 *       pos->vx), ...) + (vz) to vwGetViewPosition (NOTE: subtract-THEN-
 *       shift, the mirror order of the player form). The HIDE clears the
 *       draw flag only — the charaUpdateFunc (the ANM advance) STILL runs
 *       (npc_main.c:356), exactly like the driver's own AnimFlag_Visible
 *       rows (sh1_anm.c's W155 gate note).
 *
 *   THE DRIVER INTERACTION (why the driver's rows do not fight the cull):
 *       the drivers' Model_AnimFlagsSet/Clear(&npc->model, AnimFlag_Visible)
 *       rows are ONE-SHOT case-body writes at steps — they run in the state
 *       func (:119) BEFORE Game_NpcUpdate (:183) in the same tick, so for an
 *       enemy-class slot the per-tick cull ALWAYS has the last word (a row
 *       that clears Visible is re-set the same tick if within 15 m; a row
 *       that sets it is re-cleared if beyond). Cutscene charas (id >= 25 —
 *       SIBYL/DARIA/ARSIA/KAU/MAR/BAR, the endings' Incubator 36) are NOT
 *       subject: their slots skip the whole enemy block, so the driver rows
 *       are their ONLY visibility authority (the port's W155 law, unchanged).
 *
 *   THE LAST CUTSCENES (the defect's stage): the Incubus "BOS" of
 *   LAST3/LAST4 is exactly such an enemy slot — Chara_Incubus = 22
 *   (chara.h:97) <= 24, spawned into NPC_CHARA(2) (map7_s03_3.c:5409
 *   func_800E9260(Chara_Incubus, 1), :5415 func_800E9444(Chara_Incubus,
 *   &NPC_CHARA(2))) and driven per-tick by the DMS "BOS" track
 *   (map7_s03_3.c:5223-5226) — the cull applies to it the whole flight,
 *   hiding it > 15 m from Harry and unloading it > 40 m (the ER room's
 *   low-vis threshold). LAST5's god (Chara_Incubator = 36, :5447/:5453) is
 *   id >= 25 — NOT subject, exactly as on PS1.
 *
 *   PORT MAPPING: the NPC slots are the staged non-player AnmCharaInsts
 *   (the engine's g_SysWork.npcs analog; the player is PLAYER_CHARA(), a
 *   different record — never culled); the identity-row charaId is
 *   sh1_anm_row_chara_id (the W134-A3 row law); the unload is the W159
 *   despawn flag (model.charaId = Chara_None — the anim+draw skip at the
 *   loop top, npc_main.c:256-260's `continue`), undone only by a real
 *       spawn row (the W159 revival, spawn.c:117-121); the hide/show writes
 *   BOTH model halves (the port's one-model/two-half convention,
 *   sh1_anm_npc_set_visible). The camera reference is the DMS camera
 *   sample while a cutscene player is live (vwGetViewPosition during
 *   cutscenes = the vcUserCamTarget feed); with NO cutscene player the
 *   port's tick has no camera at all — the !flashlight branch then leaves
 *   the flags untouched this tick (a no-op, documented: the engine always
 *   has a camera; the port's cut==NULL surfaces are the free-roam debug
 *   views with no engine camera runtime wired into the tick). The
 *   flashlight-allowed read: the LIVE env (sh1_env_live_flashlight_
 *   allowed, bound by the per-frame sh_env_sync_live) with the room GLB's
 *   boot pair (extras SH1X.env presetIdx0) as the pre-first-sync
 *   fallback — the engine reads the map-boot pair the same way until a
 *       driver's WorldEnv_PresetsSet row swaps it. */
/* SQUARE(x) (arithmetic.h:9) — whole m^2 thresholds, verbatim */
#define SH_CULL_SQUARE15 225   /* SQUARE(15) */
#define SH_CULL_SQUARE24 576   /* SQUARE(24) */
#define SH_CULL_SQUARE40 1600  /* SQUARE(40) */

/* the W159 any-despawn latch (its primary definition sits with the W159
 * block below; this early tentative declaration makes it visible to the
 * cull's unload write — C99 6.9.2, one object) */
static int g_anmDespawnAny;

/* the player-distance form (npc_main.c:237-238 + :266-267): shift EACH
 * operand to Q6 first, then subtract, then the precise square (whole m^2) */
static uint32_t sh_cull_player_dist2_m2(const int32_t npcQ12[3],
                                        const int32_t playerQ12[3]) {
    int32_t dx6 = (npcQ12[0] >> 6) - (playerQ12[0] >> 6);  /* Q12_TO_Q6 */
    int32_t dz6 = (npcQ12[2] >> 6) - (playerQ12[2] >> 6);
    int64_t sx = ((int64_t)dx6 * dx6) >> 12;   /* Q12_SQUARE_PRECISE */
    int64_t sz = ((int64_t)dz6 * dz6) >> 12;
    return (uint32_t)(sx + sz);
}

/* the camera-distance form (Camera_Distance2dGet, npc_main.c:513-523):
 * subtract the Q12 positions FIRST, then the single Q12_TO_Q6 shift, then
 * Q12_MULT_PRECISE (whole m^2) — the mirror order of the player form */
static uint32_t sh_cull_camera_dist2_m2(const int32_t npcQ12[3],
                                        const int32_t camQ12[3]) {
    int32_t dx6 = (camQ12[0] - npcQ12[0]) >> 6;
    int32_t dz6 = (camQ12[2] - npcQ12[2]) >> 6;
    int64_t sx = ((int64_t)dx6 * dx6) >> 12;   /* Q12_MULT_PRECISE(d,d) */
    int64_t sz = ((int64_t)dz6 * dz6) >> 12;
    return (uint32_t)(sx + sz);
}

/* returns 1 = the slot was UNLOADED (the caller `continue`s — npc_main.c:
 * 331); 0 = the slot lives on (its Visible flag may have been re-written) */
static int sh_cull_npc_enemy(AnmCharaInst *inst, const Sh1DmsPlayer *cut,
                             const int32_t playerQ12[3],
                             int isLowVisInterior, int flashlightAllowed) {
    /* health: the cutscene spawn's bzero (func_800E9444, map7_s03_3.c:8080)
     * — health = 0, so the SQUARE(24) dead-arm can never fire for a staged
     * cutscene actor (npc_main.c:325 tests health < Q12(0)) */
    const int32_t healthQ12 = 0;
    /* the audit trace (FOGPOC_NPCULL_TRACE): one row per enemy-slot cull
     * consult — the measured d2 (whole m^2) and the verdict, the gate's
     * own evidence surface (the W187-CULL2 discipline) */
    static int s_cullTrace = -1;
    if (s_cullTrace < 0) s_cullTrace = getenv("FOGPOC_NPCULL_TRACE") ? 1 : 0;
    /* UNLOAD — npc_main.c:323-332 verbatim */
    uint32_t curDistToNpc = sh_cull_player_dist2_m2(inst->posQ12, playerQ12);
    if (curDistToNpc >
        (uint32_t)((!isLowVisInterior && healthQ12 < 0)
                       ? SH_CULL_SQUARE24 : SH_CULL_SQUARE40)) {
        inst->despawned = 1;   /* model.charaId = Chara_None (W159 carrier) */
        g_anmDespawnAny = 1;
        printf("[cull] %s d2=%u -> UNLOAD (npc_main.c:323-332)\n",
               inst->c->name, curDistToNpc);
        printf("[anm-chara] %s: UNLOADED by the enemy distance cull "
               "(%u m^2 > %u, npc_main.c:323-332 — model.charaId = "
               "Chara_None; out of Game_NpcUpdate's loop)\n",
               inst->c->name, curDistToNpc,
               (!isLowVisInterior && healthQ12 < 0)
                   ? (uint32_t)SH_CULL_SQUARE24
                   : (uint32_t)SH_CULL_SQUARE40);
        return 1;
    }
    /* HIDE/SHOW — npc_main.c:334-344 verbatim */
    if (flashlightAllowed) {
        /* the player branch: no camera needed */
        if (curDistToNpc > (uint32_t)SH_CULL_SQUARE15) {
            inst->lower.flags &= ~(uint32_t)AnmFlag_Visible;
            inst->upper.flags &= ~(uint32_t)AnmFlag_Visible;
            if (s_cullTrace)
                printf("[cull] %s d2=%u -> HIDE (player branch, "
                       "npc_main.c:335/:338)\n", inst->c->name, curDistToNpc);
        } else {
            inst->lower.flags |= AnmFlag_Visible;
            inst->upper.flags |= AnmFlag_Visible;
            if (s_cullTrace)
                printf("[cull] %s d2=%u -> SHOW (player branch, "
                       "npc_main.c:335/:343)\n", inst->c->name, curDistToNpc);
        }
    } else if (cut && cut->dms.buf) {
        /* the camera branch — Camera_Distance2dGet to vwGetViewPosition
         * (the DMS camera while a cutscene runs). Without a live cutscene
         * player the port's tick has no camera reference: leave the flags
         * as they stand this tick (the documented no-op of the free-roam
         * debug surfaces — see the law note above). */
        int32_t camPos[3], camLook[3], camProj = 0;
        if (sh1_dms_camera_targets(cut, camPos, camLook, &camProj)) {
            uint32_t camD2 = sh_cull_camera_dist2_m2(inst->posQ12, camPos);
            if (camD2 > (uint32_t)SH_CULL_SQUARE15) {
                inst->lower.flags &= ~(uint32_t)AnmFlag_Visible;
                inst->upper.flags &= ~(uint32_t)AnmFlag_Visible;
                if (s_cullTrace)
                    printf("[cull] %s cam_d2=%u -> HIDE (camera branch, "
                           "npc_main.c:336/:338)\n",
                           inst->c->name, camD2);
            } else {
                inst->lower.flags |= AnmFlag_Visible;
                inst->upper.flags |= AnmFlag_Visible;
                if (s_cullTrace)
                    printf("[cull] %s cam_d2=%u -> SHOW (camera branch, "
                           "npc_main.c:336/:343)\n",
                           inst->c->name, camD2);
            }
        }
    }
    return 0;
}

/* ==================================================================== */
/* W206 — THE CONTROL-STATE AUTO-ADVANCE ROWS (the fc48 family, anim      */
/* audit #3/#4): the engine controllers' own control-state advances,      */
/* driven by the live anim keyframe. Verbatim rows:                        */
/*   lisa.c:158-161 — LisaControl_7: `if (lisa->model.anim.keyframeIdx == */
/*   72) { lisaProps.controlState = LisaControl_20; lisa->model.stateStep */
/*   = 0; }` (LisaAnim_4 PlayOnce 59..72, the lisa.h:73 row).             */
/* The puppet-nurse twin is the INIT family (puppet_nurse.c:113-142, the  */
/* ANM_SPAWN_SEEDS rows — the spawn seed at kf 459), not a kf advance.    */
/* ==================================================================== */
#include "sh1_npc_state_map.h"
static const struct { const char *chara; int fromCtl, atKf, toCtl; }
ANM_NPC_AUTOADV[] = {
    { "Lisa", 7, 72, 20 },  /* lisa.c:158-161 (map3_s04_2.c:335 fires 7) */
};

/* W206: the new control state's one-shot anim write — the stateStep==0
 * gate the engine re-arms at the advance (lisa.c:161), resolved through
 * the state map's own seed/seedFrom (the fc48 split). */
void sh1_anm_npc_state_apply(const char *charaName, int controlState) {
    for (int t = 0; t < K_NPC_STATE_MAP_N; t++)
        if (!strcmp(k_npcStateMap[t].chara, charaName) &&
            k_npcStateMap[t].control == controlState) {
            sh1_anm_npc_set_status_seed(charaName,
                                        k_npcStateMap[t].status,
                                        k_npcStateMap[t].seedFrom);
            return;
        }
}

/* W206: THE NPC ANIM LOCK/UNLOCK — Chara_AnimLock/Unlock (chara_util.c:
 * 72-85: `flags &= ~AnimFlag_Unlocked` / `|= AnimFlag_Unlocked`). The
 * effect is Anim_TimestepGet's zero (anim.c:22-28) — the POSE FREEZE
 * (time stops; the bones keep updating at the frozen frame — the draw
 * gate anim.c:267/332/387/451 passes on Visible). The corpus rows:
 * map4_s04_2.c:498/:503 (HSPTL5, Lisa), map6_s04_2.c:2263/:2268 (the
 * func_800E2950 driver — not in the port corpus), map7_s03_3.c:5753/:5761
 * (the LAST12 prelude, EndingCybil), map4_s01_2.c:969/:974/:1019/:1029
 * (AQRM fn1, Cybil — the W212 rows), map3_s00_2.c:177/:182 (HP1F03,
 * Kaufmann — the W212 rows). */
void sh1_anm_npc_set_unlock(const char *charaName, int set) {
    if (!charaName || !charaName[0]) return;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) {
        LOG_DBG("[anm-chara] %s: Chara_Anim%s — no staged instance\n",
               charaName, set ? "Unlock" : "Lock");
        return;
    }
    int written = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        if (g_anmInsts[k].c != c || g_anmInsts[k].idRow != row) continue;
        if (set)
            g_anmInsts[k].lower.flags |= AnmFlag_Unlocked;
        else
            g_anmInsts[k].lower.flags &= ~(uint32_t)AnmFlag_Unlocked;
        written++;
    }
    if (written && sh1_dms_step_trace())
        printf("[cutscene] %s: Chara_Anim%s — AnimFlag_Unlocked %s "
               "(the timestep 0 pose freeze, anim.c:22-28)\n",
               charaName, set ? "Unlock" : "Lock",
               set ? "set" : "cleared");
}

static void sh1_chara_tick(double dt, const Sh1DmsPlayer *cut) {
    if (g_anmInstCount == 0) return;
    if (getenv("FOGPOC_NPCULL_TRACE"))
        printf("[cull] tick: insts=%d cut=%s\n", g_anmInstCount,
               cut ? "live" : "null");
    /* V54: the engine's own dt law (game_main.c:287-292) — vCount =
     * MIN(GsGetVcount(), H_BLANKS_PER_FRAME_MIN 1052), then
     * g_DeltaTime = Q12_MULT(vCount, H_BLANKS_Q12_TO_SEC_SCALE 1063).
     * The SAME chain the W103-C vcam path runs (vcam_set_step_dt,
     * sh1_vcam.c:287-291 — the engine has ONE g_DeltaTime for both the
     * camera and Anim_TimestepGet, anim.c:25). The old direct
     * (int32_t)(dt*4096.0) form matched this only ON the deterministic
     * tick grid (1/30 -> vCount 526 -> 136 both; 1/60 -> 68); a live
     * variable step above 1/15 s read UNCAPPED (dt 0.1 -> 409 vs the
     * engine's hard 273 ceiling) and off-grid steps drifted a Q12 LSB.
     * B2-F14: the old `> 0 && < 1` guard on an int32 could never fire
     * (dt*4096 is 0 or >= 1 whenever dt > 0); removed */
    int32_t dtQ12 = 0;
    if (dt > 0.0) {
        int32_t vCount = (int32_t)(dt * 15780.0 + 0.5);   /* H_BLANKS_PER_SECOND */
        if (vCount > 1052) vCount = 1052;                 /* H_BLANKS_PER_FRAME_MIN */
        dtQ12 = (int32_t)((uint32_t)vCount * 1063u) >> 12; /* Q12_MULT(_, 1063) */
    }
    /* W187-CULL2: the enemy-cull frame constants (Game_NpcUpdate computes
     * them per NPC slot, but they are tick-static: the player position
     * read npc_main.c:237-238, the map class :269-275, the flashlight
     * gate :335). The player reference: PLAYER_CHARA().position — no
     * staged player instance (free-roam without a Harry chara) means no
     * cull this tick: the engine ALWAYS has a player, so that surface has
     * no engine counterpart to be faithful to. FOGPOC_NPCULL=0 is the A/B
     * evidence toggle (the FOGPOC_NPCLEAR discipline): set BEFORE the
     * first tick, it disables the whole cull so the pre-fix render (the
     * always-drawn Incubus) is one env var away. */
    static int s_npcCullEnabled = -1;
    if (s_npcCullEnabled < 0) {
        /* default ON (the engine law); the EXPLICIT value "0" disables */
        const char *e = getenv("FOGPOC_NPCULL");
        s_npcCullEnabled = (e && e[0] == '0' && !e[1]) ? 0 : 1;
    }
    int32_t cullPlayerQ12[3] = { 0, 0, 0 };
    /* W218: THE PLAYER TRS PRE-PASS — the engine's own frame order. The
     * driver's DMS actor feed (Dms_CharacterTransformGet into
     * PLAYER_CHARA().position) runs inside updateWorldObjects
     * (game_sys_states.c:136), BEFORE Player_Update (:161) and
     * Game_NpcUpdate (:183) — so the engine's cull ALWAYS sees the
     * CURRENT frame's HERO position. The port's old snapshot read the
     * player instance's posQ12 BEFORE this tick's DMS feed (the first
     * tick after the arm: still the boot (0,0,0) — the MonsterIncubator
     * measured d2=29334 m^2 against the ORIGIN while the real HERO-MAR
     * distance is 5.3 m, UNLOADED on tick 1, and despawned is permanent:
     * the god was dead for the whole LAST5 finale). The pre-pass feeds
     * the player instance's TRS FIRST (the same read the loop's own feed
     * does for it — idempotent when the loop feeds it again), so the
     * cull consults the same fresh position the engine does. */
    if (s_npcCullEnabled && cut) {
        for (int i = 0; i < g_anmInstCount; i++) {
            AnmCharaInst *pi = &g_anmInsts[i];
            if (!pi->c || !pi->c->isPlayer || pi->despawned) continue;
            if (pi->dmsIdx < 0) break;
            int32_t pos[3], rot[3];
            dms_character_transform_get_by_idx(pos, rot, pi->dmsIdx,
                                               cut->timerQ12, &cut->dms);
            if (cut->timerQ12 >= 0)
            for (int k = 0; k < 3; k++) {
                pi->posQ12[k] = pos[k];
                pi->rotQ312[k] = rot[k];
            }
            pi->posQ12[0] += sh1_dms_actor_shift_x(cut);
            pi->rotQ312[1] = (pi->rotQ312[1] +
                               sh1_dms_actor_rot_y_add(cut)) & 0xFFF;
            break;
        }
    }
    int haveCullPlayer = s_npcCullEnabled &&
                         sh1_anm_player_pos(cullPlayerQ12, NULL);
    int cullLowVisInterior = 0;
    int cullFlashlightAllowed = -1;
    if (haveCullPlayer) {
        /* isLowVisInterior (npc_main.c:269-275): MapFlag_Interior &&
         * (MapFlag_OneActiveChunk | MapFlag_TwoActiveChunks) — the room
         * GLB's mapLink carries the same MAP_INFOS facts (the W181-S5
         * interior-multi test, sh1_water.c:2694-2700) */
        if (g_anmHostScene) {
            const Sh1xMapLink *ml = &g_anmHostScene->sh1x.mapLink;
            cullLowVisInterior =
                !ml->isExterior &&
                (ml->activeChunks == 1 || ml->activeChunks == 2);
        }
        /* WorldEnv_IsFlashlightAllowed (effects.h:65-66): the LIVE env's
         * current preset bit; before any env sync, the room GLB's boot
         * pair (extras SH1X.env presetIdx0 — the engine's WorldEnv_
         * MapPresetSet map-default, effects.c:220-267). -1 (no env data
         * at all) reads as NOT allowed — the camera-reference branch,
         * which needs a cutscene camera (the documented no-op when none
         * is live). */
        cullFlashlightAllowed = sh1_env_live_flashlight_allowed();
        if (cullFlashlightAllowed < 0 && g_anmHostScene &&
            g_anmHostScene->sh1x.hasEnv)
            cullFlashlightAllowed =
                sh1_env_preset_flashlight_allowed(
                    g_anmHostScene->sh1x.envIdx0);
    }
    for (int i = 0; i < g_anmInstCount; i++) {
        AnmCharaInst *inst = &g_anmInsts[i];
        AnmChara *c = inst->c;
        /* W159: charaId == Chara_None — Game_NpcUpdate's own skip
         * (npc_main.c:256-260 `continue;`): the despawned NPC runs NO
         * charaUpdateFunc, so its ANM does not advance and its DMS
         * transform is not re-read. The actor freezes where the clear
         * left it and stops drawing (sh1_render.c's item gate). */
        if (inst->despawned) continue;
        /* 1. the actor TRS: the DMS timeline per tick (the drivers'
         * Dms_CharacterTransformGet, map0_s00_2.c:229) */
        if (cut && inst->dmsIdx >= 0) {
            int32_t pos[3], rot[3];
            dms_character_transform_get_by_idx(pos, rot, inst->dmsIdx,
                                               cut->timerQ12, &cut->dms);
            /* W137: every driver reads its actors inside `if
             * (g_Cutscene_Timer >= Q12(0.0f))` (map0_s00_2.c:226-229):
             * while the timer is NO_VALUE — the off-window, and after the
             * END — the actor stays where the last read left it. The
             * negative timer sampled the FIRST frame instead, so the
             * actors jumped back to their opening marks at the END. */
            if (cut->timerQ12 >= 0)
            for (int k = 0; k < 3; k++) {
                inst->posQ12[k] = pos[k];
                inst->rotQ312[k] = rot[k];
            }
            /* W137: UFO3's world shift — PLAYER_CHARA().position.vx -=
             * Q12(20.0f) right after the HERO read (map5_s01.c:1044), the
             * actor half of the shift the camera targets carry (:1048-
             * 1049). 0 in every other cutscene and while the timer is
             * negative. */
            if (c->isPlayer) {
                inst->posQ12[0] += sh1_dms_actor_shift_x(cut);
                /* W167 (HALLWAY audit): the hero-rotation offset on
                 * the FRESH sample (PLAYER_CHARA().rotation.vy +=
                 * Q12_ANGLE(16.88f) inside the feed,
                 * map7_s02_2.c:2255; LOOKAR twin map6_s04_2.c:3404):
                 * the sample was just overwritten above, so the
                 * offset never accumulates; the Q3.12 angle wraps
                 * mod 4096 exactly as the engine's q3_12 does. */
                inst->rotQ312[1] =
                    (inst->rotQ312[1] + sh1_dms_actor_rot_y_add(cut))
                    & 0xFFF;
            }
        } else if (inst->hasSpawn) {
            /* the charaSpawn fallback: position + the q0_8 heading
             * (npc_main.c:147-151); rotY Q8 -> Q12 = <<4 (Q8_TO_Q12) */
            inst->posQ12[0] = (int32_t)(inst->spawnX * 4096.0f);
            inst->posQ12[1] = (int32_t)(inst->spawnFloorY * 4096.0f);
            inst->posQ12[2] = (int32_t)(inst->spawnZ * 4096.0f);
            inst->rotQ312[0] = 0;
            inst->rotQ312[1] = (int32_t)(inst->spawnRotDeg * (4096.0f / 360.0f));
            inst->rotQ312[2] = 0;
        }
        /* W187-CULL2: 1b. the enemy-NPC distance culls — Game_NpcUpdate's
         * own per-slot block (npc_main.c:263-345), placed exactly where the
         * engine has it: AFTER the TRS sample (updateWorldObjects,
         * game_sys_states.c:139) and BEFORE the charaUpdateFunc/ANM
         * advance (:356) — an UNLOADED slot `continue`s past the anim and
         * the draw this very tick (npc_main.c:331), a HIDDEN one keeps
         * animating and skips only WorldGfx_CharaDraw (:362-365). The
         * enemy class: model.charaId in 2..24 (<= CHARA_LAST_ENEMY_ID
         * with the :256-260 None/Padlock skip; the player is PLAYER_CHARA
         * (), never an NPC record) — the identity ROW's id (W134-A3), so
         * an alias row (the endings' SBL2/KAU2 staged identities) keeps
         * its own class exactly like the engine's model.charaId. */
        if (haveCullPlayer && !c->isPlayer) {
            int cullId = sh1_anm_row_chara_id(c, inst->idRow);
            if (cullId >= 2 && cullId <= 24) {
                if (sh_cull_npc_enemy(inst, cut, cullPlayerQ12,
                                      cullLowVisInterior,
                                      cullFlashlightAllowed))
                    continue;   /* npc_main.c:331 — the unloaded slot */
            }
        }
        /* 1b. W187: THE NPC PER-KEYFRAME ANIMATION SFX GATE — the engine's
         * ControlUpdate BEFORE the AnimUpdate (Dahlia_Update's own order,
         * dahlia.c:42-44: Dahlia_ControlUpdate [the Npc_SfxPlay gate] ->
         * Dahlia_MovementUpdate -> Dahlia_AnimUpdate [the keyframe
         * advance]); Game_NpcUpdate runs it inside the same frame after
         * the driver's updateWorldObjects write (game_sys_states.c:139
         * -> :183).  The gate therefore reads the PREVIOUS tick's
         * keyframeIdx and THIS tick's TRS sample — the placement here,
         * after the actor TRS read (1) and before the playback (2), is
         * that exact order. */
        if (!c->isPlayer) {
            anm_npc_sfx_gate(inst, cut);
            /* W197/FOOTSTEP: the Npc_FootstepSoundPlay twin — the SAME
             * per-frame slot (the controller's second switch holds the
             * footstep family's own case arms; a case can carry BOTH
             * families' calls — cybil.c:403-404), so the gate runs
             * right after the SfxPlay twin with the same tick's kf. */
            anm_npc_footstep_gate(inst, cut);
            /* W206: THE CONTROL-STATE AUTO-ADVANCE — the engine's
             * controller reads the anim keyframe EVERY tick (the control
             * switch runs before the AnimUpdate, lisa.c:34-36 — the
             * PREVIOUS tick's kf, the same slot the SFX gates read) and
             * advances the controlState: LisaControl_7's
             * `if (lisa->model.anim.keyframeIdx == 72) { controlState =
             * LisaControl_20; stateStep = 0; }` (lisa.c:158-161 —
             * LisaAnim_4's PlayOnce end kf 72, the lisa.h:73 row). The
             * port has no per-tick controller switch, so the rows fire
             * here; the engine's stateStep=0 re-arm is the immediate
             * one-shot anim write of the NEW state (sh1_anm_npc_state_
             * apply, the state-map row's own seed/seedFrom law — for 20
             * that is the status-only lisa.c:144 form). */
            if (inst->npcControlState > 0) {
                for (int t = 0; t < (int)(sizeof(ANM_NPC_AUTOADV) /
                                         sizeof(ANM_NPC_AUTOADV[0])); t++) {
                    if (inst->npcControlState != ANM_NPC_AUTOADV[t].fromCtl)
                        continue;
                    if (strcmp(c->name, ANM_NPC_AUTOADV[t].chara) != 0)
                        continue;
                    if (inst->lower.anim.keyframeIdx != ANM_NPC_AUTOADV[t].atKf)
                        continue;
                    sh1_anm_npc_set_control_state(
                        ANM_NPC_AUTOADV[t].chara, ANM_NPC_AUTOADV[t].toCtl);
                    sh1_anm_npc_state_apply(ANM_NPC_AUTOADV[t].chara,
                                            ANM_NPC_AUTOADV[t].toCtl);
                    break;
                }
            }
        }
        /* 1b-W197: THE PLAYER PER-KEYFRAME ANIMATION SFX GATE — the frozen
         * player's func_B8 (sharedFunc_800CDAA8_0_s02) runs its per-state
         * SFX switch in the SAME slot the NPC controller runs Npc_SfxPlay:
         * after the TRS sample, BEFORE the AnimUpdate (Player_Update:915
         * func_B8 -> :927 Player_AnimUpdate) — the gate reads the PREVIOUS
         * tick's keyframeIdx (the #943 lesson's player twin). */
        else
            anm_player_sfx_gate(inst, cut);
        /* 1c. W206: THE INCUBUS ANIM-SFX PREV READ — func_800DEE90's :954
         * half (incubus.c): the D_800EC8FC band at the anim keyframe BEFORE
         * this tick's playback advance.  The engine's Incubus_Update wraps
         * its own playbackFunc inside func_800DEE90 between the two band
         * reads (:954 prev, :960 cur) — the fire half (2b below) completes
         * the same wrap around sh1_chara_tick's playback exec.  The
         * controller is the Incubus row's own (charaUpdateFuncs
         * [Chara_Incubus] = Incubus_Update, map7_s03/header.c:147-153);
         * the gate runs in BOTH engine branches (:1048 live, :1056
         * frozen) — the port's tick runs the playback at dt=0 too. */
        int incPrevIdx = -1;
        if (!c->isPlayer) {
            const char *rowNm = sh1_anm_row_name(c, inst->idRow);
            /* W207's liveness gate (credited from the #1071 variant):
             * the tables are the MAP7_S03 OVERLAY's own .data — an
             * Incubus-named row booted under a different overlay's
             * compile would read a table the engine never loads there;
             * no overlay known -> run (the row identity + the finale's
             * own charaId binding still gate; the weather family's
             * binding law, sh1_rain.c). */
            int incOvOk = !(g_anmHostScene &&
                           g_anmHostScene->sh1x.envOverlay[0]) ||
                          !strcmp(g_anmHostScene->sh1x.envOverlay,
                                  "MAP7_S03");
            if (rowNm && strcmp(rowNm, "Incubus") == 0 && incOvOk)
                incPrevIdx = anm_incubus_sfx_prev(inst);
        }
        /* 2. the ANM playback (Anim_CharaUpdate per tick — the anim runs
         * even at dt=0, the engine's own Creeper_Update discipline:
         * control at g_DeltaTime!=0, the anim ALWAYS, creeper.c:24-31) */
        /* W134-A3: the instance's CURRENT ANM set — the per-instance
         * "current set" pointer (the CHARA_FILE_INFOS[.animFileIdx]
         * indirection; -1 = the host's primary parse, k = the k'th
         * alias set: the SBL2 row static, a swapped SBL_LAST...) */
        const Sh1Anm *aF = sh1_anm_set_anm(c, inst->anmSet);
        if (c->hasAnm) {
            if (c->isPlayer && c->lowerStatus >= 0) {
                anm_player_two_pass(&c->anm, inst->bones,
                                    &inst->lower, &inst->upper, dtQ12);
            } else {
                /* the identity row's table (the primary's npcAnimInfos or
                 * the alias row's own name-keyed table) — RC-5's "resolve
                 * ANY registered table" */
                const AnmInfo *infos;
                int cnt;
                if (inst->idRow >= 0) {
                    infos = c->aliasRows[inst->idRow].infos;
                    cnt   = c->aliasRows[inst->idRow].infoCount;
                } else {
                    infos = c->npcAnimInfos;
                    cnt   = c->npcAnimCount;
                }
                /* W118-P1a: the DMS-driven NPC anim — the chara's OWN
                 * s_AnimInfo table resolves the instance's anim.status
                 * (Anim_InfoGet, anim.c:181-203: the status INDEXES the
                 * table; the /false blend rows read the live pose — the
                 * driver's SetState write is Model_AnimStatusSet's
                 * status-only, model.h:144-151). The engine's NPC is a
                 * single model — no upper/lower two-pass (that split is
                 * the player's own, player_control.c:1248-1262). */
                if (infos && cnt > 0) {
                    if (getenv("FOGPOC_ANM_TRACE")) {
                        /* W134-A3: the trace names the CURRENT set's file
                         * when the instance rides an alias/LAST set (the
                         * driver wiring's own decode proof) */
                        char setBuf[44]; setBuf[0] = 0;
                        if (inst->anmSet >= 0 &&
                            inst->anmSet < c->aliasSetCount)
                            snprintf(setBuf, sizeof(setBuf), " anmFile=%s",
                                     c->aliasSets[inst->anmSet].file);
                        fprintf(stderr, "[anm-trace] t%03d NPC %s st=%d "
                                "time=%7.3f kf=%4d a=%4d%s\n",
                                g_anmTick,
                                sh1_anm_row_name(c, inst->idRow),
                                inst->lower.anim.status,
                                inst->lower.anim.time / 4096.0,
                                inst->lower.anim.keyframeIdx,
                                inst->lower.anim.alpha, setBuf);
                    }
                    if ((int)inst->lower.anim.status >= cnt) {
                        /* the terminator-row guard (the W113 class): a
                         * status past the chara's table skips loudly,
                         * never an OOB row read */
                        static int s_npcWarned = 0;
                        if (!s_npcWarned) {
                            s_npcWarned = 1;
                            LOG_WARN("[anm] NPC %s: status %d past "
                                    "the chara's anim-info table (%d rows) "
                                    "— skipped\n",
                                    sh1_anm_row_name(c, inst->idRow),
                                    inst->lower.anim.status, cnt);
                        }
                    } else {
                        anm_playback_exec(&inst->lower, aF, inst->bones,
                                          &infos[inst->lower.anim.status],
                                          dtQ12);
                    }
                } else if (inst->idRow >= 0) {
                    /* RC-5: an ALIAS row with no own registered table NEVER
                     * falls back to the host's synthetic default PlayLoop —
                     * that IS the owner's "the models play their default
                     * animations in sequence" bug class; the row stays at
                     * its bind pose (the loud note rides the SetState
                     * write, sh1_anm_npc_set_status) */
                } else if (c->kfStart >= 0) {
                    /* the synthetic NPC range (NOT engine data — the NPC
                     * status tables live in the unreconstructed map
                     * overlays (CREEPER_ANIM_INFOS etc. are extern-only);
                     * the PoC drives the same verbatim PlayLoop over a
                     * raw range) */
                    anm_playback_exec(&inst->lower, aF, inst->bones,
                                      &c->kfInfo, dtQ12);
                }
            }
        }
        /* 2b. W206: THE INCUBUS ANIM-SFX FIRE — func_800DEE90's :960-964
         * half: the post-advance band read + `if (sfxIdx != 13 && sfxIdx
         * != prevSfxIdx) func_800DDB68(incubus, sfxIdx)` — the
         * Sfx_WithFlagsPlay fire at the boss's position with the table's
         * own id/volume (anm_incubus_sfx_fire, the func_800DDB68 twin). */
        if (incPrevIdx >= 0)
            anm_incubus_sfx_fire(inst, cut, incPrevIdx);
        /* 3. the skinned write */
        anm_inst_skin_write(inst);
        /* 3b. W97: the post-skin world-vertex audit rows */
        sh1_anm_vert_dump_rows(c, i, inst);
        /* 4. the audit row (the LOCAL bone coords, Q8 t + Q12 m) — through
         * the instance's CURRENT set's own parse (W134-A3) */
        if (c->hasAnm)
            anm_chara_dump_row(aF, sh1_anm_row_name(c, inst->idRow),
                               i, inst->bones);
    }
    g_anmTick++;
}

/* ==================================================================== */
/* W103 — the camera-runtime reads over the live instances                */
/* (the vcam's nearest-enemy scan + the head-bone laws, sh1_vcam.c)       */
/* ==================================================================== */

/* the live chara instance census — the positions + charaIds the camera's
 * vcSetNearestEnemyDataInVC_WORK port scans. The engine scans the NPC array
 * (g_SysWork.npcs — s_SubCharacter records with model.charaId, position,
 * health, deathTimer, flags, vc_main.c:900-948); the PoC's instances are
 * the staged chara GLBs (the charaSpawns + the DMS auto-actors), all
 * "alive" (no health/deathTimer/flag state exists to gate them). The
 * positions are the CURRENT tick's TRS (the chara tick that composes them
 * runs inside playback_step, before the vcam tick in the same iteration —
 * the engine's camera also reads the current frame's NPC positions:
 * updateWorldObjects at game_sys_states.c:139 precedes vcMoveAndSetCamera
 * at :151).
 *
 * Fills at most maxOut entries {posQ12 (engine frame, Q19.12), charaId}
 * and returns the live instance count. The PLAYER instance is EXCLUDED
 * (v50 G-F1): the engine's scan walks ONLY g_SysWork.npcs
 * (NPC_COUNT_MAX 6 — the player is not an NPC record; Harry is
 * PLAYER_CHARA(), a different array) and gates charaId 2..24, so the
 * engine can never watch the player as an "enemy"; staging Harry next
 * to the camera must not put him in the scan either (the pre-fix form
 * pulled the far-watch target to Harry himself: enemy=on dist=1.000). */
int sh1_chara_inst_list(int maxOut, int32_t posQ12[][3], int *charaIds) {
    int n = 0;
    for (int i = 0; i < g_anmInstCount && n < maxOut; i++) {
        const AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || inst->c->isPlayer) continue;
        for (int k = 0; k < 3; k++) posQ12[n][k] = inst->posQ12[k];
        /* W134-A3: the IDENTITY row's charaId (an Ending*-row instance is
         * its own e_CharaId — the engine's model.charaId is the row, and
         * the vcam's 2..24 enemy gate excludes the 27+ Ending* rows
         * exactly like the engine's own scan) */
        charaIds[n] = sh1_anm_row_chara_id(inst->c, inst->idRow);
        n++;
    }
    return n;
}

/* the PLAYER instance's composed bone-b world — the engine's
 * g_SysWork.playerBoneCoords[HarryBone_Head].workm analog (bone 2,
 * harry.h:83): the world rotation R (Q12, row-major 3x3) + the world
 * translation t (Q8 meters), ENGINE frame (y-down). Returns 1 when a
 * player instance has composed worlds (the first player inst; the
 * engine's playerBoneCoords are likewise singular), else 0 (no player
 * chara / no skin write yet — the caller falls back to its documented
 * approximation). boneIdx 0 = the actor root, 1 = torso, 2 = the head. */
int sh1_anm_player_bone_world(int boneIdx, int32_t outR[9], int32_t outT[3]) {
    if (boneIdx < 0 || boneIdx >= ANM_MAX_BONES) return 0;
    for (int i = 0; i < g_anmInstCount; i++) {
        AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        if (boneIdx >= inst->worldCount) return 0;
        memcpy(outR, inst->worldR[boneIdx], sizeof(inst->worldR[boneIdx]));
        memcpy(outT, inst->worldT[boneIdx], sizeof(inst->worldT[boneIdx]));
        return 1;
    }
    return 0;
}

/* the player instance's packed LOWER anim status (ANIM_STATUS(animIdx,
 * isActive), anim.h:50-51 — the HARRY_BASE_ANIM_INFOS row index) — the
 * value the engine passes vcMixSelfViewEffectToWatchTgtPos as
 * PLAYER_CHARA().model.anim.status (vc_main.c:1410). Returns 0 when no
 * player instance exists (outLower untouched). */
int sh1_anm_player_anim_status(int *outLower) {
    for (int i = 0; i < g_anmInstCount; i++) {
        const AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        if (outLower) *outLower = inst->lower.anim.status;
        return 1;
    }
    return 0;
}

/* W181-S5 (the interior chunk admission): the PLAYER instance's CURRENT
 * TRS — the port's PLAYER_CHARA().position / .rotation reads of
 * WorldGfx_CloseRangeChunksInit (world/draw.c:327-342 pos, :386-391 the
 * fog-off projPos). The engine updates the chara world before the chunk
 * init every tick (Game_NpcUpdate game_sys_states.c:183 ->
 * WorldGfx_CloseRangeChunksInit :185), and this runtime's sh1_chara_tick
 * writes the DMS sample into posQ12/rotQ312 on the same per-tick cadence
 * (the dump path's dump_cs_tick pair; the live loop's playback_step pair)
 * — the CURRENT tick's sample is the live engine value. outRotQ312[1] is
 * the model yaw the fog-off law feeds Math_Sin/Math_Cos (a Q3.12 brad
 * angle, wrap-safe inside the LUT accessors). Returns 1 + fills both when
 * a player instance exists (the Harry chara GLB staged — the cutscene
 * HERO), else 0 (free-roam: no player chara is staged at all, and the
 * caller keeps its legacy camera point, byte-identical to the pre-W181
 * render). */
int sh1_anm_player_pos(int32_t outPosQ12[3], int32_t outRotQ312[3]) {
    for (int i = 0; i < g_anmInstCount; i++) {
        const AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        if (outPosQ12) memcpy(outPosQ12, inst->posQ12, sizeof(inst->posQ12));
        if (outRotQ312) memcpy(outRotQ312, inst->rotQ312, sizeof(inst->rotQ312));
        return 1;
    }
    return 0;
}

/* ==================================================================== */
/* the boot API (sh1_main.c)                                              */
/* ==================================================================== */

/* load one chara: parse the skin, open the ANM, merge the GLB into the
 * scene N times (one merge per instance) and bind the vertex slices. */
static void sh1_chara_shutdown(void);   /* defined at the TU tail */
static int sh1_chara_add(const char *glbPath, const char *anmPath,
                         Scene *dst, int instances) {
    g_anmHostScene = dst;
    if (g_anmCharaCount >= ANM_MAX_CHARAS) {
        LOG_ERR("chara: cap %d reached\n", ANM_MAX_CHARAS);
        return -1;
    }
    if (g_anmCharaCount == 0 && g_anmInstCount == 0)
        atexit(sh1_chara_shutdown);   /* the ANM/skin buffer cleanup */
    AnmChara *c = &g_anmCharas[g_anmCharaCount];
    memset(c, 0, sizeof(*c));
    /* W134-A3: the primary row's animFileIdx cell — -1 = its own parse
     * (memset's 0 would read aliasSets[0]) */
    c->curSet = -1;
    /* W179: the registered-model transparency state — -1 = never
     * touched (memset's 0 would read TransparentSet(false)) */
    c->transpState = -1;
    c->abrOverride = -1;
    Glb g;
    if (!glb_open(&g, glbPath)) {
        LOG_ERR("cannot open chara GLB %s\n", glbPath);
        return -1;
    }
    if (!sh1anm_skin_parse(&g, c, glbPath)) {
        glb_close(&g);
        return -1;
    }
    glb_close(&g);
    /* the ANM resolution, the W110 precedence: (1) the explicit path
     * ("" = the bind pose through the GLB's own skeleton), (2) THE GLB'S
     * OWN EMBEDDED anmRaw (extras.chara.anm.anmRaw — the byte-exact
     * ANIM/<animFile> payload, decoded at the skin parse; the owner's
     * embed law: "add ALL animations to the character GLBs so that they
     * can be easily read on the spot with only the glb necessary" — the
     * GLB's own embed IS the chara's animation source when present, the
     * engine's own Fs_QueueStartReadAnm payload), (3) the chara's own
     * file from the GLB extras (CHARA_FILE_INFOS' animFile: HB_BASE.ANM
     * for Harry, BLS.ANM for the BloodyLisa - chara_file_infos.c:9/:41)
     * probed against input/ then the GLB's own directory (the legacy
     * fallback for a GLB without the embed).  Absent everywhere = the
     * bind pose (a note, not an error - the chara still renders through
     * its GLB skeleton). */
    char anmPathBuf[1024];
    const char *anmUse = anmPath;
    int usedEmbedded = 0;
    if (!anmUse) {
        anmUse = anmPathBuf;
        anmPathBuf[0] = 0;
        if (c->anmRaw && c->anmRawSize >= 26) {
            /* the GLB-alone law: the embedded raw owns the chara here */
            usedEmbedded = 1;
            snprintf(anmPathBuf, sizeof(anmPathBuf),
                     "%s (the GLB's own anmRaw extras, %zu B)",
                     c->anmFile[0] ? c->anmFile : "ANM", c->anmRawSize);
        }
        if (!usedEmbedded && c->anmFile[0]) {
            char dir[512];
            snprintf(dir, sizeof(dir), "%s", glbPath);
            char *slash = strrchr(dir, '/');
            /* V51 B-F4: the W108 both-separator companion */
#ifdef _WIN32
            { char *bs = strrchr(dir, '\\'); if (bs && (!slash || bs > slash)) slash = bs; }
#endif
            if (slash) *slash = 0;
            else snprintf(dir, sizeof(dir), ".");
            const char *cands[3] = { "input/anim", "input", dir };
            for (int pc = 0; pc < 3 && !anmPathBuf[0]; pc++) {
                snprintf(anmPathBuf, sizeof(anmPathBuf), "%s/%s",
                         cands[pc], c->anmFile);
                FILE *f = fopen(anmPathBuf, "rb");
                if (f) fclose(f);
                else anmPathBuf[0] = 0;
            }
        }
        if (!anmPathBuf[0] && !usedEmbedded)
            LOG_DBG("[anm-chara] %s: no %s found (the GLB's anmRaw extras, "
                   "input/, the GLB dir) - rendering the GLB bind pose\n",
                   glbPath, c->anmFile[0] ? c->anmFile : "ANM file");
    }
    if (anmUse && *anmUse) {
        if (usedEmbedded) {
            /* hand the embedded bytes to the SAME parse core (the buffer
             * is owned by AnmChara; the Sh1Anm takes it, the chara's own
             * free path reclaims it once) */
            uint8_t *buf = c->anmRaw;
            c->anmRaw = NULL;
            if (!sh1_anm_load_buf(&c->anm, buf, c->anmRawSize, anmUse)) {
                /* W198-G F2: sh1_anm_load_buf's OWN ownership law freed
                 * `buf` on every reject (its :177/:197/:206/:214/:237
                 * paths) — the old `c->anmRaw = buf` restore re-stored
                 * the FREED pointer into the never-counted slot (the
                 * count happens only at the success tail): a dead store
                 * today (the shutdown loop visits only i <
                 * g_anmCharaCount), a DOUBLE-FREE the moment the slot
                 * ever got counted (the shutdown's free(c->anmRaw) at
                 * :5528). The reject returns with anmRaw NULL — the
                 * freed pointer is never re-stored, nothing dangling is
                 * left in the slot. The same law the alias caller
                 * already spells (:1344-1347): "the parse's own loud
                 * reject freed the buffer — the entry is skipped". */
                return -1;
            }
            c->anmRawSize = 0;
            LOG_DBG("[anm-chara] %s: ANM from the GLB's own anmRaw extras "
                   "(the GLB-alone law — only the GLB is necessary)\n",
                   glbPath);
        } else if (!sh1_anm_load(&c->anm, anmUse)) {
            return -1;
        }
        c->hasAnm = 1;
        if (c->anm.boneCount != c->boneCount) {
            LOG_ERR("chara %s: ANM boneCount %d != GLB joints %d\n",
                    glbPath, c->anm.boneCount, c->boneCount);
            return -1;
        }
    }
    c->isPlayer = (strcmp(c->name, "Harry") == 0);
    /* W113: the engine arms the CURRENT map's anim-info rows at every
     * GameBoot_MapLoad (func_8007E8C0); the PoC's default world is the
     * OPEN map0_s00 — arm it at the first player chara add so the base
     * rows 76+ are live before any cutscene loads a map ANM. */
    if (c->isPlayer && !sh1_anm_map_table_armed_default()) {
        sh1_anm_map_table_arm("HB_M0S00.ANM");
        sh1_anm_map_table_arm_default_set();
    }
    /* -Wrestrict: a same-object src/dst pair (dumpName/name are both
     * AnmChara fields) trips GCC's intra-object analysis; via a local */
    {
        char dumpNameTmp[32];
        snprintf(dumpNameTmp, sizeof(dumpNameTmp), "%s", c->name);
        memcpy(c->dumpName, dumpNameTmp, sizeof(dumpNameTmp));
        /* W130: the staged GLB path — sh1_anm_npc_rebind's slice-load
         * source (the registry entry's own provenance; the re-bind
         * re-merges exactly the GLB the boot staged). */
        snprintf(c->glbPath, sizeof(c->glbPath), "%s", glbPath);
    }
    /* W188: the defaults — Harry STANDS (status 52 = the
     * freeze path's own write: Player_ControlFreeze -> sharedFunc_
     * 800CDAA8_0_s02.h:305-306 Model_AnimStatusSet(HarryAnim_Idle,
     * false) = ANIM_STATUS(26, false) = 52 — the standing
     * blend that lands on the idle loop at kf 503). The OLD default
     * (HA_WalkForward,false = status 4) armed a WALK on every chara
     * add — the engine NEVER sets WalkForward at boot
     * (load_screen.c:84-90 = flags/time only), and on the no-freeze
     * drivers (NURSE2/ENDAA/ENDAB/ENDBA/ENDBB/ENDC, whose
     * first PLAYER SetState comes at step 1+, AQSH1's at step 0)
     * Harry walked in place through the step-0 window — the
     * owner's "HERO animations playing default walking". The NPCs:
     * CREEPER_ANIM_INFOS is extern-only in the decomp (creeper.h:53 —
     * the map overlays are unreconstructed), so the synthetic range is
     * the documented substitution: PlayLoop over [kfStart, kfEnd] at
     * rate kfRate, seeded at kfStart — the ONE recovered engine datum
     * is the Creeper's own spawn entry Chara_AnimSet(creeper,
     * ANIM_STATUS(CreeperAnim_Idle, true), 94) (creeper.c:69, the
     * stateStep-3+ leader form): the Idle anim plays FROM keyframe 94,
     * i.e. kfStart 94 .. the file's keyframeCount-1 (the Idle range's
     * end is not in the rip's data; 30 kf/s = the common Still/Idle
     * rate, HARRY_BASE_ANIM_INFOS rows 1/11-14). V46-F1: the seed is
     * only legal when the file HAS keyframes past it - the engine's
     * own law never drives PlayLoop with start > end (Chara_Load sets
     * NO range at all, spawn.c:13-21 - every range is the chara's own
     * s_AnimInfo table row; the one recovered count-bound is
     * CLAMP(keyframeIdx, 0, keyframeCount-1), dms.c:316), so an ANM
     * shorter than the seed (SRL.ANM, 56 kf) falls back to the
     * count-derived full range 0..keyframeCount-1 instead of the
     * inverted 94..55 (negative duration -> the PlayLoop wrap loops
     * overflow int32 -> garbage kf -> anm_frame_data OOB -> SEGV).
     * Override: --anm-kf. */
    c->lowerStatus = c->isPlayer
        ? ANIM_STATUS(HA_Idle, false) : -1;
    c->upperStatus = c->lowerStatus;
    c->kfStart = -1;
    c->kfEnd = -1;
    c->kfRate = 30;
    c->kfInfo.playbackFunc = anm_play_loop;
    c->kfInfo.status = 0;
    c->kfInfo.hasVariableDuration = 0;
    c->kfInfo.linkStatus = 0;
    c->kfInfo.duration = ANM_Q12(30.0f);
    c->kfInfo.startKeyframeIdx = 0;
    c->kfInfo.endKeyframeIdx = 0;
    /* W118-P1a: the chara's OWN NPC anim-info table (the engine's law —
     * the NPC's anim resolves through the chara's s_AnimInfo table like
     * the player's through HARRY_BASE_ANIM_INFOS; the Creeper-Idle
     * synthetic range is the TABLE-LESS class's documented substitution).
     * A table-armed chara ALSO takes the ENGINE's spawn state (the
     * zeroed model.anim: time 0, keyframeIdx 0, status 0 = the table's
     * own /false entry) — the Creeper seed is the table-less form only. */
    if (c->hasAnm && !c->isPlayer)
        c->npcAnimInfos = sh1_anm_npc_table(c->name, &c->npcAnimCount);
    if (c->hasAnm && !c->isPlayer && c->npcAnimInfos) {
        LOG_DBG("[anm-chara] %s: the chara's own anim-info table armed "
               "(%d statuses — the DMS driver's NPC SetState rows resolve "
               "through it)\n", glbPath, c->npcAnimCount);
        c->kfStart = 0;               /* the engine's zeroed spawn state */
        c->kfEnd = c->anm.keyframeCount - 1;
        c->kfInfo.startKeyframeIdx = 0;
        c->kfInfo.endKeyframeIdx = (int16_t)c->kfEnd;
    } else if (c->hasAnm && !c->isPlayer) {
        c->kfEnd = c->anm.keyframeCount - 1;
        if (c->kfEnd >= 94) {
            c->kfStart = 94;    /* the Creeper Idle seed (creeper.c:69) */
        } else {
            /* shorter than the seed: the count-derived full range (the
             * engine's own kf bound, dms.c:316) - never an inverted
             * start > end range */
            c->kfStart = 0;
            LOG_DBG("[anm-chara] %s: %d kf < the Creeper Idle seed 94 - "
                   "defaulting the NPC range to 0..%d (the ANM's own "
                   "count)\n", glbPath, c->anm.keyframeCount, c->kfEnd);
        }
        c->kfInfo.startKeyframeIdx = (int16_t)c->kfStart;
        c->kfInfo.endKeyframeIdx = (int16_t)c->kfEnd;
    }

    /* the per-instance setup + the merges
     *
     * W99 re-audit F1 (CRITICAL): the cap clamp can yield instances == 0
     * when all ANM_MAX_INSTANCES slots are full (e.g. --chara-count 16
     * then a second --chara, or the spawn census filling 16 then one
     * more auto-actor). The old form continued into the merge/bind code
     * with firstInst == ANM_MAX_INSTANCES — g_anmInsts[16] is one PAST
     * the array, and the sanity reads inst->c from that garbage slot
     * (a wild pointer). Refuse the add BEFORE firstInst is ever used:
     * the engine's own actor slots are structurally bounded the same
     * way, so an exhaustion refusal (not a silent skip, not a wild
     * deref) is the faithful shape. */
    if (instances < 1) instances = 1;
    if (instances > ANM_MAX_INSTANCES - g_anmInstCount)
        instances = ANM_MAX_INSTANCES - g_anmInstCount;
    if (instances < 1) {
        LOG_ERR("chara %s: the %d instance slots are all in use — "
                "refusing the add (the engine's own actor slots are "
                "bounded the same way; drop a --chara-count or a chara)\n",
                glbPath, ANM_MAX_INSTANCES);
        return -1;
    }
    int firstInst = g_anmInstCount;
    for (int i = 0; i < instances; i++) {
        AnmCharaInst *inst = &g_anmInsts[g_anmInstCount++];
        memset(inst, 0, sizeof(*inst));
        inst->c = c;
        /* W134-A3: the primary-row identity + the CURRENT ANM set (the
         * cell read at the load — the static set at boot; memset's 0
         * would read aliasSets[0]) */
        inst->idRow  = -1;
        inst->anmSet = c->curSet;
        inst->lower.anim.status = (uint8_t)(c->lowerStatus >= 0
                                            ? c->lowerStatus : 0);
        inst->upper.anim.status = (uint8_t)(c->upperStatus >= 0
                                            ? c->upperStatus : 0);
        /* AnimFlag_Unlocked|Visible — the chara load sets both
         * (load_screen.c:85's clear is the boot reset; the gameplay
         * state is Player_ControlFreeze's Unlocked|Visible,
         * player_control.c:8108-8109) */
        inst->lower.flags = 3;
        inst->upper.flags = 3;
        inst->lower.isPlayer = c->isPlayer;
        inst->upper.isPlayer = c->isPlayer;
        inst->dmsIdx = -1;
        if (c->hasAnm) {
            anm_bones_init(&c->anm, inst->bones);
            /* the NPC's Chara_AnimSet seed: anim.time = Q12(kfStart),
             * keyframeIdx = kfStart (chara.h:259-268 — the engine's own
             * spawn form; the player keeps time 0: the blend entry picks
             * start = the current keyframe index, Anim_BlendLinear
             * anim.c:356-359) */
            if (!c->isPlayer && c->kfStart >= 0) {
                inst->lower.anim.time = ANM_Q12((float)c->kfStart);
                inst->lower.anim.keyframeIdx = c->kfStart;
            }
        } else {
            anm_bones_init_glb(c, inst->bones);
        }
    }
    /* merge one GLB copy per instance (the LAST merges — the recorded
     * dst->verts pointer must stay valid: every later scene_merge would
     * realloc it, so nothing may merge after the chara adds) */
    for (int i = 0; i < instances; i++) {
        Scene tmp;
        if (!scene_load_glb_q(&tmp, glbPath, 1)) {
            LOG_ERR("chara %s: scene merge failed\n", glbPath);
            return -1;
        }
        int vertBase = dst->vertCount;
        if (!scene_merge(dst, &tmp)) {
            /* W149: the loader now ACCEPTS a nodeful-but-meshless GLB
             * (the empty-cell law) — scene_merge's itemCount<=0 refusal
             * leaves tmp's fields allocated, so free them before the
             * refusal returns (the sh1x_load_neighbors twin of this
             * leak class). */
            scene_free(&tmp);
            LOG_ERR("chara %s: scene merge failed\n", glbPath);
            return -1;
        }
        g_anmInsts[firstInst + i].sceneVertBase = vertBase;
    }
    /* bind the render target AFTER the last merge (per instance: every
     * instance owns its own slice base — a shared per-chara base would
     * collapse all instances onto the last slice).
     * W112 (the AMUSE1 heap-use-after-free): EVERY scene_merge call in
     * this add realloc()s dst->verts (src/sh1_sh1x_ot.c:610) — so a
     * SECOND chara add (the DMS roster's multi-actor auto-bind: the first
     * add's HERO, then the roster chara) moves the buffer under the
     * FIRST add's already-bound instances: their cached sceneVerts
     * points into the freed block and the very next anm_inst_skin_write
     * writes to freed memory (ASan: heap-use-after-free at :1395 via
     * sh1_chara_tick -> playback_step). Rebind EVERY live instance here,
     * not just this add's own: the per-instance slice base
     * (sceneVertBase, recorded pre-merge) is an INDEX into the array —
     * realloc preserves the contents — only the raw pointer goes stale. */
    for (int i = 0; i < g_anmInstCount; i++) {
        g_anmInsts[i].sceneVerts = dst->verts;
    }
    if (getenv("FOGPOC_CHARA_TRACE")) {
        /* V46-F1 (A1-F3): a merged scene with fewer than 8 items made
         * itemCount-8 NEGATIVE — dst->item[negative] read BEFORE the
         * array (ASAN SEGV at the it->name fetch, the old :1424).
         * Clamp the window start at 0 (the last-8 intent unchanged). */
        int traceFirst = dst->itemCount > 8 ? dst->itemCount - 8 : 0;
        for (int i = traceFirst; i < dst->itemCount; i++) {
            DrawItem *it = &dst->item[i];
            /* v46 (A1-F5): the last field prints sizeof(it->model) (the
             * mat4 byte size, a constant 64) — DrawItem has no 'mode'
             * field; the old 'mode %d' label was a leftover. */
            fprintf(stderr, "[chara-item] %d '%s' vbase %d vcount %d ibase %d "
                    "icount %d matIdx %d buffer %d nbMerged %d bb %d "
                    "modelBytes %d\n",
                    i, it->name[0] ? it->name : "?", it->vbase, it->vcount,
                    it->ibase, it->icount, it->matIdx, it->buffer,
                    it->nbMerged, it->isBillboard, (int)sizeof(it->model));
        }
    }
    /* the sanity: the merged slice must match the parsed vertex count */
    if (dst->vertCount - g_anmInsts[firstInst].sceneVertBase <
        g_anmInsts[firstInst].c->vertCount) {
        LOG_ERR("chara %s: merged scene grew by %d verts but the "
                "skin has %d\n", glbPath,
                dst->vertCount - g_anmInsts[firstInst].sceneVertBase,
                g_anmInsts[firstInst].c->vertCount);
        return -1;
    }
    /* the BIND INVARIANT CHECK: the skin write at the bind pose (the
     * anm_bones_init / glb bind locals + the zero actor TRS) must
     * reproduce the GLB's own merged vertices — F1b's contract (IBM ==
     * inverse(bind world); the ANM bind locals == the GLB node TRS).
     * A large deviation means a frame/conjugation bug; it is printed,
     * not fatal (the chara still renders, the audit shows the number). */
    {
        AnmCharaInst *inst = &g_anmInsts[firstInst];
        int n = inst->c->vertCount, base = inst->sceneVertBase;
        float *ref = (float *)malloc((size_t)n * 8 * sizeof(float));
        if (ref) {
            memcpy(ref, dst->verts + (size_t)base * 8,
                   (size_t)n * 8 * sizeof(float));
            /* The bind pose here is the F1B BIND (the GLB's own node
             * skeleton): static bones at translationInitial<<scaleLog2,
             * the animated-translation bones at the KEYFRAME-0 slot data
             * (slot 0 minus rootYOffset), identity rotations - the
             * emitter's documented rest pose (ilm2gltf.py
             * bind_local_translation: anim.c:124-146), which is what the
             * GLB's own vertices + IBM encode. The ENGINE's Anim_BonesInit
             * instead leaves the animated-translation bones at zero (the
             * kf-0 Anim_BonesUpdate writes them), so the check composes
             * the GLB bind, then restores the engine's own init state. */
            anm_bones_init_glb(c, inst->bones);
            anm_inst_skin_write(inst);
            double maxdev = 0.0;
            for (int v = 0; v < n; v++)
                for (int k = 0; k < 3; k++) {
                    double d = fabs((double)ref[v * 8 + k] -
                                    (double)dst->verts[(size_t)(base + v) * 8 + k]);
                    if (d > maxdev) maxdev = d;
                }
            if (sh1_log_verbose())
            printf("[anm-chara] %s: bind invariant max |dev| %.6g m over %d "
                   "verts%s\n", glbPath, maxdev, n,
                   maxdev < 1e-4 ? " (PASS)" : " (CHECK)");
            /* restore the ENGINE's own init state (Anim_BonesInit: the
             * animated-translation bones return to zero until the first
             * Anim_BonesUpdate writes the kf-0 pose; the !hasAnm bind
             * path keeps the GLB skeleton — it IS its render pose) */
            if (c->hasAnm) anm_bones_init(&c->anm, inst->bones);
            free(ref);
        }
    }
    if (sh1_log_verbose())
    LOG_DBG("[anm-chara] %s: %d instance(s) merged at vertex %d (%d verts)\n",
           glbPath, instances, g_anmInsts[firstInst].sceneVertBase, c->vertCount);
    return g_anmCharaCount++;
}

/* the CLI surface */
static void sh1_chara_set_statuses(int lower, int upper) {
    for (int i = 0; i < g_anmCharaCount; i++) {
        if (!g_anmCharas[i].isPlayer) continue;
        g_anmCharas[i].lowerStatus = lower;
        g_anmCharas[i].upperStatus = upper >= 0 ? upper : lower;
        for (int k = 0; k < g_anmInstCount; k++) {
            if (g_anmInsts[k].c != &g_anmCharas[i]) continue;
            g_anmInsts[k].lower.anim.status = (uint8_t)lower;
            g_anmInsts[k].upper.anim.status =
                (uint8_t)(upper >= 0 ? upper : lower);
        }
    }
}

static void sh1_chara_set_kf_range(int start, int end, int rate) {
    for (int i = 0; i < g_anmCharaCount; i++) {
        if (g_anmCharas[i].isPlayer) continue;
        /* B2-F3: clamp the CLI range into the LOADED frame space — the
         * engine's rows are authored in-range; an unclamped --anm-kf END
         * fed anm_frame_data a wild kf (the old form read ~1.1 MB past a
         * 30 KB block). The map block (kf >= mapKfBase) extends the legal
         * upper bound when loaded. */
        Sh1Anm *a = &g_anmCharas[i].anm;
        int maxKf = a->keyframeCount - 1;
        if (a->mapBuf && a->mapKfBase + a->mapKfCount - 1 > maxKf)
            maxKf = a->mapKfBase + a->mapKfCount - 1;
        if (start < 0) start = 0;
        if (end > maxKf) end = maxKf;
        if (end < start) end = start;
        g_anmCharas[i].kfStart = start;
        g_anmCharas[i].kfEnd = end;
        g_anmCharas[i].kfRate = rate;
        g_anmCharas[i].kfInfo.startKeyframeIdx = (int16_t)start;
        g_anmCharas[i].kfInfo.endKeyframeIdx = (int16_t)end;
        g_anmCharas[i].kfInfo.duration = ANM_Q12((float)rate);
        for (int k = 0; k < g_anmInstCount; k++) {
            if (g_anmInsts[k].c != &g_anmCharas[i]) continue;
            /* re-seed the Chara_AnimSet form for the new range (the
             * engine's anim.time = Q12(keyframeIdx), chara.h:259-268) */
            g_anmInsts[k].lower.anim.status = 0;   /* the kfInfo entry */
            g_anmInsts[k].lower.anim.time = ANM_Q12((float)start);
            g_anmInsts[k].lower.anim.keyframeIdx = start;
        }
    }
}

static void sh1_chara_set_standalone_trs(float x, float y, float z,
                                          float rx, float ry, float rz) {
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        inst->hasSpawn = 0;
        inst->dmsIdx = -1;
        inst->posQ12[0] = (int32_t)(x * 4096.0f);
        inst->posQ12[1] = (int32_t)(y * 4096.0f);
        inst->posQ12[2] = (int32_t)(z * 4096.0f);
        inst->rotQ312[0] = (int32_t)(rx * (4096.0f / 360.0f));
        inst->rotQ312[1] = (int32_t)(ry * (4096.0f / 360.0f));
        inst->rotQ312[2] = (int32_t)(rz * (4096.0f / 360.0f));
    }
}

/* a light GLB probe: the chara's e_CharaId from the scene extras (the
 * boot's spawn-census / DMS-pairing pre-checks; the full parse happens in
 * sh1anm_skin_parse) */
static int sh1_chara_probe_id(const char *glbPath) {
    Glb g;
    if (!glb_open(&g, glbPath)) return 0;
    const JValue *sceneDef =
        jat(jarr(g.json, "scenes"), jint(g.json, "scene", 0));
    const char *name =
        jstr(jget(jget(sceneDef, "extras"), "chara"), "name", "?");
    int id = 0;
    for (int i = 0; ANM_CHARA_IDS[i].name; i++)
        if (!strcmp(ANM_CHARA_IDS[i].name, name))
            id = ANM_CHARA_IDS[i].id;
    glb_close(&g);
    return id;
}

/* the room's exec'd spawn census for a charaId (Game_NpcRoomInitSpawn's
 * one-actor-per-live-slot placement — how many instances to merge) */
static int sh1_chara_spawn_census(const Scene *sc, int charaId) {
    const Sh1xMapData *md = &sc->sh1x.mapData;
    if (!md->hasMapData || charaId <= 0) return 0;
    int n = 0;
    for (int s = 0; s < md->nSpawnInst; s++)
        if (md->spawnInst[s].taken && md->spawnInst[s].charaId == charaId)
            n++;
    return n;
}

/* does the DMS name this chara? (the drivers' 4-char name table) */
static int sh1_chara_dms_pairs(const Sh1Dms *dms, const char *glbPath) {
    Glb g;
    if (!glb_open(&g, glbPath)) return 0;
    const JValue *sceneDef =
        jat(jarr(g.json, "scenes"), jint(g.json, "scene", 0));
    const char *name =
        jstr(jget(jget(sceneDef, "extras"), "chara"), "name", "?");
    /* W96: the jstr pointer lives in the GLB's JSON tree — copy BEFORE
     * glb_close frees it (a heap-use-after-free that rode on the freed
     * block staying intact; the map-ANM read shifted the heap and made
     * it crash). */
    char nameBuf[64];
    snprintf(nameBuf, sizeof(nameBuf), "%s", name);
    glb_close(&g);
    for (int a = 0; a < dms->charaCount; a++)
        for (int t = 0; ANM_DMS_NAMES[t].dms; t++)
            if (!strncmp(dms->charas[a].name, ANM_DMS_NAMES[t].dms, 4) &&
                !strcmp(nameBuf, ANM_DMS_NAMES[t].chara))
                return 1;
    return 0;
}

/* the DMS pairing: STRICTLY by the drivers' 4-char name — a chara the
 * cutscene does not name keeps its own placement (the engine's own
 * contract: the drivers call Dms_CharacterTransformGet only for THEIR
 * chara; every other actor keeps its map/anm position — an unnamed
 * entry returning the zero TRS is the Text_Debug_Draw debug state,
 * dms.c:59-74). No blind fallback: pairing e.g. a Creeper to a "HERO"
 * entry would teleport it onto Harry's track. */
void sh1_chara_bind_dms(const Sh1Dms *dms) {
    int paired[ANM_MAX_INSTANCES];
    memset(paired, 0, sizeof(paired));
    /* B4-F5: reset EVERY instance's binding first — a re-arm (browser
     * Enter / Z) after a switch used to keep the PREVIOUS file's
     * dmsIdx on un-paired actors, driving them at the new file's wrong
     * entry (or the zeroed past-the-end row: a garbage TRS teleport).
     * The engine is immune by construction: the drivers query
     * Dms_CharacterTransformGet BY NAME against the CURRENT file. */
    for (int k = 0; k < g_anmInstCount; k++)
        g_anmInsts[k].dmsIdx = -1;
    for (int a = 0; a < dms->charaCount; a++) {
        for (int k = 0; k < g_anmInstCount; k++) {
            if (paired[k] || g_anmInsts[k].c->charaId == 0) continue;
            int hit = 0;
            for (int t = 0; ANM_DMS_NAMES[t].dms && !hit; t++)
                if (!strncmp(dms->charas[a].name, ANM_DMS_NAMES[t].dms, 4) &&
                    !strcmp(g_anmInsts[k].c->name, ANM_DMS_NAMES[t].chara))
                    hit = 1;
            if (!hit) continue;
            g_anmInsts[k].dmsIdx = a;
            paired[k] = 1;
            if (sh1_log_verbose())
            LOG_DBG("[anm-chara] DMS entry '%s' -> chara '%s'\n",
                   dms->charas[a].name, g_anmInsts[k].c->name);
            break;
        }
    }
    /* no DMS record: the room's charaSpawns fallback lives in the boot
     * (sh1_chara_bind_spawns — it needs the Scene's mapData) */
}

/* ==================================================================== */
/* W96 — the cutscene anim-script surface (the ported map drivers'         */
/* Event_CharaAnimCmdExecute(SetState) rows; sh1_dms.c's Sh1DmsDriver)     */
/* ==================================================================== */

/* the headerless map ANM block into the PLAYER chara (HB_M0S00.ANM: the
 * engine's own Fs_QueueStartRead(FILE_ANIM_HB_M0S00_ANM + mapIdx,
 * FS_BUFFER_4), player_control.c:8290-8304 — raw 156-B keyframes, the
 * base file's bone tables apply). Returns 1 = loaded (or already was),
 * 0 = no player chara / unreadable file. */
/* the shared per-chara assignment (the file form and the GLB form both
 * land here — a private copy per player chara, each frees its own).
 * W119: the ENGINE's partial-overwrite law. The old code treated a
 * loaded map block as final ("if (a->mapBuf) continue") — the cutscene
 * map-ANM swap (Fs_QueueStartRead(FILE_ANIM_HBM7_SLS_ANM, FS_BUFFER_4),
 * map7_s01_2.c:235 — NURSE1's Harry set) could never take over: the
 * DEFAULT map ANM kept playing, the owner's reported bug class. The
 * engine reads the new file into the SAME FS_BUFFER_4: only the bytes
 * actually read are overwritten, the TAIL of the previous block
 * REMAINS (the hardware truth — and NURSE1 depends on it
 * deliberately: HBM7_SLS.ANM is 32,768 B = 210 kf (676-885), while
 * states 51/72 resolve to kfs 954-978, which the engine serves from
 * the RETAINED HB_M7S01.ANM bytes still in the buffer past kf 885
 * — only anim 17's 678-732 range is re-authored). The composite
 * below reproduces the buffer byte-for-byte: keep the previous
 * block, overlay the new file's bytes. */
static int sh1_anm_player_map_assign(const uint8_t *src, size_t len,
                                     const char *label, int baseKf) {
    int serviced = 0;
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (!c->name[0] || !c->isPlayer || !c->hasAnm) continue;
        Sh1Anm *a = &c->anm;
        if ((size_t)len < (size_t)a->keyframeDataSize) return 0;
        if (a->mapBuf) {
            /* the re-read: the FS_BUFFER_4 overlay law (see the block
             * comment). prevLen is the previously ASSIGNED length — the
             * retained tail is the old file's own bytes; the composite
             * length is the max of the two, exactly the buffer's live
             * extent. */
            size_t prevLen = (size_t)a->mapKfCount *
                             (size_t)a->keyframeDataSize;
            size_t big = prevLen > len ? prevLen : len;
            uint8_t *own = (uint8_t *)malloc(big);
            if (!own) return 0;
            memcpy(own, a->mapBuf, prevLen);
            memcpy(own, src, len);
            free(a->mapBuf);
            a->mapBuf     = own;
            a->mapSize    = big;
            a->mapKfBase  = baseKf;
            a->mapKfCount = (int32_t)(big / (size_t)a->keyframeDataSize);
            snprintf(a->mapPath, sizeof(a->mapPath), "%s", label);
            serviced = 1;
            if (sh1_log_verbose())
            LOG_DBG("[anm-chara] map ANM %s overlays the block: %d new kf "
                   "+ %d retained (global %d, chara '%s')\n",
                   label, (int)(len / (size_t)a->keyframeDataSize),
                   (int)(prevLen / (size_t)a->keyframeDataSize),
                   a->mapKfBase, c->name);
            continue;
        }
        uint8_t *own = (uint8_t *)malloc(len);
        if (!own) return 0;
        memcpy(own, src, len);
        a->mapBuf     = own;
        a->mapSize    = len;
        a->mapKfBase  = baseKf;
        a->mapKfCount = (int32_t)(len / (size_t)a->keyframeDataSize);
        snprintf(a->mapPath, sizeof(a->mapPath), "%s", label);
        serviced = 1;
        if (sh1_log_verbose())
        LOG_DBG("[anm-chara] map ANM %s: %d kf at global %d (chara '%s')\n",
               label, a->mapKfCount, a->mapKfBase, c->name);
    }
    return serviced;
}

/* W161: the decomp's GameFs_PlayerMapAnimLoad law (player_control.c:
 * 8290-8306, func_8007EB64). The map ANM is re-read into FS_BUFFER_4 when
 * the map CHANGES (g_GameWork.mapAnimIdx != mapIdx) OR UNCONDITIONALLY
 * for the three force-reload maps (HB_M6S04 / HB_M7S01 / HB_M7S02 — the
 * PS1 quirk, the decomp's own `|| mapIdx == (FILE_ANIM_HB_M7S01_ANM -
 * BASE_FILE_IDX)` terms). The SAME map (not a force-reload map) is NOT
 * re-read — the retained buffer tail serves it. The port's file-path
 * loader mirrors this: it tracks the last-loaded map ANM name (the
 * decomp's mapAnimIdx) and re-loads (overlay via sh1_anm_player_map_assign,
 * which keeps the retained tail) only when the name differs OR the name
 * is a force-reload map. The pre-W161 form skipped EVERY re-load once a
 * mapBuf existed, so a cutscene booted on a map whose ANM differed from
 * the previously-loaded one kept the OLD map's keyframe bytes — the
 * player's map-status anims (status >= 76) resolved against the wrong
 * map (NURSE2's HB_M7S01 states 156/157/158 = statuses 112/114/116). */
static char s_mapAnmFile[32];

/* the decomp's force-reload quirk: these three maps are re-read even when
 * mapAnimIdx already matches (player_control.c:8295-8297) */
static int sh1_anm_map_anm_force_reload(const char *name) {
    return !strcasecmp(name, "HB_M6S04.ANM") ||
           !strcasecmp(name, "HB_M7S01.ANM") ||
           !strcasecmp(name, "HB_M7S02.ANM");
}

int sh1_anm_player_map_load(const char *path, int baseKf) {
    /* B2-F4: service EVERY player chara (see sh1_anm_player_map_assign).
     * W113: arms the CURRENT map's anim-info table (the engine's own
     * func_8007E8C0 copy law — the file's own name selects the overlay).
     * W161: the GameFs_PlayerMapAnimLoad map-change re-load law (above). */
    int serviced = 0;
    long len = 0;
    uint8_t *buf = NULL;
    const char *base = strrchr(path, '/');
#ifdef _WIN32
    { const char *bs = strrchr(path, '\\'); if (bs && (!base || bs > base)) base = bs; }
#endif
    const char *fname = base ? base + 1 : path;
    /* the decomp's `mapAnimIdx != mapIdx` test: the SAME map (not a
     * force-reload map) already loaded is NOT re-read */
    int sameMap = s_mapAnmFile[0] && !strcasecmp(s_mapAnmFile, fname) &&
                  !sh1_anm_map_anm_force_reload(fname);
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (!c->name[0] || !c->isPlayer || !c->hasAnm) continue;
        Sh1Anm *a = &c->anm;
        if (a->mapBuf && sameMap) { serviced = 1; continue; }
        if (!buf) {
            buf = (uint8_t *)read_whole_file(path, &len);
            if (!buf || (size_t)len < (size_t)a->keyframeDataSize) {
                LOG_WARN("[anm-chara] map ANM %s not usable\n", path);
                free(buf);
                return 0;
            }
        }
        break;   /* one read services all (the shared assign) */
    }
    if (buf) {
        sh1_anm_map_table_arm(fname);
        serviced = sh1_anm_player_map_assign(buf, (size_t)len, path, baseKf);
        if (serviced)
            snprintf(s_mapAnmFile, sizeof(s_mapAnmFile), "%s", fname);
    }
    free(buf);
    return serviced;
}

/* W113: the GLB-ONLY source — the player's map ANM bytes from the CHARA
 * GLB's own extras.chara.mapAnims[] embed. No file access at all; the
 * owner's law: "the room GLBs and the character GLBs the only file that
 * needs to be produced". Arms the map's anim-info table on success (the
 * same func_8007E8C0 law as the file form).
 * W127: THE GLB-FIRST RESOLUTION ORDER (the owner's #1 law + the
 * runtime's GLB-first law, W114-R2) — when a cutscene driver's mapAnm
 * record fires (HBM7_SLS for NURSE1, map7_s01_2.c:235), the map ANM
 * resolves in THIS order:
 *   (1) HERO.glb's ANIMATIONS[] — the DEDICATED glTF field: the
 *       "<STEM>_st<animIdx>_<playback>" clip set (the parsed keyframes,
 *       the W127 emission). The roster resolves the map ANM's rows and
 *       the driver-fired statuses' clips;
 *   (2) the SAME GLB's extras.chara.mapAnims payload — the byte-exact
 *       keyframe block the runtime's own verbatim int8 decode reads
 *       (anm_frame_data + anm_bones_update, the Anim_BonesUpdate law —
 *       a float32 quaternion round-trip can NOT re-quantize the int8
 *       blocks bit-exactly, so the raw block is the decode source: the
 *       W110-C dual raw+parsed law, the anmRaw precedent's map twin);
 *   (3) the raw disk file — the caller's 3-dir probe (the legacy
 *       fallback for a GLB carrying neither).
 * (1) without (2) (a hand-made GLB) falls through to the disk probe for
 * the block; (2) without (1) is the pre-W127 vintage — the payload
 * serves it, loudly noted. */
int sh1_anm_player_map_load_glb(const char *name, int baseKf) {
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (getenv("FOGPOC_ANM_TRACE"))
            fprintf(stderr, "[anm-trace] glb map probe '%s': chara '%s' "
                    "player=%d hasAnm=%d mapCount=%d mapClips=%d\n",
                    name, c->name, c->isPlayer, c->hasAnm, c->mapCount,
                    c->mapClipN);
        if (!c->name[0] || !c->isPlayer || !c->hasAnm) continue;
        /* (1) the DEDICATED animations[] field — the clip roster for
         * this map ANM (the stem of "HBM7_SLS.ANM" == the roster key) */
        int clips = -1;
        if (name && strlen(name) > 4) {
            char stem[24];
            snprintf(stem, sizeof(stem), "%.*s",
                     (int)(strlen(name) - 4), name);   /* drop ".ANM" */
            for (int s = 0; s < c->mapClipN; s++)
                if (strcasecmp(c->mapClipStem[s], stem) == 0) {
                    clips = s;
                    break;
                }
        }
        /* (2) the raw payload twin */
        int m = -1;
        for (int t = 0; t < c->mapCount; t++)
            if (strcasecmp(c->mapFiles[t], name) == 0) {
                m = t;
                break;
            }
        if (clips >= 0)
            LOG_DBG("[anm-chara] map ANM %s: %d clip(s) in the chara GLB's "
                   "animations[] (the dedicated field — the GLB-first "
                   "resolution; W127)%s\n", name, c->mapClipCount[clips],
                   m >= 0 ? "" : " — NO raw payload in extras.chara."
                   "mapAnims (the disk probe is the decode source)");
        else if (m >= 0)
            LOG_DBG("[anm-chara] map ANM %s: no animations[] clips (the "
                   "pre-W127 GLB vintage) — the extras.chara.mapAnims "
                   "payload serves it\n", name);
        if (m < 0) {
            /* clips without a payload: the roster resolved the rows; the
             * block falls through to the caller's disk probe */
            break;
        }
        if (!sh1_anm_map_table_arm(name)) return 0;
        return sh1_anm_player_map_assign(c->mapBytes[m], c->mapSizes[m],
                                         name, baseKf);
    }
    return 0;
}

/* the weapon block into the PLAYER chara (the FS_BUFFER_12 twin of
 * sh1_anm_player_map_assign): the equipped weapon's file bytes at global
 * kf 568. The assign is a whole-file REPLACE (not the FS_BUFFER_4
 * partial-overwrite composite): the engine re-reads the whole file at
 * every weapon change and no weapon row addresses kfs past its own
 * file's rows (verified per weapon: the axe's rows end at 635 = local
 * 67 of the 68-row HB_WEP1.ANM; the rifle's at 642 = local 74 of 75;
 * every weapon's authored ranges lie inside its own file), so the
 * retained-tail class the W119 map law ports has no weapon consumer. */
static int sh1_anm_player_weapon_assign(const uint8_t *src, size_t len,
                                        const char *label) {
    int serviced = 0;
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (!c->name[0] || !c->isPlayer || !c->hasAnm) continue;
        Sh1Anm *a = &c->anm;
        if ((size_t)len < (size_t)a->keyframeDataSize) return 0;
        uint8_t *own = (uint8_t *)malloc(len);
        if (!own) return 0;
        memcpy(own, src, len);
        free(a->wepBuf);
        a->wepBuf     = own;
        a->wepSize    = len;
        a->wepKfBase  = ANM_WEP_KF_BASE;
        a->wepKfCount = (int32_t)(len / (size_t)a->keyframeDataSize);
        if (a->wepKfCount > ANM_WEP_KF_END - ANM_WEP_KF_BASE)
            a->wepKfCount = ANM_WEP_KF_END - ANM_WEP_KF_BASE;
        snprintf(a->wepPath, sizeof(a->wepPath), "%s", label);
        serviced = 1;
        LOG_DBG("[anm-chara] weapon ANM %s: %d kf at global %d (chara '%s')\n",
               label, a->wepKfCount, a->wepKfBase, c->name);
    }
    return serviced;
}

/* W135-A3: the GameFs_WeaponInfoUpdate twin — arms the equipped weapon's
 * 20 rows (the copy law, sh1_anm_weapon_table_arm) + reads its HB_WEP
 * file into the FS_BUFFER_12 mirror (the wepBuf). The bytes resolve
 * GLB-FIRST like the map twin above (sh1_anm_player_map_load_glb, W127):
 * (1) the chara GLB's own animations[] roster (the weapon clips' proof
 * — the "<STEM>_st<animIdx>_<playback>" names, the W135-A3 factory
 * emission), (2) the SAME GLB's extras.chara.mapAnims raw payload — the
 * byte-exact Fs_QueueStartRead form the verbatim int8 decode reads (the
 * W110-C dual raw+parsed law). The raw payload IS the decode source; a
 * GLB carrying neither falls through to the caller's disk probe (the
 * engine's own CD read). Returns 1 = the weapon armed+loaded, 0 = the
 * loud reject (unknown weapon / no player chara / no payload — never a
 * crash). */
int sh1_anm_player_weapon_load_glb(const char *name) {
    char file[24];
    const AnmWeaponInfoTable *w = sh1_anm_weapon_find(name, file,
                                                     sizeof(file));
    if (!w) {
        LOG_WARN("[anm-chara] weapon '%s': no AttackType registry row "
                "(the GameFs_WeaponInfoUpdate switch, player_control.c:8317-"
                "8406, has no such weapon)\n", name);
        return 0;
    }
    int armed = sh1_anm_weapon_table_arm(w);
    int serviced = 0;
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (getenv("FOGPOC_ANM_TRACE"))
            fprintf(stderr, "[anm-trace] weapon probe '%s' (%s): chara '%s' "
                    "player=%d hasAnm=%d mapCount=%d mapClips=%d\n",
                    w->file, w->attack, c->name, c->isPlayer, c->hasAnm,
                    c->mapCount, c->mapClipN);
        if (!c->name[0] || !c->isPlayer || !c->hasAnm) continue;
        /* (1) the DEDICATED animations[] field — the weapon clip roster
         * (the stem of "HB_WEP4.ANM" == the roster key) */
        char stem[24];
        snprintf(stem, sizeof(stem), "%.*s",
                 (int)(strlen(w->file) - 4), w->file);
        int clips = -1;
        for (int s = 0; s < c->mapClipN; s++)
            if (strcasecmp(c->mapClipStem[s], stem) == 0) {
                clips = s;
                break;
            }
        /* (2) the raw payload twin */
        int m = -1;
        for (int t = 0; t < c->mapCount; t++)
            if (strcasecmp(c->mapFiles[t], w->file) == 0) {
                m = t;
                break;
            }
        if (clips >= 0)
            LOG_DBG("[anm-chara] weapon ANM %s (%s): %d clip(s) in the chara "
                   "GLB's animations[] (the dedicated field — the W135-A3 "
                   "emission)%s\n", w->file, w->attack,
                   c->mapClipCount[clips],
                   m >= 0 ? "" : " — NO raw payload in extras.chara."
                   "mapAnims (the disk probe is the decode source)");
        else if (m >= 0)
            LOG_DBG("[anm-chara] weapon ANM %s (%s): no animations[] clips "
                   "(the pre-W135 GLB vintage) — the extras.chara.mapAnims "
                   "payload serves it\n", w->file, w->attack);
        if (m < 0) {
            /* clips without a payload: the roster resolved the rows; the
             * block falls through to the caller's disk probe */
            break;
        }
        serviced = sh1_anm_player_weapon_assign(c->mapBytes[m],
                                                c->mapSizes[m], w->file);
        if (!serviced) break;
        /* the fired status's clip proof: the current player status (the
         * CLI twin writes it before the loads) — a weapon-region status
         * resolves through the roster exactly like the map twin's
         * driver-row trace (sh1_anm_player_map_clip_served) */
        int cur = -1;
        if (sh1_anm_player_anim_status(&cur) && cur >= 56 && cur < 76)
            sh1_anm_player_map_clip_served(w->file, cur);
        break;   /* one assign services all (the shared region) */
    }
    if (!serviced) {
        LOG_WARN("[anm-chara] weapon ANM %s: no player chara "
                "payload served (the FS_BUFFER_12 assign found no target)\n",
                w->file);
        return 0;
    }
    (void)armed;
    return 1;
}

/* W127: the driver-fired map status's clip — the [anm-chara] trace line
 * (the dedicated-field proof the owner's law asks for). The driver's
 * anim row fired a map-range packed status (>= 76); the row's anim idx
 * is the packed status's own (ANIM_STATUS_IDX_GET, anim.h:58-59 — the
 * armed table's slot 76+i IS the row whose ANIM_STATUS wrote that idx),
 * and the chara GLB's animations[] carries the idx's play-row clip
 * "<STEM>_st<idx>_<playback>". A blend-row fire (the even statuses)
 * carries no own samples (the W113 law — the /false rows read the live
 * pose); the idx's clip is the row the blend links INTO, still resolved
 * and traced. */
void sh1_anm_player_map_clip_served(const char *mapAnmFile, int status) {
    if (!mapAnmFile || !mapAnmFile[0] || status < 0) return;
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (!c->name[0] || !c->isPlayer || !c->hasAnm) continue;
        if (strlen(mapAnmFile) <= 4) return;
        char stem[24];
        snprintf(stem, sizeof(stem), "%.*s",
                 (int)(strlen(mapAnmFile) - 4), mapAnmFile);
        for (int s = 0; s < c->mapClipN; s++) {
            if (strcasecmp(c->mapClipStem[s], stem) != 0) continue;
            int idx = status >> 1;              /* ANIM_STATUS_IDX_GET */
            if (idx < 78 && c->mapClipPB[s][idx]) {
                static const char *pbName[4] = {"", "once", "loop", "blend"};
                LOG_DBG("[anm-chara] %s: status %d (anim %d) served by the "
                       "chara GLB's animations[] clip '%s_st%d_%s' (the "
                       "dedicated field; %s row)\n",
                       mapAnmFile, status, idx, c->mapClipStem[s], idx,
                       pbName[c->mapClipPB[s][idx]],
                       (status & 1) ? "the play" : "the blend's linked play");
            } else {
                LOG_DBG("[anm-chara] %s: status %d (anim %d) has no "
                       "animations[] clip (the row carries no own samples "
                       "— the W113 blend/rate-0 law; the armed C table + "
                       "the raw payload serve it)\n",
                       mapAnmFile, status, idx);
            }
            return;
        }
        return;    /* the first player chara's roster serves all */
    }
}

/* the PLAYER instance status write — the engine's own form (Model_
 * AnimStatusSet, model.h:146-151: the status write ONLY; the blend rows
 * read the live pose (anim.keyframeIdx/alpha) and blend from it, the
 * active loop's own mid-play state is exactly the SetState precondition).
 * Both halves take the status (PLAYER_CHARA() is one model; the upper/
 * lower split is the disabled-mask pass, player_control.c:1248-1262).
 *
 * THE fc48 TIME SEED (func_8007FC48, player_control.c:8852-8886): the
 * map-anim status path writes anim.status = field_38[i].status + 1 AND
 * anim.time = Q12(field_38[i].time) — the row's START keyframe. The
 * PoC's status-only write left anim.time at the PREVIOUS anim's value;
 * Anim_PlayOnce (anim.c:239-263) then clamps a stale time >= the new
 * endKeyframeIdx to the end (a frozen final frame) or, when the stale
 * time is below the new range, starts the new anim at a frame that is
 * not its first. Every fc48 row is odd (the +1 active half) and
 * HARRY_BASE_ANIM_INFOS[status].startKeyframeIdx is exactly
 * field_38[i].time (checked over all 79 fc48 rows in
 * cutscene_anim_status.json), so the seed is the table row's start kf.
 * The even (fb94/direct) statuses never write time in the engine and
 * keep the status-only law. */
void sh1_anm_player_set_status(int packedStatus) {
    if (packedStatus < 0) return;
    int32_t seedTime = 0;
    int haveSeed = 0;
    if (packedStatus >= 76 && (packedStatus & 1) &&
        packedStatus < (int)(sizeof(HARRY_BASE_ANIM_INFOS) /
                            sizeof(HARRY_BASE_ANIM_INFOS[0]))) {
        const AnmInfo *ai = &HARRY_BASE_ANIM_INFOS[packedStatus];
        if (ai->startKeyframeIdx != ANM_NO_VALUE) {
            seedTime = ANM_Q12((float)ai->startKeyframeIdx);
            haveSeed = 1;
        }
    }
    for (int i = 0; i < g_anmInstCount; i++) {
        AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        inst->lower.anim.status = (uint8_t)packedStatus;
        inst->upper.anim.status = (uint8_t)packedStatus;
        if (haveSeed) {
            inst->lower.anim.time = seedTime;
            inst->upper.anim.time = seedTime;
        }
    }
}

/* W155: THE ANIM-FLAG DRAW GATE — Model_AnimFlagsSet/Clear(&<target>.model,
 * AnimFlag_Visible) (model.h:109-118: `model->anim.flags |= setFlags` /
 * `&= ~clearFlags`). AnimFlag_Visible is the chara DRAW gate: the player is
 * drawn only `if (player->model.anim.flags & AnimFlag_Visible)`
 * (game_sys_states.c:173-179 — WorldGfx_CharaDraw(Chara_Harry, ...) plus
 * the combat/attack update) and the NPC only
 * `if (curNpc->model.anim.flags & AnimFlag_Visible)`
 * (npc_main.c:362-365). The cutscene drivers use it to hide a chara for a
 * shot: HALLWAY hides the player at step 1 (map7_s02_2.c:2145) and restores
 * at 4 (:2163) + the default exit (:2233); SIP hides NPC1 at step 26
 * (map6_s01_2.c:405) and restores at 30 (:426), hides the player at 42
 * (:490) and restores at 50 (:525) + the exit (:575).
 * NOTE the anim state machine's own gates (anm_bones_update at 488/518/
 * 548/584, anim.c:267/332/387/451) test `Unlocked || Visible`, so clearing
 * Visible alone does NOT freeze the skeleton — Unlocked keeps the bones
 * updating, exactly as in the engine. Visible gates the DRAW only. */
void sh1_anm_player_set_visible(int set) {
    for (int i = 0; i < g_anmInstCount; i++) {
        AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        if (set) {
            inst->lower.flags |= AnmFlag_Visible;
            inst->upper.flags |= AnmFlag_Visible;
        } else {
            inst->lower.flags &= ~(uint32_t)AnmFlag_Visible;
            inst->upper.flags &= ~(uint32_t)AnmFlag_Visible;
        }
    }
}

void sh1_anm_npc_set_visible(const char *charaName, int set) {
    if (!charaName || !charaName[0]) return;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) {
        printf("[anm-chara] driver AnimFlag_Visible %s -> '%s': no staged "
               "instance (the write has no target)\n",
               set ? "Set" : "Clear", charaName);
        return;
    }
    for (int k = 0; k < g_anmInstCount; k++) {
        if (g_anmInsts[k].c != c) continue;
        if (set) {
            g_anmInsts[k].lower.flags |= AnmFlag_Visible;
            g_anmInsts[k].upper.flags |= AnmFlag_Visible;
        } else {
            g_anmInsts[k].lower.flags &= ~(uint32_t)AnmFlag_Visible;
            g_anmInsts[k].upper.flags &= ~(uint32_t)AnmFlag_Visible;
        }
    }
}

/* the render gate — 1 = the item's owning instance has AnimFlag_Visible
 * cleared, so WorldGfx_CharaDraw is NOT called (game_sys_states.c:173 /
 * npc_main.c:362). Mirrors sh1_anm_item_timer_c6's vbase lookup. */
int sh1_anm_item_hidden(int vbase) {
    for (int k = 0; k < g_anmInstCount; k++) {
        const AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c) continue;
        int base = inst->sceneVertBase;
        int span = inst->c->vertCount;
        if (vbase >= base && vbase < base + span)
            return !(inst->lower.flags & AnmFlag_Visible);
    }
    return 0;
}

/* W137: Player_ControlUnfreeze(true)'s idle pose (player.c:312-319) */
void sh1_anm_player_idle_pose(void) {
    for (int i = 0; i < g_anmInstCount; i++) {
        AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        AnmModel *half[2] = { &inst->lower, &inst->upper };
        for (int k = 0; k < 2; k++) {
            half[k]->anim.status = 53;   /* ANIM_STATUS(HarryAnim_Idle, true) */
            half[k]->anim.keyframeIdx = 503;
            half[k]->anim.time = ANM_Q12(503.0f);
            half[k]->anim.alpha = ANM_Q12(1.0f);
        }
    }
}

int sh1_anm_player_keyframe(void) {
    for (int i = 0; i < g_anmInstCount; i++)
        if (g_anmInsts[i].c && g_anmInsts[i].c->isPlayer)
            return g_anmInsts[i].lower.anim.keyframeIdx;
    return -1;
}

/* W187: the hero's OWN anim clock — the engine's
 * g_Cutscene_Timer = PLAYER_CHARA().model.anim.time -
 * Q12(Player_AnimGetSomething()) (map7_s02_2.c:1489/:1512/:1551/:1561;
 * Player_AnimGetSomething =
 * HARRY_BASE_ANIM_INFOS[PLAYER_CHARA().model.anim.status].
 * startKeyframeIdx, player_control.c:8561-8564): the CURRENT status's
 * own row start is the clock's zero (the anim kf elapsed since the row
 * began — KITCHEN1's DMS timeline is the hero's animation itself).
 * outStatusActiveBit: the LIVE status's ANIM_STATUS active half
 * (`PLAYER_CHARA().model.anim.status & 1`, map7_s02_2.c:1487).
 * Returns 1 when a player instance is staged, 0 otherwise. */
int sh1_anm_player_anim_clock_q12(int32_t *outClockQ12,
                                  int *outStatusActiveBit) {
    for (int i = 0; i < g_anmInstCount; i++) {
        const AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        int st = inst->lower.anim.status;
        int32_t start = 0;
        if (st >= 0 &&
            st < (int)(sizeof(HARRY_BASE_ANIM_INFOS) / sizeof(AnmInfo)))
            start = ANM_Q12((float)HARRY_BASE_ANIM_INFOS[st].startKeyframeIdx);
        if (outClockQ12) *outClockQ12 = inst->lower.anim.time - start;
        if (outStatusActiveBit) *outStatusActiveBit = st & 1;
        return 1;
    }
    return 0;
}

/* W233: THE SYNTHESIZED HERO CLOCK — the no-instance stand-in for the
 * walk's own seeded status. THE ENGINE LAW (map7_s02_2.c:1549-1556,
 * KITCHEN1 case 7): g_Cutscene_Timer = PLAYER_CHARA().model.anim.time -
 * Q12(Player_AnimGetSomething()); the SetState's func_8007FC48 write
 * (player_control.c:8852-8886) seeds anim.time = Q12(startKeyframeIdx)
 * for the status's HARRY_BASE_ANIM_INFOS row (the map tables staged at
 * [76+i] by sh1_anm_map_table_arm), so the clock = the kf elapsed past
 * the row start, advancing anm_timestep_get per tick (sh1_anm.c:328-333
 * — Unlocked: info->duration * dt, the Q12 kf/s rate; KITCHEN1's driver
 * never locks the player — no AnimLock row anywhere in func_800DD2D4).
 * The headless census walk stages NO player instance, so
 * sh1_anm_player_anim_clock_q12 returns 0 and the animTimer consumer
 * took the documented never-stall hold (the 1.0 s nominal) — the cap
 * test NEVER ran and step 7's SD_Call(4731) never fired (the W226
 * census row: 221 ticks, XA 0/0). This seam synthesizes the SAME clock
 * from the walk's own seed: the caller passes the walk's current
 * player status (p->semPlStatus — the k_playerStateMap write class,
 * the fc48 419 row { "KITCHEN1", 0, 144, 107, "HB_M7S02.ANM" }); a
 * status CHANGE re-seeds the clock to 0 (each SetState re-seeds
 * anim.time = Q12(start), player_control.c:8852-8886), and each call
 * advances it by dt * duration (the Unlocked timestep law). Only a
 * MAP-TABLE status (>= 76 — the armed [76+i] class) with a live armed
 * row synthesizes; every other case returns 0 and the caller keeps the
 * never-stall hold exactly as before (the boot's status-52 default and
 * the unseeded walks are untouched). KNOWN SKEW (documented): the
 * accumulator advances on the caller's ticks only (the animTimer rows'
 * own steps — KITCHEN1 4/6/7/8), so the fall-through ticks at the
 * SetState case and the one-tick spawn case 5 (~2-3 ticks ≈ 1 kf of
 * the 96 kf window) lag the engine's continuous anim.time by the same
 * order as the engine's own first-read hold (the W187-T2 semPlNew law:
 * the SetState tick's case-4 read sees the PRE-write status and the
 * timer holds Q12(0) — the port's hold is verbatim). */
int sh1_anm_player_clock_synth_q12(int status, double dt,
                                   int32_t *outClockQ12,
                                   int *outActiveBit) {
    static int s_status = -1;
    static int32_t s_clockQ12 = 0;
    if (status < 76 ||
        status >= (int)(sizeof(HARRY_BASE_ANIM_INFOS) / sizeof(AnmInfo)))
        return 0;
    const AnmInfo *info = &HARRY_BASE_ANIM_INFOS[status];
    if (!info->playbackFunc || info->startKeyframeIdx < 0)
        return 0;   /* no armed map row for this status */
    if (status != s_status) {
        s_status = status;
        s_clockQ12 = 0;   /* the SetState's Q12(start) re-seed */
    }
    /* the Unlocked timestep (anm_timestep_get, sh1_anm.c:328-333):
     * Q12_MULT_PRECISE(info->duration, dtQ12) — dt seconds * the Q12
     * kf/s duration = the Q12 kf advance */
    s_clockQ12 += (int32_t)(dt * (double)info->duration);
    if (outClockQ12) *outClockQ12 = s_clockQ12;
    if (outActiveBit) *outActiveBit = status & 1;
    return 1;
}

/* W190: Player_AnimLock/Unlock (player.c:636-649) via
 * Player_AnimFlagsClear/Set (include/bodyprog/player/player.h:523-538)
 * — the write on BOTH models (chara + extra = the port's lower + upper
 * halves). Locked: Anim_TimestepGet (anim.c:17-29) returns Q12(0) — the
 * anim HOLDS ITS POSE while the bones still update under Visible
 * (anim.c:267/:332/:387/:451); the port's own gates are already
 * VERBATIM (anm_timestep_get + the anm_play_* guards, sh1_anm.c) —
 * this is the missing WRITER the driver rows ride
 * (Event_CharaAnimCmdExecute(CharaAnimCmd_AnimLock/Unlock, &PLAYER_
 * CHARA(), ...), events_util.c:135-155). */
void sh1_anm_player_set_unlocked(int set) {
    for (int i = 0; i < g_anmInstCount; i++) {
        AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        if (set) {
            inst->lower.flags |= AnmFlag_Unlocked;
            inst->upper.flags |= AnmFlag_Unlocked;
        } else {
            inst->lower.flags &= ~AnmFlag_Unlocked;
            inst->upper.flags &= ~AnmFlag_Unlocked;
        }
    }
}

/* W137: PlayerState_Unk134's case (sharedFunc_800CDAA8_0_s02.h, HSPTL5): his
 * animation, once active, keeps the pace of the character he sits with:
 * time = Q12(startKeyframeIdx) + npcs[0].time - Q12(npcStartKf) */
void sh1_anm_player_follow(const char *charaName, int npcStartKf) {
    int row = -1;
    const AnmChara *c = charaName ? sh1_anm_chara_find(charaName, &row) : NULL;
    const AnmCharaInst *npc = NULL;
    for (int i = 0; c && i < g_anmInstCount && !npc; i++)
        if (g_anmInsts[i].c == c && g_anmInsts[i].idRow == row) npc = &g_anmInsts[i];
    if (!npc) return;
    for (int i = 0; i < g_anmInstCount; i++) {
        AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer || !(inst->lower.anim.status & 1)) continue;
        int32_t time = (HARRY_BASE_ANIM_INFOS[inst->lower.anim.status].startKeyframeIdx
                        - npcStartKf) * 4096 + npc->lower.anim.time;
        AnmModel *half[2] = { &inst->lower, &inst->upper };
        for (int k = 0; k < 2; k++) {
            half[k]->anim.time = time;
            half[k]->anim.keyframeIdx = time >> 12;
        }
    }
}

/* W118-P1a: the NPC instance status write — the engine's OWN law
 * (Event_CharaAnimCmdExecute(SetState, &NPC_CHARA(n), state) ->
 * charaAnimStateSet -> the chara's controller -> Model_AnimStatusSet,
 * model.h:144-151: the status write ONLY; the /false blend rows read the
 * live pose and blend from it — the standing anim's mid-play state is
 * exactly the SetState precondition). The PoC keys the write by the
 * chara NAME (the driver's NPC slot is the spawned chara — the row
 * carries the engine's own chara, sh1_dms.c's k_dmsNpcSetStateFiles);
 * the chara's OWN anim-info table resolves it on the next tick (the
 * Anim_InfoGet law). A chara without the table takes only a loud note
 * (the synthetic class keeps its range — the write has nothing to
 * resolve through); a status past the table is refused loudly (the
 * W113 terminator discipline).
 *
 * W134-A3 (RC-2 + RC-5): the name-keyed resolution now covers the ALIAS
 * rows too — a driver SetState naming an alias charaId row
 * (EndingCybil/EndingDahlia/EndingKaufmann/Incubator...) resolves the
 * ROW's OWN anim-info table (the name-keyed lookup: 63/45/34 rows in the
 * generated registry), never the host primary's, and the write targets
 * only that row's instances. THE fc48 TIME SEED (RC-5): every
 * TABLE-RESOLVED write also seeds anim.time = Q12(row kfStart) and
 * anim.keyframeIdx = kfStart — Model_AnimStatusKeyframeSet VERBATIM
 * (model.h:129-136, the macro the recovered NPC controllers call —
 * lisa.c:140/:209/:214 LisaControl 5/17/18; the player twin is the fc48
 * law, player_control.c:8852-8886, ported at
 * sh1_anm_player_set_status:2783). The /false blend rows carry
 * startKeyframeIdx == NO_VALUE — the status-only Model_AnimStatusSet
 * form stands for them (the engine's own two-macro split), the seed
 * fires only where the row resolves a start kf. The seed rides every
 * set path alike — the primary rows, the alias rows, and the swapped
 * *_LAST sets (the row's table family is the same across the swap:
 * A3 Q-2). */
void sh1_anm_npc_set_status_seed(const char *charaName, int packedStatus,
                                  int seedFrom) {
    if (!charaName || !charaName[0] || packedStatus < 0) return;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) {
        /* the engine's own spawn class: the driver's chara was never staged
         * (the auto-actor probe failed) — the loud note, never silence */
        LOG_DBG("[anm-chara] driver SetState -> '%s': no staged instance "
               "(the write has no target)\n", charaName);
        return;
    }
    /* the identity row's own anim-info table (RC-5: resolve ANY
     * registered table — the alias rows' own tables included) */
    const AnmInfo *infos;
    int infoCount;
    if (row >= 0) {
        infos     = c->aliasRows[row].infos;
        infoCount = c->aliasRows[row].infoCount;
    } else {
        infos     = c->npcAnimInfos;
        infoCount = c->npcAnimCount;
    }
    if (!infos || infoCount <= 0) {
        LOG_DBG("[anm-chara] %s: driver SetState -> status %d — the chara "
               "has no own anim-info table (the synthetic range "
               "stands)\n", charaName, packedStatus);
        return;
    }
    if (packedStatus >= infoCount) {
        LOG_WARN("[anm-chara] %s: driver SetState -> status %d "
                "past the chara's anim-info table (%d rows) — "
                "refused\n", charaName, packedStatus, infoCount);
        return;
    }
    /* W206: THE fc48 SEED SPLIT — the seed applies ONLY at the
     * controller's Model_AnimStatusKeyframeSet sites (model.h:129-136:
     * status + anim.time = Q12(animInfos[status + offset].startKeyframeIdx)
     * + anim.keyframeIdx); the plain Model_AnimStatusSet sites (model.h:
     * 144-151) write the status ONLY — the anim continues from the live
     * pose (lisa.c:140 [LisaControl_5, SEEDED] vs lisa.c:144
     * [LisaControl_20, status-only] is THE split; the table's seed/seedFrom
     * columns carry the form — seedFrom -1 = status-only, seedFrom =
     * status + the animInfosOffset of the one offset site cybil.c:154).
     * The old always-seed form mis-seeded every plain-Set control row. */
    const AnmInfo *ai = (seedFrom >= 0 && seedFrom < infoCount)
                        ? &infos[seedFrom] : NULL;
    int32_t seedTime = 0, seedKf = 0;
    int haveSeed = 0;
    if (ai && ai->startKeyframeIdx != ANM_NO_VALUE) {
        seedTime = ANM_Q12((float)ai->startKeyframeIdx);
        seedKf   = ai->startKeyframeIdx;
        haveSeed = 1;
    }
    int written = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        if (g_anmInsts[k].c != c || g_anmInsts[k].idRow != row) continue;
        g_anmInsts[k].lower.anim.status = (uint8_t)packedStatus;
        if (haveSeed) {
            /* model.h:131-132: anim.time = Q12(start kf); keyframeIdx =
             * the same start kf (the engine macro writes all three) */
            g_anmInsts[k].lower.anim.time = seedTime;
            g_anmInsts[k].lower.anim.keyframeIdx = seedKf;
        }
        written++;
    }
    char seedNote[48];
    if (haveSeed)
        snprintf(seedNote, sizeof(seedNote),
                 ", the fc48 time seed kf %d", seedKf);
    else
        seedNote[0] = 0;
    LOG_DBG("[anm-chara] %s: driver SetState -> anim status %d "
           "(%d instance%s%s)\n", charaName, packedStatus,
           written, written == 1 ? "" : "s", seedNote);
}

/* the legacy form — the CHARA:STATUS debug override (sh1_main.c) keeps the
 * row-own seed (the pre-W206 behavior); the sem walk uses the seed variant
 * with the table's seed/seedFrom (the fc48 split). */
void sh1_anm_npc_set_status(const char *charaName, int packedStatus) {
    sh1_anm_npc_set_status_seed(charaName, packedStatus, packedStatus);
}

/* W187 (the #896 table's runtime hook, step 2 of #802): THE CONTROL-STATE
 * WRITE — Chara_AnimStateSet's OWN first half (chara_util.c:58-66):
 *
 *     npc->properties.npc.moveSpeed         = Q12(0.0f);
 *     npc->properties.npc.resetControlState = false;
 *     npc->properties.npc.freeze            = false;
 *     npc->properties.npc.controlState      = controlState;   // :63
 *     npc->model.stateStep                  = 0;
 *
 * The port's SetState rows resolved straight to the anim STATUS through
 * k_npcStateMap, so the controlState the NPC controllers' per-frame SFX
 * switches gate on (e_GeneralProps.controlState — the second switch of
 * e.g. dahlia.c:354) never existed.  This write stages it on the chara's
 * instances; anm_npc_sfx_gate (the sh1_chara_tick hook below) consumes
 * it against k_npcAnimSfx.  Called for EVERY NPC SetState row — the
 * engine writes the word unconditionally, whether or not the controller
 * maps the state to a static anim (the port's no-map row is a print-only
 * for the STATUS half only; the CONTROL half always lands). */
void sh1_anm_npc_set_control_state(const char *charaName, int controlState) {
    if (!charaName || !charaName[0] || controlState < 0) return;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) {
        LOG_DBG("[anm-chara] driver SetState -> '%s': control %d — no "
               "staged instance (the write has no target)\n",
               charaName, controlState);
        return;
    }
    int written = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        if (g_anmInsts[k].c != c || g_anmInsts[k].idRow != row) continue;
        g_anmInsts[k].npcControlState = controlState;
        written++;
    }
    LOG_DBG("[anm-chara] %s: driver SetState -> controlState %d "
           "(%d instance%s)\n", charaName, controlState,
           written, written == 1 ? "" : "s");
}

/* W160-F6: ModelAnim_StatusIncrement(&NPC_CHARA(n).model.anim) — the
 * engine's inline anim->status++ (include/bodyprog/chara/model.h:157-160).
 * It writes ONLY the status: no time or keyframe seed (the fc48 seed of
 * sh1_anm_npc_set_status is NOT applied). The next playback tick reads
 * the new anim-info row, as Anim_InfoGet does (anim.c:192-200). An
 * increment past the chara's own table would read the engine's map
 * table (anim.c:198-199), which the PoC does not model: refused loudly. */
void sh1_anm_npc_status_increment(const char *charaName) {
    if (!charaName || !charaName[0]) return;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) {
        LOG_DBG("[anm-chara] ModelAnim_StatusIncrement %s: no staged instance\n",
               charaName);
        return;
    }
    const AnmInfo *infos;
    int infoCount;
    if (row >= 0) {
        infos     = c->aliasRows[row].infos;
        infoCount = c->aliasRows[row].infoCount;
    } else {
        infos     = c->npcAnimInfos;
        infoCount = c->npcAnimCount;
    }
    int written = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        if (g_anmInsts[k].c != c || g_anmInsts[k].idRow != row) continue;
        int next = (int)g_anmInsts[k].lower.anim.status + 1;
        if (!infos || next >= infoCount) {
            LOG_WARN("[anm-chara] %s: ModelAnim_StatusIncrement -> status %d "
                    "past the chara's anim-info table (%d rows) — refused\n",
                    charaName, next, infoCount);
            continue;
        }
        g_anmInsts[k].lower.anim.status = (uint8_t)next;
        written++;
    }
    LOG_DBG("[anm-chara] %s: ModelAnim_StatusIncrement (%d instance%s)\n",
           charaName, written, written == 1 ? "" : "s");
}

/* W174: ModelAnim_StatusDecrement(&NPC_CHARA(n).model.anim) — the
 * engine's inline anim->status-- (include/bodyprog/chara/model.h:166-169).
 * The decrement twin of the W160-F6 increment above: it writes ONLY the
 * status, no time or keyframe seed. A decrement below 0 would wrap the
 * engine's u8 status and read the map table (anim.c:198-199), which the
 * PoC does not model: refused loudly, the increment's own honesty form.
 * Corpus: exactly one driver site (POOL1 case 12, map5_s02_2.c:606). */
void sh1_anm_npc_status_decrement(const char *charaName) {
    if (!charaName || !charaName[0]) return;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) {
        LOG_DBG("[anm-chara] ModelAnim_StatusDecrement %s: no staged instance\n",
               charaName);
        return;
    }
    const AnmInfo *infos;
    int infoCount;
    if (row >= 0) {
        infos     = c->aliasRows[row].infos;
        infoCount = c->aliasRows[row].infoCount;
    } else {
        infos     = c->npcAnimInfos;
        infoCount = c->npcAnimCount;
    }
    int written = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        if (g_anmInsts[k].c != c || g_anmInsts[k].idRow != row) continue;
        int next = (int)g_anmInsts[k].lower.anim.status - 1;
        if (!infos || next < 0) {
            LOG_WARN("[anm-chara] %s: ModelAnim_StatusDecrement -> status %d "
                    "below the chara's anim-info table (%d rows) — refused\n",
                    charaName, next, infoCount);
            continue;
        }
        g_anmInsts[k].lower.anim.status = (uint8_t)next;
        written++;
    }
    LOG_DBG("[anm-chara] %s: ModelAnim_StatusDecrement (%d instance%s)\n",
           charaName, written, written == 1 ? "" : "s");
}

/* ==================================================================== */
/* W127/F8: the playback-End queries — Player_AnimPlaybackStateGet /    */
/* Chara_AnimPlaybackStateGet's PoC twins. THE LAW (both getters,       */
/* player.c:651-673 + chara_util.c:87-192, VERBATIM):                    */
/*   the chara's CURRENT anim-info row (the anim.status indexes the      */
/*   table) ->                                                      */
/*     PlayOnce     -> End iff keyframeIdx == endKeyframeIdx (the        */
/*                     duration > 0 form) or == startKeyframeIdx        */
/*                     (duration <= 0); else Active                     */
/*     BlendLinear  -> Blend (never End)                               */
/*     otherwise    -> Invalid                                        */
/* Anim_DurationGet (anim.c:213-221): the constant duration, or the     */
/* variable duration when the row flags it. Returns 1 = End, 0 =        */
/* Active, -2 = Blend, -1 = Invalid (no chara / no table / status      */
/* past it) — the e_AnimPlaybackState values (anim.h:20-23).           */
/* ==================================================================== */
static int anm_playback_state_of(const AnmModel *model,
                                  const AnmInfo *infos, int infoCount) {
    if (!model || !infos || infoCount <= 0) return -1;
    if ((int)model->anim.status >= infoCount) return -1;
    const AnmInfo *info = &infos[model->anim.status];
    if (!info->playbackFunc) return -1;
    if (info->playbackFunc == anm_play_once) {
        int32_t dur = info->hasVariableDuration
            ? info->duration : info->duration;   /* the constant twin */
        int32_t kf = model->anim.keyframeIdx;
        if (dur > 0)
            return (kf == info->endKeyframeIdx) ? 1 : 0;
        return (kf == info->startKeyframeIdx) ? 1 : 0;
    }
    if (info->playbackFunc == anm_blend_linear)
        return -2;   /* AnimPlaybackState_Blend (chara_util.c:211-214) */
    return -1;      /* PlayLoop/BlendEaseOut/other -> Invalid
                     * (chara_util.c:214 — the engine never returns Active
                     * for a loop; the old PoC returned 0 here and made an
                     * AwaitAnimEnd wait on a loop that never reaches End) */
}

int sh1_anm_player_playback_end(void) {
    for (int i = 0; i < g_anmInstCount; i++) {
        const AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        return anm_playback_state_of(
            &inst->lower, HARRY_BASE_ANIM_INFOS,
            (int)(sizeof(HARRY_BASE_ANIM_INFOS) / sizeof(AnmInfo)));
    }
    return -1;
}

/* ==================================================================== */
/* W148: THE timer_C6 FADE SURFACE — the SubCharacter's own fade factor  */
/* (chara.h:160 `q3_12 timer_C6`), set per tick by the ending drivers'  */
/* ramp rows (sh1_dms.c's (b1.5) block) and consumed at the item draw   */
/* (sh1_render.c's WorldGfx_CharaDraw dim law, draw.c:1250-1292: the    */
/* chara's lighting dims to (1 - timer) * worldTintColor while timer != 0 */
/* — LAST5 fn1 case 6's NPC4 0.25/s ramp to 1.0 = THE GOD'S BIRTH       */
/* FADE-TO-BLACK, map7_s03_3.c:7147-7150).                              */
/* ==================================================================== */
static int32_t g_anmC6Any;   /* any instance faded — the render fast gate */
/* W159: any instance despawned (charaId == Chara_None) — the render fast
 * gate, the g_anmC6Any pattern (a room with no cutscene clear pays one
 * branch). */
static int     g_anmDespawnAny;

void sh1_anm_npc_timer_c6(const char *charaName, int32_t c6Q12) {
    if (!charaName || !charaName[0]) return;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) return;
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (inst->c != c) continue;      /* every instance of the chara —
                                          * the SubCharacter IS the slot */
        inst->timerC6 = c6Q12;
        if (c6Q12 != 0) g_anmC6Any = 1;
    }
}

void sh1_anm_timer_c6_clear(void) {
    for (int k = 0; k < g_anmInstCount; k++)
        g_anmInsts[k].timerC6 = 0;
    g_anmC6Any = 0;
}

int sh1_anm_timer_c6_active(void) {
    return g_anmC6Any;
}

/* ==================================================================== */
/* W179: THE CHARA-MODEL TRANSPARENCY SURFACE — the registered-model     */
/* flag of WorldGfx_CharaModelTransparentSet (draw.c:1034-1070: every   */
/* prim's isTransparent bit via Lm_TransparentPrimSet, materials.c:18-  */
/* 37, + the all-256-entry CLUT STP rewrite `data[i] |= 1 << 15`) and   */
/* the ONE WorldGfx_CharaModelMaterialSet ABR switch (draw.c:1072-1079, */
/* the tpage bits 5-6 repack, materials.c:153-157). The carriers are    */
/* the AnmChara REGISTRY ENTRIES (the port's registeredCharaModels     */
/* twin — every instance of the chara renders through it, the engine    */
/* keys the model at draw.c:1043); the renderer's item lookup walks the */
/* instances' vertex slices exactly like the timerC6 surface above.     */
/* ==================================================================== */
static int g_anmTranspAny;   /* any entry flagged — the render fast gate */

void sh1_anm_chara_transparent_set(const char *charaName, int state) {
    if (!charaName || !charaName[0]) return;
    AnmChara *c = sh1_anm_chara_find(charaName, NULL);
    if (!c) return;
    c->transpState = state ? 1 : 0;
    if (state) g_anmTranspAny = 1;
}

void sh1_anm_chara_blend_mode_set(const char *charaName, int abr) {
    if (!charaName || !charaName[0]) return;
    AnmChara *c = sh1_anm_chara_find(charaName, NULL);
    if (!c) return;
    c->abrOverride = abr & 3;
    /* the override only ever rides a TransparentSet(true) target (the
     * one call site fires right after :6761's true) — the render path
     * consumes it only for a transparent entry, but arm the fast gate
     * so the lookup is never skipped while an override is live */
    if (c->transpState <= 0) c->transpState = 1;
    g_anmTranspAny = 1;
}

void sh1_anm_transparent_clear(void) {
    for (int i = 0; i < g_anmCharaCount; i++) {
        g_anmCharas[i].transpState = -1;
        g_anmCharas[i].abrOverride = -1;
    }
    g_anmTranspAny = 0;
}

int sh1_anm_transparent_active(void) {
    return g_anmTranspAny;
}

/* the registered-model transparency state owning a Scene item — the
 * chara's render slice ([inst->sceneVertBase, +inst->c->vertCount)).
 * Returns the entry's transpState (-1 = no TransparentSet call: the
 * file-shipped material class stands; 0 = false; 1 = true). */
int sh1_anm_item_transparent(int vbase) {
    if (!g_anmTranspAny) return -1;
    for (int k = 0; k < g_anmInstCount; k++) {
        const AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c) continue;
        int base = inst->sceneVertBase;
        int span = inst->c->vertCount;
        if (vbase >= base && vbase < base + span)
            return inst->c->transpState;
    }
    return -1;
}

/* the MaterialSet ABR override owning a Scene item (-1 = none — the
 * chara's own CHARA_FILE_INFOS blend mode, the GLB's sh1xBlendMode
 * extra, draw.c:1238). */
int sh1_anm_item_abr_override(int vbase) {
    if (!g_anmTranspAny) return -1;
    for (int k = 0; k < g_anmInstCount; k++) {
        const AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c) continue;
        int base = inst->sceneVertBase;
        int span = inst->c->vertCount;
        if (vbase >= base && vbase < base + span)
            return inst->c->abrOverride;
    }
    return -1;
}

/* the fade factor owning a Scene item — the chara's render slice (the
 * item's vbase/vcount span [inst->sceneVertBase, +vertCount)). 0 = no
 * fade (a room item / an unfaded chara — the engine's timer == 0 law
 * leaves the draw's tint untouched). */
int32_t sh1_anm_item_timer_c6(int vbase) {
    if (!g_anmC6Any) return 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        const AnmCharaInst *inst = &g_anmInsts[k];
        if (inst->timerC6 == 0 || !inst->c) continue;
        int base = inst->sceneVertBase;
        int span = inst->c->vertCount;
        if (vbase >= base && vbase < base + span)
            return inst->timerC6;
    }
    return 0;
}

int sh1_anm_npc_playback_end(const char *charaName) {
    if (!charaName || !charaName[0]) return -1;
    int row = -1;
    const AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) return -1;
    for (int k = 0; k < g_anmInstCount; k++) {
        const AnmCharaInst *inst = &g_anmInsts[k];
        if (inst->c != c || inst->idRow != row) continue;
        /* W134-A3: the identity ROW's table (the alias rows' own tables
         * resolve exactly like the primary's) */
        const AnmInfo *infos; int cnt;
        if (row >= 0) { infos = c->aliasRows[row].infos;
                        cnt   = c->aliasRows[row].infoCount; }
        else          { infos = c->npcAnimInfos; cnt = c->npcAnimCount; }
        if (infos && cnt > 0)
            return anm_playback_state_of(&inst->lower, infos, cnt);
        /* the synthetic PlayLoop range (no engine table) — the
         * engine's own getter would read the NPC's overlay table;
         * the PoC's range class never reads End */
        return -1;
    }
    return -1;
}

/* ==================================================================== */
/* W127/F10 + W130: the runtime model re-bind — Chara_Load's PoC twin.   */
/* The decomp's own law (verified in full): Chara_Load(modelIdx, charaId,*/
/* boneCoords, forceFree, lmHdr, tex) (spawn.c:13-19) registers the model  */
/* (Fs_CharaAnimDataAlloc(modelIdx+1, charaId, ...) — the ANM slot +     */
/* g_CharaAnimDataIdxs; WorldGfx_CharaLoad -> WorldGfx_CharaModelLoad —  */
/* registeredCharaModels[charaId] = &charaModels[modelIdx], draw.c:     */
/* 1124-1196) and NEVER writes an NPC slot — the live NPC renders its OWN*/
/* charaId to the cutscene's end (npc_main.c:364 WorldGfx_CharaDraw(    */
/* curNpc->model.charaId, ...)); the loaded model serves a LATER spawn   */
/* (NURSE1's case-19/24 Chara_Load(1, Chara_BloodyLisa) feeds NURSE2's  */
/* own case-0 Chara_Spawn(Chara_BloodyLisa) in the same overlay,        */
/* map7_s01_2.c:415). The PoC's ONE-BOOT-PER-CUTSCENE form manifests    */
/* that next-cutscene swap at the load step: the FROM chara's instances  */
/* re-point c (the AnmChara registry entry) to the TO chara's entry and */
/* their render slice re-bases to a freshly merged TO-chara GLB slice   */
/* (the old slice's items retire, vcount 0 draws nothing); the anim     */
/* state re-seeds at the engine's own spawn form (controlState 0 —       */
/* spawn.c:107 — the chara's default status + the kfStart seed).        */
/* W130's two fixes over the W127 form (both made the re-bind print-only) */
/* in practice): (1) the boot stages the LOAD-row charas (the roster ∪   */
/* spawns law — sh1_main.c), so the TO entry exists; (2) the slice load  */
/* uses the registry entry's OWN staged GLB path (glbPath — the W127     */
/* form probed the chara NAME as a path, which is no file). Also the    */
/* W112 law now honored at the re-bind: EVERY scene_merge reallocs       */
/* sc->verts — every live instance's cached sceneVerts re-points.       */
/* Returns 1 = re-bound, 0 = refused (the loud print names the reason). */
/* ==================================================================== */
int sh1_anm_npc_rebind(const char *from, const char *to) {
    if (!from || !from[0] || !to || !to[0]) return 0;
    int fromRow = -1, toRow = -1;
    AnmChara *src = sh1_anm_chara_find(from, &fromRow);
    AnmChara *dst = sh1_anm_chara_find(to, &toRow);
    /* W134-A3: `to` may name an ALIAS row (the finale's Chara_Load(
     * Chara_EndingCybil) — Q-1's contract: "stage the alias rows as their
     * own AnmChara + apply the finale swap at the driver's Chara_Load
     * step"): the Ending* rows share the host's ILM (EndingCybil's
     * modelFileIdx IS Cybil's SIBYL.ILM, chara_file_infos.c:34/:35), so
     * the re-bind keeps the host's staged GLB and re-points the identity
     * row + the current ANM set (the Fs_CharaAnimDataAlloc read through
     * the row's cell — a swap active at the re-bind bakes the LAST set
     * exactly like the engine's load inside the 94C0..94F4 window) */
    if (!dst) {
        LOG_DBG("[anm-chara] model re-bind %s -> %s: the TO chara is not "
               "staged (the boot's load-row staging missed it) — the "
               "honest print-only\n", from, to);
        return 0;
    }
    if (!dst->glbPath[0]) {
        LOG_DBG("[anm-chara] model re-bind %s -> %s: the TO chara's "
               "registry entry carries no staged GLB path — the honest "
               "print-only\n", from, to);
        return 0;
    }
    Scene *sc = g_anmHostScene;   /* W127/F10 fix: the host scene (the g_anmScene name never existed) */
    if (!sc) return 0;
    int n = 0;
    for (int i = 0; i < g_anmInstCount; i++) {
        AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || inst->c->isPlayer) continue;
        if (inst->c != src || inst->idRow != fromRow) continue;
        if (inst->c == dst && inst->idRow == toRow) continue;   /* already */
        if (inst->c == dst) {
            /* the SAME host GLB — the Ending* model-swap class: the slice
             * is already the right model, only the identity row + the ANM
             * set re-point (the Chara_Load twin of func_800E9260's
             * case-4/5 form, map7_s03_3.c:8052-8067) */
            inst->idRow  = toRow;
            inst->anmSet = sh1_anm_row_cur_set(dst, toRow);
            if (dst->hasAnm)
                anm_bones_init(sh1_anm_set_anm(dst, inst->anmSet),
                               inst->bones);   /* Anim_BonesInit at the
                                                 * load, chara_anim.c:226 */
            /* the engine's zeroed spawn state (spawn.c:107 controlState 0:
             * the row's /false entry, time 0, kf 0 — the table-armed
             * instance-init law, sh1_chara_add) */
            inst->lower.anim.status = 0;
            inst->upper.anim.status = 0;
            inst->lower.anim.time = 0;
            inst->lower.anim.keyframeIdx = 0;
            inst->upper.anim.time = 0;
            inst->upper.anim.keyframeIdx = 0;
            LOG_DBG("[anm-chara] model re-bind %s -> %s: the same host GLB — "
                   "the identity row + the current ANM set re-pointed (the "
                   "Ending* rows share the host's ILM, "
                   "chara_file_infos.c:34/:35)\n", from, to);
            n++;
            continue;
        }
        /* the FROM slice's extent (the retirement range below) */
        int oldBase = inst->sceneVertBase;
        int oldSpan = inst->c->vertCount;
        /* the fresh slice: the TO chara's OWN staged GLB (the registry
         * entry's recorded path — W130 fix; the merge appends the verts
         * + the item that draws the region — scene_merge's contract) */
        Scene tmp;
        if (!scene_load_glb_q(&tmp, dst->glbPath, 1)) {
            LOG_WARN("[anm-chara] model re-bind %s -> %s: the TO "
                    "chara's staged GLB %s did not load — the re-bind "
                    "refused\n", from, to, dst->glbPath);
            return 0;
        }
        int vertBase = sc->vertCount;
        if (!scene_merge(sc, &tmp)) {
            /* W149: same meshless-src refusal class as sh1_chara_add
             * above — tmp's fields must be freed, not leaked. */
            scene_free(&tmp);
            return 0;
        }
        inst->c = dst;
        inst->sceneVertBase = vertBase;
        /* W134-A3: the TO identity row + its CURRENT ANM set (the cell
         * read — a swap active at the re-bind bakes the swapped set) */
        inst->idRow  = toRow;
        inst->anmSet = sh1_anm_row_cur_set(dst, toRow);
        if (dst->hasAnm)
            anm_bones_init(sh1_anm_set_anm(dst, inst->anmSet),
                           inst->bones);   /* Anim_BonesInit at the load,
                                             * chara_anim.c:226 */
        /* the anim state re-seeds at the engine's own spawn form
         * (controlState 0, spawn.c:107): the chara's default status +
         * the kfStart seed (the instance-init law, sh1_chara_add) */
        if (toRow >= 0) {
            /* an alias-row target: the zeroed spawn state (the row's own
             * /false entry at status 0, time 0, kf 0) */
            inst->lower.anim.status = 0;
            inst->upper.anim.status = 0;
            inst->lower.anim.time = 0;
            inst->lower.anim.keyframeIdx = 0;
            inst->upper.anim.time = 0;
            inst->upper.anim.keyframeIdx = 0;
        } else {
            inst->lower.anim.status = (uint8_t)(dst->lowerStatus >= 0
                                                ? dst->lowerStatus : 0);
            inst->upper.anim.status = (uint8_t)(dst->upperStatus >= 0
                                                ? dst->upperStatus : 0);
            if (dst->kfStart >= 0) {
                inst->lower.anim.keyframeIdx = dst->kfStart;
                inst->lower.anim.time = ANM_Q12((float)dst->kfStart);
                inst->upper.anim.keyframeIdx = dst->kfStart;
                inst->upper.anim.time = ANM_Q12((float)dst->kfStart);
            }
        }
        /* W112 (the boot's own law, sh1_chara_add): EVERY scene_merge
         * call reallocs sc->verts — re-point EVERY live instance's cached
         * sceneVerts (the per-instance slice base is an INDEX into the
         * array; only the raw pointer goes stale) */
        for (int k = 0; k < g_anmInstCount; k++)
            g_anmInsts[k].sceneVerts = sc->verts;
        /* the OLD slice's items retire (vcount 0 draws nothing): the
         * boot's append-only merge law keeps every room/other-chara
         * item's vertex range OUTSIDE [oldBase, oldBase+oldSpan) — the
         * items whose range lies inside it are the FROM's own merges. */
        for (int it = 0; it < sc->itemCount; it++) {
            if (sc->item[it].vcount <= 0) continue;
            if (sc->item[it].vbase >= oldBase &&
                sc->item[it].vbase < oldBase + oldSpan)
                sc->item[it].vcount = 0;   /* the FROM's ghost region */
        }
        n++;
    }
    return n > 0 ? 1 : 0;
}

/* ==================================================================== */
/* W135-A5 — THE SLOT SPAWN'S ROW-KEYED INSTANCE STAGING (the              */
/* incubator.c controller form — the god-birth sequence's live half).      */
/*                                                                        */
/* THE ENGINE LAW (verbatim, the no-vial god-birth, map7_s03_3.c):         */
/*   func_800E9260(Chara_Incubator, 1)  at :5913 (case 7)  — the MODEL     */
/*     load: Fs_CharaAnimDataAlloc(1, Chara_Incubator, FS_BUFFER_29,      */
/*     &npcBoneCoordBuffer[0]) + WorldGfx_CharaLoad — the model REGISTERS  */
/*     under Chara_Incubator (registeredCharaModels[charaId], draw.c:     */
/*     1124-1196); the ANM bytes come from CHARA_FILE_INFOS[Chara_        */
/*     Incubator].animFileIdx = MAR.ANM (chara_file_infos.c:44 — the       */
/*     anmIn=="anm" sharer class: Incubator's animFileIdx IS the host     */
/*     MonsterIncubator's own file, :31).                                */
/*   func_800E9444(Chara_Incubator, &NPC_CHARA(4)) at :6007 (case 21) —   */
/*     the SLOT SPAWN: bzero(chara, sizeof(s_SubCharacter)); chara->       */
/*     model.charaId = Chara_Incubator; model.controlState = 0;           */
/*     model.anim.flags |= AnimFlag_Visible.  THE RENDERER walks the NPC    */
/*     array and draws every slot's model.charaId through the REGISTERED   */
/*     model (npc_main.c:364 WorldGfx_CharaDraw(curNpc->model.charaId,     */
/*     ...)) — the god renders through Chara_Incubator's registered       */
/*     MAR.ILM exactly here.                                              */
/*   Event_CharaAnimCmdExecute(SetState, &NPC_CHARA(4), 1/2, false) at     */
/*     :6055/:6071 (cases 25/27) — Chara_AnimStateSet writes the          */
/*     controller's controlState (chara_util.c:58-66); the controller     */
/*     (Incubator_Update -> func_800D3E18, incubator.c:55-77) maps it      */
/*     through INCUBATOR_ANIM_INFOS (IncubatorControl_1 -> anim 2/         */
/*     inactive, _2 -> anim 3 active + the kf seed, _3 -> anim 1).        */
/*                                                                        */
/* THE PORT'S FORM: the renderer walks the INSTANCE list (g_anmInsts —     */
/* sh1_chara_inst_list / anm_inst_skin_write), so the engine's "the slot's */
/* charaId resolves the registered model" is "the live HOST instance takes */
/* the chara's IDENTITY ROW" — the same-host row rebind sh1_anm_npc_      */
/* rebind already carries (the Ending* model-swap class: the slice is      */
/* the right model, the identity row + the current ANM set re-point, the   */
/* zeroed spawn state).  This is the row-keyed rebind the W134 tail        */
/* wanted: the swap (sh1_anm_chara_anim_file_swap) re-points the live      */
/* instances OF THAT ROW (inst->idRow == row) — with the spawn staging      */
/* the row's instance, the SetState writes and the swap rebinds finally    */
/* have their target (the W134 "re-points 0 instances" close).             */
/* A charaName that IS its host's primary is already staged (return 1 —    */
/* the engine's own Chara_Incubator-on-MAR class resolves through the      */
/* primary parse).  Returns 1 = the row's instance is live, 0 = the loud   */
/* refusal (no staged chara row — the boot's load-row staging missed     */
/* the host).                                                             */
/* ==================================================================== */
int sh1_anm_chara_slot_spawn(const char *charaName) {
    if (!charaName || !charaName[0]) return 0;
    int row = -1;
    AnmChara *host = sh1_anm_chara_find(charaName, &row);
    if (!host) {
        LOG_DBG("[anm-chara] slot spawn %s: no staged chara row (the boot's "
               "load-row staging missed the host) — the engine's model "
               "never registered either (func_800E9260's PoC twin "
               "refuses; spawn.c:13-19)\n", charaName);
        return 0;
    }
    if (row < 0) {
        /* the host's own primary row: the staged instance IS the spawn —
         * the engine's same-ILM class (func_800E9444's charaId resolves
         * the registered model the host's own load staged). W170: the
         * spawn still UNDOES a prior despawn — Chara_Spawn writes
         * model.charaId + AnimFlag_Visible unconditionally (spawn.c:95,
         * :117-121; func_800E9444 the same pair, map7_s03_3.c:8082-8084),
         * so a freed-then-respawned primary (AMUSE2's slot-1 clear at
         * map6_s04_2.c:2574 before Dahlia's case-45 spawn at :3036) is
         * back in Game_NpcUpdate's loop. The alias path below carries
         * the same clear (W159) — the primary path takes it too, on the
         * host's own primary instances only (idRow < 0). */
        for (int k = 0; k < g_anmInstCount; k++) {
            AnmCharaInst *inst = &g_anmInsts[k];
            if (!inst->c || inst->c != host || inst->idRow >= 0) continue;
            inst->despawned = 0;
            /* W234: the engine's 9444 sets AnimFlag_Visible
             * UNCONDITIONALLY (map7_s03_3.c:8084, the bzero + charaId +
             * `flags |= Visible` triple :8078-8085) — a chara a prior
             * HIDE row cleared (a hide with no restore row of its own)
             * is VISIBLE again the tick its slot row spawns it, exactly
             * like the PS1.  The one-line W227 VIS-report follow-up. */
            inst->lower.flags |= AnmFlag_Visible;
            inst->upper.flags |= AnmFlag_Visible;
            /* W187: the spawn bzero's OWN words — the SubCharacter is
             * zeroed whole (func_800E9444, map7_s03_3.c:8079), so the
             * NPC controlState AND the properties.npc.flags latch
             * (PlayerFlag_SfxActive 1<<13) reset with it: a respawned
             * slot re-enters its controller at control 0, latch clear. */
            inst->npcControlState = 0;
            inst->npcFlags = 0;
        }
        LOG_DBG("[anm-chara] slot spawn %s: the host primary already "
                "staged — the identity row is the primary itself\n",
                charaName);
        return 1;
    }
    /* the row-keyed rebind: the host's PRIMARY-row instances take the
     * chara's identity row (the func_800E9444 twin: model.charaId = the
     * row, the zeroed anim state, the row's CURRENT ANM set — the CHARA_
     * FILE_INFOS[.animFileIdx] read the load chain walks) */
    int ok = sh1_anm_npc_rebind(host->name, charaName);
    /* W159: the spawn UNDOES the despawn — Chara_Spawn writes
     * `model.charaId = charaId` + `anim.flags |= AnimFlag_Visible`
     * (spawn.c:117-121), func_800E9444 the same pair (map7_s03_3.c:
     * 8082-8084); the slot is back in Game_NpcUpdate's loop. */
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c || inst->c != host) continue;
        if (row >= 0 && inst->idRow != row) continue;
        inst->despawned = 0;
        /* W234: the same unconditional Visible re-SET on the row-keyed
         * rebind path (map7_s03_3.c:8084 — the W227 follow-up) */
        inst->lower.flags |= AnmFlag_Visible;
        inst->upper.flags |= AnmFlag_Visible;
        /* W187: the same bzero words on the row-keyed rebind path (the
         * func_800E9444 twin — the controlState + the SfxActive latch
         * zero with the rest of the SubCharacter). */
        inst->npcControlState = 0;
        inst->npcFlags = 0;
    }
    if (ok)
        LOG_DBG("[anm-chara] slot spawn %s: the row-keyed rebind took the "
               "live %s instance (the god-birth staging, func_800E9444 "
               "map7_s03_3.c:8078-8085; incubator.c's controller form)\n",
               charaName, host->name);
    else
        LOG_DBG("[anm-chara] slot spawn %s: no live %s primary instance "
               "took the row (the host never staged) — the honest "
               "print-only\n", charaName, host->name);
    return ok;
}

/* W188: THE CHARA_SPAWN POSITION LAW — the engine's own writes
 * (spawn.c:111-115): posX/posZ + the Collision_SurfaceGet floor + rotY,
 * beside the charaId/AnimFlag_Visible pair the slot spawn already
 * models. The PoC's instance: hasSpawn=1 arms the charaSpawn fallback
 * path (the per-tick TRS else-branch — a DMS-BOUND instance keeps its
 * track sample, exactly like the engine: the driver's per-tick
 * Dms_CharacterTransformGet overwrites the position AFTER the spawn).
 * The floor: the walkable-surface probe sh1x_floor_at_engine (the W84
 * Collision_SurfaceGet stand-in: the render mesh's up-facing surface in
 * the bmin.y-1..+10 band, the highest walkable surface wins -- NOT the
 * raw bounds bmin.y, which is the LOWEST geometry: ER00FE's -5 m drain
 * basement would hang the Bloodsucker 2.5 m up in the air). The rotY:
 * the engine's q3_12 angle (spawn.c:115) -> the instance's
 * spawnRotDeg. */
int sh1_anm_chara_slot_spawn_at(const char *charaName, int32_t xQ12,
                                int32_t zQ12, int32_t rotYQ312) {
    int ok = sh1_anm_chara_slot_spawn(charaName);
    if (!ok) return 0;
    int row = -1;
    AnmChara *host = sh1_anm_chara_find(charaName, &row);
    if (!host) return 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c || inst->c != host) continue;
        if (row >= 0 && inst->idRow != row) continue;
        inst->hasSpawn = 1;
        inst->spawnX = (float)xQ12 / 4096.0f;
        inst->spawnZ = (float)zQ12 / 4096.0f;
        inst->spawnFloorY = sh1x_floor_at_engine(inst->spawnX, inst->spawnZ);
        inst->spawnRotDeg = (float)rotYQ312 * (360.0f / 4096.0f);
    }
    LOG_DBG("[anm-chara] slot spawn %s at Q12(%d,%d) rotY q3_12 %d "
           "(spawn.c:111-115)%s\n", charaName, (int)xQ12, (int)zQ12,
           (int)rotYQ312,
           row >= 0 ? " -- the identity row's instances" : "");
    return 1;
}

/* ==================================================================== */
/* W187: THE Chara_Spawn PAYLOAD LAW (spawn.c:35-127).                    */
/*                                                                        */
/* The engine's Chara_Spawn writes FIVE things the port's kind-0 fire      */
/* used to drop:                                                          */
/*   position.vx = posX; position.vz = posZ   (spawn.c:107/:111, q19_12)   */
/*   position.vy = Collision_SurfaceGet(...)  (spawn.c:108-110 — the       */
/*                 port's floor datum g_mapdataPlaneY, the same law        */
/*                 sh1_chara_bind_spawns applies)                          */
/*   rotation.vy  = rotY                      (spawn.c:113, q3_12)         */
/*   model.stateStep = stateStep              (spawn.c:96 — the CONTROLLER */
/*                 anim seed, consumed on the chara's first update tick)   */
/*   anim.flags |= AnimFlag_Visible          (spawn.c:117-121 — already    */
/*                 the W170 slot_spawn's despawn-undo)                     */
/* and NOTHING draws the slot before that write: Game_NpcUpdate skips      */
/* charaId == Chara_None (npc_main.c:256-260) and WorldGfx_CharaDraw       */
/* never sees it (npc_main.c:362-364). The port's boot stages the spawn-   */
/* row charas as LIVE instances (the W130 load-row staging + the W97       */
/* roster staging), so an enemy the engine only shows from its spawn step  */
/* rendered from frame 0 (AMUSE1's Parasite 4.6 s early, OPEN's exit-only  */
/* Cheryl the whole cutscene) and an enemy with no DMS track stood at the  */
/* memset-zero origin (KITCHEN1's Bloodsucker ~1.2 m off, facing 0 instead */
/* of -90 deg).                                                           */
/*                                                                        */
/* THE SEED-ANIM TABLE — the controller's own first-tick law. The engine   */
/* seeds model.stateStep and the chara's OWN controller consumes it        */
/* (Game_NpcUpdate -> g_MapOverlayHdr.charaUpdateFuncs[charaId],           */
/* npc_main.c:356); for the cutscene ENEMIES no SetState row ever follows, */
/* so the seed IS the anim. Every row verbatim from the controller:        */
/*   - the STALKER family (Stalker_Update serves LarvalStalker/GreyChild/  */
/*     Mumbler — map5_s02/header.c charaUpdateFuncs[6..8]), stateStep 17   */
/*     -> StalkerControl_13 + Chara_AnimSet(ANIM_STATUS(StalkerAnim_14,   */
/*     true), 176) — stalker.c:135-138                                    */
/*   - Bloodsucker, stateStep 17 -> BloodsuckerControl_1 +                */
/*     Chara_AnimSet(ANIM_STATUS(BloodsuckerAnim_7, true), 81) —          */
/*     bloodsucker.c:120-123 (the MAP7_S02 branch)                         */
/*   - Parasite: the init law ignores the seed (controlState None ->      */
/*     Chara_AnimSet(ANIM_STATUS(ParasiteAnim_1, true), 0) regardless,     */
/*     parasite.c:9-14)                                                    */
/*   - MonsterCybil: Init zeroes the seed (monster_cybil.c:316-322) and    */
/*     func_800D87B0's stateStep==0 gate writes Model_AnimStatusSet(9,    */
/*     false) — status ONLY, no keyframe seed (monster_cybil.c:259-263)    */
/*   - Cat: the init law (controlState None -> ANIM_STATUS(CatAnim_       */
/*     IdleToJump, true) at kf 7, cat.c:16-26)                             */
/* W205: THE FINALE-BOSS TRIO — the func_800E9444 zeroed-slot class         */
/* (map7_s03_3.c:8078-8085). The slot spawns with controlState 0 + the     */
/* bzeroed stateStep 0, and the chara's OWN controller Init runs on the     */
/* first Game_NpcUpdate tick (the controlState != None || Init() form —    */
/* incubus.c:1036-1061, monster_incubator.c:974-980, little_incubus.c:      */
/* 6-16): the Init's Chara_AnimSet is UNCONDITIONAL in the stateStep       */
/* (the armed stateStep only re-points controlState — incubus.c:103-113,   */
/* monster_incubator.c:457-465), so the rows are stateStep-agnostic (-1):  */
/*   - Incubus: Chara_AnimSet(incubus, ANIM_STATUS(IncubusAnim_3, false),   */
/*     338) — incubus.c:115 (the controlState None || Init gate :1038-1039);*/
/*     the Init ALSO writes model.anim.alpha = Q12(0.0f) BEFORE the seed    */
/*     (incubus.c:70 — the blend-phase accumulator reset; the port's        */
/*     AnmModelState.alpha twin carries it)                                */
/*   - MonsterIncubator (the MAR god, the func_800E9498-swapped slot):     */
/*     Chara_AnimSet(chara, ANIM_STATUS(MonsterIncubatorAnim_2, false),    */
/*     115) — monster_incubator.c:468, with the same alpha=0 reset at       */
/*     :436; the twin fires ONLY on the chain's case-8 else branch (the    */
/*     spawn :5453 + the swap :5454 in the same case body) — the walk/      */
/*     embed spawns of Chara_Incubator (LAST12 :6007 / LAST3 :6271 — the   */
/*     vial-path embryo) run the INCUBATOR twin, whose controlState-None    */
/*     case writes NO anim (incubator.c:66-69) and whose Init is a bare     */
/*     collision reset (incubator.c:104-107): no row for "Incubator" —      */
/*     the seed consult at the CHAIN fire passes "MonsterIncubator" as the  */
/*     controller (sh1_dms.c's sem_chain_row_fire — the twin law)           */
/*   - LittleIncubus: Chara_AnimSet(incubus, ANIM_STATUS(LitteIncubusAnim_*/
/*     1, true), 0) + anim.alpha = Q12(0.0f) + D_800EDA00 = 0 (the scale    */
/*     pulse accumulator — its own follow-up front) — little_incubus.c:13-17*/
/* GhostDoctor (ghost_doctor.c:37-45: the Still + stateStep!=0 gate leaves */
/* the status at 0) and GhostChildAlessa (ghost_child_alessa.c:48-51: the  */
/* None state writes nothing) keep status 0 — the port's staged default —  */
/* so they carry no row. The NPC drivers (Kaufmann/Dahlia/Lisa/Cybil/      */
/* Alessa/Flauros/BloodyLisa) have NO AnimUpdateFromStep — their stateStep */
/* seed is inert (kaufmann.c:424-441) and their anims come from the        */
/* drivers' own SetState rows (the npcSetState family).                    */
/* ==================================================================== */
static const struct { const char *chara; int stateStep; int status;
                      int kfStart; int alphaReset; } ANM_SPAWN_SEEDS[] = {
    { "Stalker",        17, ANIM_STATUS(14, true), 176, 0 }, /* stalker.c:135-138 */
    { "LarvalStalker",  17, ANIM_STATUS(14, true), 176, 0 }, /* the Stalker_Update family */
    { "GreyChild",      17, ANIM_STATUS(14, true), 176, 0 },
    { "Mumbler",        17, ANIM_STATUS(14, true), 176, 0 },
    { "Bloodsucker",    17, ANIM_STATUS(7,  true), 81,  0 }, /* bloodsucker.c:120-123 */
    { "Parasite",       -1, ANIM_STATUS(1,  true), 0,   0 }, /* parasite.c:9-14 */
    { "MonsterCybil",   -1, ANIM_STATUS(9,  false), -1,  0 }, /* monster_cybil.c:259-263 */
    /* W206: PuppetNurse_Init (puppet_nurse.c:113-167) — the spawn-seed
     * family: (stateStep-1)/3/3 = charaQuery -> PuppetNurseControl_11/10/9
     * (the auto-advance rows :138-160, ALL with model.stateStep = 0), and
     * the UNCONDITIONAL anim seed :143-144/:150-151/:157-158
     * anim.time = Q12(459), keyframeIdx = 459 + the init status write
     * :164-165 anim.status = ANIM_STATUS(PuppetNurseAnim_17, false).
     * The doctor twin rides the same Init (:115, isDoctor). W214 note (the
     * primary's audit fix): PuppetNurse_Init DOES write anim.alpha =
     * Q12(0.0f) (puppet_nurse.c:164) — the same fade-in-0 the finale
     * trio's Inits write — so the rows carry alphaReset 1. */
    { "PuppetNurse",    -1, ANIM_STATUS(17, false), 459, 1 }, /* puppet_nurse.c:143-144/:164-165 */
    { "PuppetDoctor",   -1, ANIM_STATUS(17, false), 459, 1 }, /* puppet_nurse.c:115+PuppetNurse_Init */
    { "Cat",            -1, ANIM_STATUS(3,  true), 7,   0 }, /* cat.c:16-26 */
    /* W205 — the finale-boss trio (the 9444 class): */
    { "Incubus",        -1, ANIM_STATUS(3,  false), 338, 1 }, /* incubus.c:115 (+alpha :70) */
    { "MonsterIncubator", -1, ANIM_STATUS(2,  false), 115, 1 }, /* monster_incubator.c:468 (+alpha :436) */
    { "LittleIncubus",  -1, ANIM_STATUS(1,  true), 0,   1 }, /* little_incubus.c:16 (+alpha :13) */
    { NULL, 0, 0, 0, 0 }
};

/* W207 (the spawnmap/twin salvage): THE CONTROLLER TWIN STATE —
 * func_800E9498/func_800E94AC's write (map7_s03_3.c:8092-8100):
 * g_MapOverlayHdr.charaUpdateFuncs[Chara_Incubator] = MonsterIncubator_
 * Update / Incubator_Update. The engine's dispatch-table default is the
 * incubator twin (map7_s03/header.c:152); the god-birth's no-vial path
 * arms the monster twin (the case-8 staging :5454 / the default-clause
 * re-arm :5504) and the god-death scene restores the incubator twin
 * (func_800E7380 case 0 at :7096 — three lines before the MAR SetState
 * 3 at :7099, so THAT row's controller is always the incubator twin).
 * The twin is the ENGINE's dispatch-table write, not a walk cursor: it
 * survives every sub-driver hand-off until the next 9498/94AC fire
 * (only the walk's boot reset re-writes the default — sh1_dms.c's
 * sh1_dms_player_init). The port consumers: sh1_dms.c's SetState
 * resolution (sem_setstate_apply — the twin picks which controller's
 * state map answers for the "Incubator"/"MonsterIncubator" slot) and
 * the 9444 spawn-seed consult (the boss-seeds front's own seam, the
 * open PR #1082 — its chain-side hard-code can adopt this bit at the
 * merge point). */
static int g_anmIncubatorTwinMonster = 0;

void sh1_anm_incubator_twin_set(int monsterTwin) {
    g_anmIncubatorTwinMonster = monsterTwin ? 1 : 0;
}

/* W187: the spawn-step VISIBILITY gate — the engine's NPC slot is
 * Chara_None until the driver's Chara_Spawn fires (Game_NpcUpdate skips
 * it, npc_main.c:256-260). Called once per arm from the walk's top for
 * every kind-0 row's chara: the staged instances start despawned and the
 * row's own fire (sh1_anm_chara_slot_spawn, the W170 despawn-undo) makes
 * them live — the engine's absent-until-spawned law, end to end. */
void sh1_anm_chara_spawn_pending(const char *charaName) {
    if (!charaName || !charaName[0]) return;
    const char *c = (!strncmp(charaName, "Chara_", 6) &&
                     charaName[6]) ? charaName + 6 : charaName;
    int n = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        if (!g_anmInsts[k].c) continue;
        if (strcmp(g_anmInsts[k].c->name, c) != 0) continue;
        g_anmInsts[k].despawned = 1;
        n++;
    }
    if (n > 0) g_anmDespawnAny = 1;
    if (n > 0 && sh1_log_verbose())
        LOG_DBG("[anm-chara] %s: spawn-pending (the NPC slot is Chara_None"
                " until Chara_Spawn — npc_main.c:256-260; %d staged"
                " instance%s held off)\n", c, n, n == 1 ? "" : "s");
}

/* W227: THE BOOT VISIBILITY LAW — the engine-verbatim absent-until-
 * spawned pass, generalized beyond the W187 kind-0 class. THE ENGINE'S
 * LAW: at a cutscene's boot EVERY NPC slot is empty (g_SysWork.npcs
 * zeroes whole at the map boot — Game_NpcUpdate skips a slot while
 * model.charaId == Chara_None, npc_main.c:256-260, so NOTHING draws),
 * and a chara enters the world ONLY through a slot write: Chara_Spawn
 * (spawn.c:95-121: first-free-slot + charaId + `anim.flags |=
 * AnimFlag_Visible`) or the ending family's func_800E9444 (the bzero +
 * charaId + Visible pair, map7_s03_3.c:8078-8085). Chara_Load /
 * func_800E9260 is a REGISTRATION only (Fs_CharaAnimDataAlloc +
 * WorldGfx_CharaLoad, map7_s03_3.c:8033-8070 — the model is staged for
 * a LATER slot write; the engine never draws from a load alone). The
 * port's boot stages the roster ∪ load-row GLBs as LIVE instances
 * (W97/W130 — flags = Unlocked|Visible at the instance creation), so
 * every staged chara rendered from frame 0; the W187 pass held off only
 * the kind-0 Chara_Spawn rows' charas. The un-covered classes — the
 * func_800E9444 slot-spawn charas (the ending family: the god is born
 * at its case step, not at boot) and the charas whose ONLY row is a
 * Chara_Load/modelLoad or the plain DMS roster (LAST5's farewell loads
 * EndingCybil's model at case 5 but NEVER writes her into a slot on the
 * no-flags path — the engine never draws her once; the port drew her
 * from frame 0 through the whole chain — the owner's "characters that
 * are supposed to be visible only at a specific time are visible at the
 * wrong times / never disappear" defect class).
 *
 * THE PASS: at the walk's first tick (once per arm), despawn EVERY
 * staged non-player instance. keep[] = the charas named by a
 * firing-capable spawn row of THIS walk (the walk's own kind-0 rows +
 * the 9444 slotSpawn rows + every chain segment driver's rows + the
 * master's own chain slotSpawn rows — guards INCLUDED: a guard-protected
 * row is a real engine row; on the headless flags-FALSE default it never
 * fires and the chara stays off, exactly like the PS1). A keep-hit is
 * "spawn-pending" (the W170 slot_spawn at the row's fire un-despawns it
 * at the engine's exact step); everything else is held off END-TO-END
 * (no row in this walk ever writes its slot — the engine's Chara_None
 * from boot to END). The player instance is exempt (PLAYER_CHARA is
 * always live; its own AnimFlag_Visible gate rides the W155 rows). */
int sh1_anm_chara_spawn_pending_boot(const char *const *keep, int nKeep) {
    int n = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c || inst->c->isPlayer) continue;
        int hit = 0;
        for (int t = 0; t < nKeep && !hit; t++) {
            const char *kn = keep[t];
            if (!kn || !kn[0]) continue;
            if (!strncmp(kn, "Chara_", 6) && kn[6]) kn += 6;
            if (!strcmp(inst->c->name, kn)) { hit = 1; break; }
            for (int r = 0; r < inst->c->aliasRowCount; r++)
                if (!strcmp(inst->c->aliasRows[r].name, kn)) { hit = 1; break; }
        }
        inst->despawned = 1;
        n++;
        if (sh1_log_verbose())
            LOG_DBG("[anm-chara] %s: %s (W227 — the engine's slot is"
                    " Chara_None at the boot; npc_main.c:256-260%s)\n",
                    inst->c->name,
                    hit ? "spawn-pending until its slot row fires" :
                          "NO spawn row in this walk — held off end-to-end",
                    hit ? "; func_800E9444/spawn.c:95-121 writes the slot"
                        : "");
    }
    if (n > 0) g_anmDespawnAny = 1;
    return n;
}

/* W205: the 9444 SLOT-SPAWN'S CONTROLLER SEED — the split the twin needs.
 * The engine's func_800E9444 (map7_s03_3.c:8078-8085) zeroes the slot and
 * hands the anim seed to the chara's OWN controller: the first
 * Game_NpcUpdate tick dispatches charaUpdateFuncs[charaId] (npc_main.c:356)
 * and the controller's Init writes the anim (incubus.c:115,
 * monster_incubator.c:468, little_incubus.c:16 — the zeroed stateStep 0
 * passes every Init's controlState gate). The port applies the seed AT the
 * row's fire (the walk's stand-in for the first tick), and the two names
 * the twin law splits apart arrive as the pair:
 *   - charaName: the WRITE TARGET — the spawn row's own chara (the alias
 *     row's instances the slot spawn's re-bind took, e.g. the god's
 *     "Incubator" row after sh1_anm_npc_rebind);
 *   - controllerName: the ANM_SPAWN_SEEDS lookup key — the controller the
 *     engine runs at the spawn (charaUpdateFuncs's CURRENT entry). The
 *     walk/embed fires pass the chara's own name (the default table,
 *     header.c:149-153); the CHAIN's case-8 else branch — the no-vial god
 *     path — passes "MonsterIncubator" because func_800E9498 swaps the
 *     slot's controller in the SAME case body as the spawn
 *     (map7_s03_3.c:5453 spawn + :5454 swap), so the god's first tick runs
 *     MonsterIncubator_Init, not the Incubator twin's write-nothing None
 *     case (incubator.c:66-69). The vial-path embryo spawns (LAST12
 *     :6007 / LAST3 :6271) never swap — the 9498 sites are only :5454/
 *     :5504, both in func_800E3390's case-8/default no-vial bodies.
 * stateStep: the 9444 class always passes 0 (the bzero); the -1 rows match
 * any (the Init's seed is stateStep-unconditional — incubus.c:103-113). */
void sh1_anm_chara_spawn_seed(const char *charaName,
                              const char *controllerName, int stateStep) {
    if (!charaName || !charaName[0]) return;
    const char *cn = (!strncmp(charaName, "Chara_", 6) &&
                      charaName[6]) ? charaName + 6 : charaName;
    const char *ctl = (!controllerName || !controllerName[0]) ? cn :
                      controllerName;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(cn, &row);
    if (!c) return;
    /* the seed-anim lookup (the controller's first-tick law, verbatim) */
    int seedStatus = -1, seedKf = -1, seedAlpha = 0, seedHave = 0;
    for (int t = 0; ANM_SPAWN_SEEDS[t].chara; t++)
        if (!strcmp(ANM_SPAWN_SEEDS[t].chara, ctl) &&
            (ANM_SPAWN_SEEDS[t].stateStep < 0 ||
             ANM_SPAWN_SEEDS[t].stateStep == stateStep)) {
            seedStatus = ANM_SPAWN_SEEDS[t].status;
            seedKf = ANM_SPAWN_SEEDS[t].kfStart;
            seedAlpha = ANM_SPAWN_SEEDS[t].alphaReset;
            seedHave = 1;
            break;
        }
    if (!seedHave) return;
    int placed = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c || inst->c != c) continue;
        if (row >= 0 && inst->idRow != row) continue;
        /* Chara_AnimSet (chara.h:259-268): status + time = Q12(kf) +
         * keyframeIdx; the -1 kf form is Model_AnimStatusSet's
         * status-only write (model.h:144-151). alphaReset carries the
         * Init's OWN preceding anim.alpha = Q12(0.0f) line (incubus.c:70,
         * monster_incubator.c:436, little_incubus.c:13) — the blend-phase
         * accumulator's start. */
        inst->lower.anim.status = (uint8_t)seedStatus;
        if (seedKf >= 0) {
            inst->lower.anim.time = ANM_Q12((float)seedKf);
            inst->lower.anim.keyframeIdx = seedKf;
        }
        if (seedAlpha) {
            inst->lower.anim.alpha = 0;
            inst->upper.anim.alpha = 0;
        }
        placed++;
    }
    if (placed && sh1_log_verbose())
        LOG_DBG("[anm-chara] %s: the 9444 controller seed (%s's first-tick"
                " Init — %d instance%s)\n", cn, ctl, placed,
                placed == 1 ? "" : "s");
}

/* W187: the spawn-step PAYLOAD — the Chara_Spawn position/rotation/anim
 * seed write (spawn.c:96/:107-113), applied to the chara's live instances
 * at the row's fire. x/z are q19_12 engine-frame meters, rotY q3_12.
 * hasPos 0 (a non-literal driver argument, e.g. NURSE2's
 * PLAYER_CHARA().position.vx — map7_s01_2.c:555's BloodyLisa) keeps the
 * instance's standing TRS: those charas are DMS-track-driven anyway. */
void sh1_anm_chara_spawn_place(const char *charaName, int hasPos,
                               int32_t xQ12, int32_t zQ12,
                               int32_t rotYQ312, int stateStep) {
    if (!charaName || !charaName[0]) return;
    const char *cn = (!strncmp(charaName, "Chara_", 6) &&
                      charaName[6]) ? charaName + 6 : charaName;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(cn, &row);
    if (!c) return;
    /* W205: the seed half delegates to the controller-seed helper (the
     * chara's OWN controller for the Chara_Spawn class — the default
     * charaUpdateFuncs entry; the position half stays here) */
    sh1_anm_chara_spawn_seed(cn, cn, stateStep);
    /* the seed-anim re-lookup for the payload print below (the helper
     * owns the write) */
    int seedHave = 0;
    for (int t = 0; ANM_SPAWN_SEEDS[t].chara; t++)
        if (!strcmp(ANM_SPAWN_SEEDS[t].chara, cn) &&
            (ANM_SPAWN_SEEDS[t].stateStep < 0 ||
             ANM_SPAWN_SEEDS[t].stateStep == stateStep)) {
            seedHave = 1;
            break;
        }
    int placed = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->c || inst->c != c) continue;
        if (row >= 0 && inst->idRow != row) continue;
        if (hasPos) {
            /* spawn.c:107-113: vx/vz from the args, vy from the floor
             * (Collision_SurfaceGet -> the port's g_mapdataPlaneY datum,
             * the sh1_chara_bind_spawns law), rotation.vy = rotY */
            inst->posQ12[0] = xQ12;
            inst->posQ12[1] = (int32_t)(-g_mapdataPlaneY * 4096.0f);
            inst->posQ12[2] = zQ12;
            inst->rotQ312[0] = 0;
            inst->rotQ312[1] = rotYQ312 & 0xFFF;
            inst->rotQ312[2] = 0;
        }
        placed++;
    }
    if (placed && sh1_log_verbose())
        LOG_DBG("[anm-chara] %s: Chara_Spawn payload (%s) — %d instance%s"
                "%s%s\n", cn, hasPos ? "pos+rot" : "no literal pos",
                placed, placed == 1 ? "" : "s",
                seedHave ? ", the controller seed anim" : "",
                seedHave ? "" : " (no seed row — the engine's status 0)");
}

/* W159: THE DESPAWN — Chara_ModelCharaIdClear / func_800E9490's own law.
 * Both are the single write `chara->model.charaId = Chara_None;`
 * (spawn.c:139 / map7_s03_3.c:8089), and Chara_None is what removes the
 * character from the game: Game_NpcUpdate's per-NPC loop continues past
 * such a slot (npc_main.c:256-260) so its charaUpdateFunc never runs (no
 * animation advance) and WorldGfx_CharaDraw never draws it (npc_main.c:
 * 362-364). Returns the number of live instances the write reached (0 =
 * the chara never staged one — the engine's own no-op class, since
 * clearing an empty slot only rewrites a zeroed SubCharacter). */
int sh1_anm_chara_slot_despawn(const char *charaName) {
    if (!charaName || !charaName[0]) return 0;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) return 0;
    int n = 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        AnmCharaInst *inst = &g_anmInsts[k];
        if (inst->c != c) continue;
        if (row >= 0 && inst->idRow != row) continue;
        inst->despawned = 1;
        n++;
    }
    if (n > 0) {
        g_anmDespawnAny = 1;
        printf("[anm-chara] %s: despawned (model.charaId = Chara_None — "
               "%d instance(s) out of Game_NpcUpdate's loop, npc_main.c:"
               "256-260; no anim advance, no WorldGfx_CharaDraw)\n",
               charaName, n);
    }
    return n;
}

/* W159: is this chara's live instance despawned (charaId == Chara_None)?
 * The DMS-entry-keyed form of the same question, for the draw path's
 * sh1_cutscene_npc_cleared item gate. 0 = not staged / not despawned. */
int sh1_anm_chara_is_despawned(const char *charaName) {
    if (!g_anmDespawnAny || !charaName || !charaName[0]) return 0;
    int row = -1;
    AnmChara *c = sh1_anm_chara_find(charaName, &row);
    if (!c) return 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        const AnmCharaInst *inst = &g_anmInsts[k];
        if (inst->c != c) continue;
        if (row >= 0 && inst->idRow != row) continue;
        if (inst->despawned) return 1;
    }
    return 0;
}

/* W159: does this Scene item belong to a despawned instance? The item's
 * vbase/vcount span IS the instance's render slice (the timer_C6 lookup's
 * own addressing, sh1_anm_item_timer_c6). 0 = draw it. */
int sh1_anm_item_despawned(int vbase) {
    if (!g_anmDespawnAny) return 0;
    for (int k = 0; k < g_anmInstCount; k++) {
        const AnmCharaInst *inst = &g_anmInsts[k];
        if (!inst->despawned || !inst->c) continue;
        int base = inst->sceneVertBase;
        int span = inst->c->vertCount;
        if (vbase >= base && vbase < base + span) return 1;
    }
    return 0;
}

/* the charaSpawns fallback: one instance per matching spawn (COC-bearing
 * rooms give the multi-instance proof). The TRS: the engine's own spawn
 * exec (npc_main.c:145-152: position vx/vz + the q0_8 heading; vy = the
 * Collision_SurfaceGet floor — the render engine's floor datum
 * g_mapdataPlaneY, the --map-data-debug plane, sh1_mapdata.c:645-653). */
static int sh1_chara_bind_spawns(Scene *sc) {
    const Sh1xMapData *md = &sc->sh1x.mapData;
    if (!md->hasMapData) return 0;
    int bound = 0;
    /* the already-merged instances of the chara bind 1:1 to the exec'd
     * spawns in table order (the boot sizes the instance count from the
     * spawn census); the ANM state is per-instance, the skin arrays
     * are shared) */
    for (int s = 0; s < md->nSpawnInst && bound < ANM_MAX_INSTANCES; s++) {
        const Sh1xSpawnInst *si = &md->spawnInst[s];
        if (!si->taken) continue;
        int instIdx = -1;
        for (int k = 0; k < g_anmInstCount; k++) {
            if (g_anmInsts[k].c->charaId == si->charaId &&
                !g_anmInsts[k].hasSpawn && g_anmInsts[k].dmsIdx < 0) {
                instIdx = k;
                break;
            }
        }
        if (instIdx < 0) continue;
        AnmCharaInst *inst = &g_anmInsts[instIdx];
        inst->hasSpawn = 1;
        inst->spawnX = si->x;
        inst->spawnZ = si->z;
        inst->spawnFloorY = -g_mapdataPlaneY;   /* GLB y-up -> engine y-down */
        inst->spawnRotDeg = si->rotDeg;
        bound++;
    }
    return bound;
}

static void sh1_anm_dump_close(void);
static void sh1_anm_dump_open(const char *path) {
    if (g_anmDump) fclose(g_anmDump);
    g_anmDump = fopen(path, "w");
    if (!g_anmDump) {
        LOG_ERR("cannot write %s\n", path);
        return;
    }
    g_anmTick = 0;
    fprintf(g_anmDump, "# W94-F2 the ANM bone-matrix dump — one row per "
            "(tick x chara x bone), the LOCAL bone coords (Anim_BonesUpdate\n");
    fprintf(g_anmDump, "# products: t Q8 meters, m Q12 — anim.c:71-179). "
            "frame,chara,inst,bone,parent,rotIdx,traIdx,t0,t1,t2,"
            "m00..m22\n");

    /* the dump outlives every exit path (the shot exit, the live window,
     * the benchmark) - close at exit, the --cam-dump practice */
    atexit(sh1_anm_dump_close);
}

/* idempotent: the dump's own atexit registration AND sh1_chara_shutdown
 * (also atexit) both land here — print only when a row set was actually
 * flushed (the second call would double-report otherwise) */
static void sh1_anm_dump_close(void) {
    if (g_anmDump) {
        fclose(g_anmDump);
        g_anmDump = NULL;
        LOG_INFO("anm-dump: wrote the bone-matrix audit\n");
    }
}

/* the chara shutdown (atexit from sh1_chara_add's first use): frees the
 * ANM buffers + the skin arrays — sh1_anm_free's only owner */
static void sh1_chara_shutdown(void) {
    for (int i = 0; i < g_anmCharaCount; i++) {
        AnmChara *c = &g_anmCharas[i];
        if (c->hasAnm) sh1_anm_free(&c->anm);
        /* W110: the embedded anmRaw is freed HERE only when the ANM never
         * took it (the bind-pose fallback); once loaded the Sh1Anm owns
         * the buffer and c->anmRaw was nulled at the handoff */
        free(c->anmRaw);
        c->anmRaw = NULL;
        c->anmRawSize = 0;
        /* W134-A3 (RC-2): the alias sets' OWN parses — each Sh1Anm owns
         * its decoded anmRaw buffer (sh1_anm_load_buf's ownership law) */
        for (int k = 0; k < c->aliasSetCount; k++)
            sh1_anm_free(&c->aliasSets[k].anm);
        c->aliasSetCount = 0;
        c->aliasRowCount = 0;
        c->curSet = -1;
        /* the decoded map-ANM payloads (the W113 embed's own bytes — the
         * per-chara ASSIGNED a->mapBuf copies free through sh1_anm_free;
         * these decoded originals are the chara's own) */
        for (int k = 0; k < c->mapCount; k++)
            free(c->mapBytes[k]);
        c->mapCount = 0;
        free(c->ibm);
        free(c->bindPos);
        free(c->bindNrm);
        free(c->joint);
    }
    sh1_anm_dump_close();
}
