/* ==================================================================== */
/* W80 — THE DMS CUTSCENE SYSTEM                                          */
/*                                                                        */
/* The verbatim port of silent-hill-decomp src/bodyprog/chara/dms.c +     */
/* include/bodyprog/formats/dms.h (the .DMS camera/actor-keyframe         */
/* container of every scripted cutscene), plus the PoC player that        */
/* rides the CUTSCENE_LOADER_DESIGN.md §4/§6 contract: the engine reads    */
/* the rip's ANIM folder .DMS files DIRECTLY (no SH1X schema change — the design      */
/* doc's "the PoC operates directly here / ANIM/OPEN.DMS parsed by the    */
/* dms.c port" architecture).                                            */
/*                                                                        */
/* What a DMS is (validated on all 44 rip files): a 44-byte header        */
/* (segments @0x08 REL, origin Q23.8 meters @0x0C, characterEntries        */
/* @0x18 REL, the camera entry "%CAM" INLINE @0x1C), s_DmsEntry[16]      */
/* (s16 keyframeCount, u8 holdRangeCount, name[4], holdRanges REL,        */
/* keyframes REL), s_DmsSegment[4] (startFrameIdx, frameCount @30fps),    */
/* s_DmsHoldRange[6] (startFrameIdx, endFrameIdx, keyframeIdx — the       */
/* playback-frame compression: frames inside a range FREEZE at the        */
/* mapped keyframe and cost zero timeline frames),                        */
/* s_DmsKeyframeCharacter[12] (position Q7.8, rotation Q3.12) and         */
/* s_DmsKeyframeCamera[16] (positionTarget Q7.8, lookAtTarget Q7.8,       */
/* unusedAngle q3_12, projectionDistance — the raw GTE screen distance    */
/* SetGeomScreen consumes, 224 = the 53.1301 deg NTSC default).            */
/*                                                                        */
/* The playback pipeline is the decomp's own integer Q19.12 math           */
/* VERBATIM (dms.c:54-323), cited per function; Q12_MULT_PRECISE is the    */
/* fixed_point.h 64-bit-intermediate form, Q12_ANGLE_NORM_S the            */
/* <<20>>20 sign-extend.                                                  */
/* ==================================================================== */

/* ---- the Q12 primitives (fixed_point.h, verbatim semantics) ----------- */
#define DMS_Q12_SHIFT 12
#define DMS_Q12(x) ((int32_t)((x) * (float)(1 << DMS_Q12_SHIFT)))
#define DMS_Q12_MULT_PRECISE(a, b) \
    ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> DMS_Q12_SHIFT))
#define DMS_Q12_FRACT(x) ((x) & 0xFFF)
#define DMS_Q8_TO_Q12(x) ((int32_t)((uint32_t)(x) << (DMS_Q12_SHIFT - 8)))
/* ^ VERBATIM Q8_TO_Q12 (fixed_point.h:359) is ((x) << 4); the uint32_t cast
 * only spells the MIPS sll wrap the host compiler would do anyway — the
 * shift of a NEGATIVE Q8 position (a camera below the origin) is UB in
 * ISO C, and the bit pattern is identical mod 2^32 (UBSan-clean). */
#define DMS_FP_FROM(x, shift) ((x) >> (shift))
/* W81-a3: the engine's s32 add wraps on MIPS (dms.c:115-117/164-171 compute
 * kf + origin in int); the uint32_t intermediate spells that wrap without the
 * ISO-C signed-overflow UB — same idiom as DMS_Q8_TO_Q12/Q12_ANGLE_NORM_S. A
 * hostile file with origin near INT32_MAX would otherwise trip UBSan
 * (verified: origin.vz = 0x7FFFFFFF + a positive kf raised "signed integer
 * overflow" at the old `pos[i] + d->origin[i]` sites). */
#define DMS_S32_ADD(a, b) ((int32_t)((uint32_t)(a) + (uint32_t)(b)))
#define DMS_Q12_ANGLE_NORM_S(angle) \
    ((int32_t)((((uint32_t)(angle)) & 0xFFFu) << 20) >> 20)
/* ^ VERBATIM Q12_ANGLE_NORM_S (fixed_point.h:489) is (((angle) << 20) >> 20)
 * — on the s32 target the <<20 DISCARDS the high bits and the >>20
 * sign-extends from bit 11, i.e. the effective semantics are
 * sext12(angle & 0xFFF): +2048 wraps to -2048 (the engine's own
 * +180deg/-180deg seam — AMUSE1 HERO ary sits exactly on it; verified
 * by dms_crosscheck.py's exact-32-bit Python model). The uint32_t mask
 * spells the same wrap without the ISO-C UB of shifting a negative/
 * overflowing int left. */
/* g_DeltaTime at the in-game rate: the engine ticks at up to 60 Hz
 * (variable timestep, data.h:62: TICKS_PER_SECOND 60), so one tick is
 * H_BLANKS_PER_TICK = 15780/60 = 263 hblanks (game_main.c:131, the
 * decomp's own "// 263") -> per-tick g_DeltaTime = Q12_MULT(263, 1063)
 * >> 12 = 68 (game_main.c:292; the 1063 scale at :134). The PoC's 30 Hz
 * tick is TWO engine ticks = 526 hblanks -> Q12_MULT(526, 1063) >> 12
 * = 136 (DMS_DT_Q12(1/30), TO_FIXED truncation). The stall cap is 4
 * TICKS: H_BLANKS_PER_FRAME_MIN = 15780/(60/4) = 1052 (game_main.c:129,
 * :133; the vCount clamp at :287) -> 1052*1063>>12 = 273, the v43
 * E-09-4 stall rung; the PoC mirrors the full 68/136/204/273 ladder
 * (sh1_main.c's per-step cadence walk). */
#define DMS_DT_Q12(dt) ((int32_t)((dt) * (float)(1 << DMS_Q12_SHIFT)))

typedef enum {
    DmsSegmentState_Interpolating = 0,
    DmsSegmentState_SingleFrame,
    DmsSegmentState_Ending
} e_DmsSegmentState;

/* ---- the on-disc view (offsets stay FILE-relative, exactly as stored —
 * the decomp relocates them with Dms_HeaderFixOffsets into FS_BUFFER_n;
 * the PoC never mutates the file) -------------------------------------- */
typedef struct {
    int32_t startFrameIdx, frameCount;    /* s_DmsSegment */
} DmsSegment;

typedef struct {
    int32_t startFrameIdx, endFrameIdx, keyframeIdx;  /* s_DmsHoldRange */
} DmsHoldRange;

typedef struct {
    int32_t  keyframeCount;               /* s_DmsEntry.keyframeCount       */
    int32_t  holdRangeCount;              /* s_DmsEntry.holdRangeCount      */
    char     name[5];                     /* s_DmsEntry.name[4] + NUL       */
    uint32_t holdOff;                     /* s_DmsEntry.holdRanges (REL)    */
    uint32_t kfOff;                       /* s_DmsEntry.keyframes (REL)    */
} DmsEntryView;

#define DMS_MAX_CHARAS 16
#define DMS_MAX_SEGS   64

typedef struct {
    uint8_t *buf;                         /* the whole file (malloc'd)       */
    size_t   size;
    int32_t  origin[3];                   /* s_DmsHeader.origin, Q23.8 raw   */
    DmsSegment segs[DMS_MAX_SEGS];       /* parsed copies                   */
    int        segCount;
    DmsEntryView charas[DMS_MAX_CHARAS]; /* characterEntries (capped)       */
    int        charaCount;
    DmsEntryView camera;                 /* the INLINE cameraEntry "%CAM"   */
    int32_t   totalFrames;               /* last segment end (playback fr)  */
    char      path[512];
} Sh1Dms;

/* 64-bit-safe file-bounds check: off + need <= size WITHOUT the 32-bit
 * wrap the naive `off + n*elem > size` test suffers (the on-disc REL
 * offsets are u32 — a garbage file can carry 0xFFFFFFFF, which wraps the
 * 32-bit sum to a small value and PASSES; found by `--cutscene
 * HB_BASE.ANM` segfault at W80 verification: its ANM header bytes decode
 * as segments @0xFFFFFFFF + 68 -> 67). */
static int dms_fits(uint32_t off, size_t need, size_t size) {
    return (size_t)off <= size && need <= size - (size_t)off;
}

static void dms_entry_view_init(DmsEntryView *e, const uint8_t *buf, size_t size,
                               uint32_t entryOff, int isCamera) {
    memset(e, 0, sizeof(*e));
    e->keyframeCount = (int16_t)(buf[entryOff] | (buf[entryOff + 1] << 8));
    e->holdRangeCount = buf[entryOff + 2];
    memcpy(e->name, buf + entryOff + 4, 4);
    e->name[4] = 0;
    e->holdOff = buf[entryOff + 8] | (buf[entryOff + 9] << 8) |
                 ((uint32_t)buf[entryOff + 10] << 16) |
                 ((uint32_t)buf[entryOff + 11] << 24);
    e->kfOff = buf[entryOff + 12] | (buf[entryOff + 13] << 8) |
               ((uint32_t)buf[entryOff + 14] << 16) |
               ((uint32_t)buf[entryOff + 15] << 24);
    (void)size; (void)isCamera;
}

/* ---- W114-R2: the GLB-ONLY source — the DMS bytes + the driver table
 * from the ROOM GLB's embed (the owner's law, verbatim: "the DMS bytes
 * into the room GLBs (the room GLB = the only file for its cutscenes —
 * the law's room half)" + "The DMS cutscene driver tables as GLB
 * extras"). The loose input/anim .DMS files are the FALLBACK only — the
 * exact structure of W113's map-ANM law (sh1_anm.c's sh1_anm_player_
 * map_load_glb: the CHARA GLB's extras.chara.mapAnims[] embed FIRST, the
 * 3-dir file probe the legacy fallback; here it is the ROOM GLB's
 * scenes[0].extras.SH1X.cutscenes.<NAME> embed).
 *
 * The engine's own load path the embed replaces: Fs_QueueStartRead
 * (FILE_ANIM_<NAME>_DMS, FS_BUFFER_n) at the driver's boot site (e.g.
 * src/maps/map0_s00/map0_s00_2.c:109 Fs_QueueStartRead(FILE_ANIM_OPEN_
 * DMS, FS_BUFFER_16); include/main/file_enum.USA.inc:149 —
 * FILE_ANIM_OPEN_DMS = 147, the file index)
 * then Dms_HeaderFixOffsets (src/bodyprog/chara/dms.c:16) — the PoC
 * ports the async queue as a synchronous read of the SAME bytes from
 * the embed (tools/glb_dms_embed.py; each node's .law note carries the
 * file's own boot-site citation). */

/* the DMS name -> AUTHORED ROOM map — the W93-D law (package_release.
 * sh's RUN_CUTSCENES derivation, the decomp-proven rule): the DMS's own
 * camera POSITION extent midpoint -> the 40 m cell (terrain.h
 * CHUNK_SIZE / world_map.c ConvertHexToS8) + the overlay's dominant
 * area tag (tools/room_env_table.json) -> the room whose name encodes
 * the cell (OPEN.DMS -> THRFF03, MapEvent_CutsceneOpening's map0_s00
 * cell (-1,3); CAFE.DMS -> THR0006; 44 files -> 28 rooms). Build-time
 * provenance data — the same class as the compiled driver table
 * (k_dmsTabFiles, generated from tools/room_cutscene_table.json);
 * tools/tests/dms_glb_test.py re-derives the map at test time and
 * refuses drift. */
static const struct { const char *name; const char *room; } k_dmsRoom[] = {
    { "AMUSE1",  "APU0002"  }, { "PARK",    "APU0002"  },
    { "AMUSE2",  "APUFFFF"  }, { "AMUSE2B", "APUFFFF"  },
    { "LOOKAR",  "APUFFFF"  }, { "CHRC",    "ER0000"   },
    { "SQSU",    "ER0001"   }, { "HSPTL6",  "ER00FC"   },
    { "KITCHEN1", "ER00FE"  }, { "GARAGE1", "ER0200"   },
    { "ENDAA",   "ER02FC"   }, { "ENDBA",   "ER02FC"   },
    { "HALLWAY", "ER02FD"   }, { "POOL1",   "ER0300"   },
    { "ENDAB",   "ER03FD"   }, { "ENDBB",   "ER03FD"   },
    { "ENDC",    "ER03FD"   }, { "LAST12",  "ER03FD"   },
    { "LAST3",   "ER03FD"   }, { "LAST4",   "ER03FD"   },
    { "LAST5",   "ER03FD"   }, { "HIDDEN1", "ER03FE"   },
    { "AQRM",    "ER0401"   }, { "AQSH1",   "ER0401"   },
    { "NURSE2",  "ER04FD"   }, { "NURSE1",  "ERFBFC"   },
    { "DRIVR",   "ERFEFC"   }, { "SIP",     "ERFF01"   },
    { "UFO4",    "ERFF01"   }, { "HP1F03",  "HP0202"   },
    { "HSPTL2",  "HP0202"   }, { "HSPTL3",  "HU0103"   },
    { "HSPTL4",  "HU0103"   }, { "HSPTL5",  "HU0103"   },
    { "DWSTWY",  "HU0303"   }, { "UFO3",    "RSRFCFF"  },
    { "UFO5",    "RSU01FF"  }, { "RSU",     "RSUFF05"  },
    { "LOCKER",  "SCFE00"   }, { "UFO2",    "SPU03FF"  },
    { "UFO1",    "SUFFFF"   }, { "CAFE",    "THR0006"  },
    { "CAFE2",   "THR0006"  }, { "OPEN",    "THRFF03"  },
};

/* the room-GLB search dirs, first hit wins: the PoC corpus (glbs_all),
 * the legacy set (glbs), the release package's staging root (input — the
 * zips stage the authored rooms there, RUN_CUTSCENE's input/THRFF03.
 * glb), and the CWD. */
static const char *k_dmsGlbDirs[] = { "glbs_all", "glbs", "input", "." };

/* W118-P1b: the BOOTED room GLB's own directory (the W115 accessor —
 * sh1_main.c:231 sh1_main_glb_dir, the same third search dir the audio
 * corpus scan and the --cutscene auto-actor probe ride). The loader
 * probes it BEFORE the fixed dirs so the owner's GLB-only law holds
 * from ANY CWD: the booted room GLB is the only file needed for its
 * cutscenes (the booted GLB itself whenever the booted room is the
 * cutscene's authored room — the corpus's own embed law — and the
 * authored room's GLB staged beside the booted one for a foreign boot). */
extern const char *sh1_main_glb_dir(void);
/* W143 (the owner's log prune): the verbose tier accessor (sh1_main.c). */
#include "sh1_log.h" /* W155: the canonical log law */
extern int sh1_log_verbose(void);

/* W143 (the owner's log prune): the per-step walk trace gate — default
 * OFF; rides --verbose/-v (FOGPOC_VERBOSE) or the FOGPOC_CUTTRACE family.
 * The once-per-milestone prints (arm censuses, container swaps, the END
 * cluster, the DEFAULT clause) stay at the default tier. */
static int sh1_dms_step_trace(void) {
    static int s_on = -1;
    if (s_on < 0)
        s_on = sh1_log_verbose() || (getenv("FOGPOC_CUTTRACE") != NULL);
    return s_on;
}

/* the base-name law the driver attach + the audio arm share
 * (sh1_dms_driver_attach / sh1_audio_cutscene_arm): the UPPER-CASED
 * stem — every path form keys the same cutscene ("OPEN", "open.dms",
 * "input/anim/OPEN.DMS" and the GLB label "glbs_all/THRFF03.glb/OPEN"). */
static void dms_base_name(const char *path, char *out, size_t cap) {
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

/* the room GLB's embed node for a cutscene name (scenes[0].extras.SH1X.
 * cutscenes.<NAME>); opens the authored room's GLB (the map row + the
 * dir probe — W118-P1b: the BOOTED GLB's own dir FIRST, then the fixed
 * dirs) and returns the node with the Glb held OPEN for the
 * caller's string reads (the JValue tree is the Glb's — close after
 * consuming). NULL = no embed anywhere (the loose file stands). */
static const JValue *dms_glb_node(const char *name, Glb *g,
                                  char *glbPathOut, size_t cap) {
    const char *room = NULL;
    for (int i = 0; i < (int)(sizeof(k_dmsRoom) / sizeof(k_dmsRoom[0])); i++)
        if (!strcmp(k_dmsRoom[i].name, name)) {
            room = k_dmsRoom[i].room;
            break;
        }
    if (!room) return NULL;
    /* W118-P1b: the dir probe list — the BOOTED GLB's own dir FIRST
     * (sh1_main_glb_dir — the owner's law: the booted room GLB serves
     * its cutscenes from ANY CWD, never the loose input/anim file nor
     * a hard failure), then the fixed dirs, deduped (the bootDir's
     * relative form can BE one of them, e.g. --glb glbs_all/X.glb). */
    const char *bootDir = sh1_main_glb_dir();
    const char *dirs[6];
    int nd = 0;
    if (bootDir && bootDir[0] && strcmp(bootDir, ".") != 0)
        dirs[nd++] = bootDir;
    for (int d = 0; d < (int)(sizeof(k_dmsGlbDirs) / sizeof(k_dmsGlbDirs[0])); d++) {
        int dup = 0;
        for (int e = 0; e < nd; e++)
            if (!strcmp(dirs[e], k_dmsGlbDirs[d])) { dup = 1; break; }
        if (!dup) dirs[nd++] = k_dmsGlbDirs[d];
    }
    for (int d = 0; d < nd; d++) {
        char cand[600];
        snprintf(cand, sizeof(cand), "%s/%s.glb", dirs[d], room);
        if (!glb_open(g, cand)) continue;
        const JValue *scenes = jarr(g->json, "scenes");
        const JValue *scene0 = jat(scenes, 0);
        const JValue *ex = scene0 ? jget(scene0, "extras") : NULL;
        const JValue *sh = ex ? jget(ex, "SH1X") : NULL;
        const JValue *cs = sh ? jget(sh, "cutscenes") : NULL;
        const JValue *node = cs ? jget(cs, name) : NULL;
        if (node && node->type == JV_OBJ) {
            snprintf(glbPathOut, cap, "%s", cand);
            return node;
        }
        glb_close(g);   /* an embed-less/pre-embed GLB — next dir */
    }
    return NULL;
}

/* W114 primary: the embed PROBE for the --cutscene-mode NAME resolver
 * (sh1_main.c's W95-P4b disk-only probe's GLB fallback — the W114-R2
 * REMAINS item). TRUE = some staged room GLB carries scenes[0].extras.
 * SH1X.cutscenes.<NAME> (the authored room per k_dmsRoom), so the caller
 * may hand the bare NAME to sh1_dms_load — its GLB-first route (the
 * W114-R2 law) serves the payload with NO loose file on disk. The name
 * is upper-cased here (the k_dmsRoom keys + the base-name law). */
static int sh1_dms_glb_has(const char *name) {
    if (!name || !name[0]) return 0;
    char up[64];
    size_t n = 0;
    for (; name[n] && n < sizeof(up) - 1; n++)
        up[n] = (char)toupper((unsigned char)name[n]);
    up[n] = 0;
    if (n < 1) return 0;
    Glb g;
    char glbPath[600];
    const JValue *node = dms_glb_node(up, &g, glbPath, sizeof(glbPath));
    if (!node) return 0;
    glb_close(&g);
    return 1;
}

/* the shared parse + validate — the GLB payload and the loose file land
 * here with the SAME law (the %CAM format gate, the caps, the
 * bounds-checked offset chains; every refusal is a clean loud message,
 * never a crash — the camera_roads.py parse_dms discipline). Takes
 * ownership of buf (frees it on every refusal path). d->path = label. */
static int sh1_dms_parse_buf(Sh1Dms *d, uint8_t *buf, size_t sz,
                             const char *label) {
    memset(d, 0, sizeof(*d));
    snprintf(d->path, sizeof(d->path), "%s", label);
    d->buf = buf;
    d->size = sz;
    const uint8_t *b = d->buf;
    if (sz < 0x2C) {
        free(d->buf); d->buf = NULL;
        LOG_ERR("cutscene: %s: not a DMS file (%zu B < the 44 B "
                "header + inline camera entry)\n", d->path, sz);
        return 0;
    }

    /* the inline camera entry is tagged "%CAM" (dms.h:36 name[4] — every
     * one of the 44 rip files carries it at 0x1C+4): the cheap format
     * gate that rejects ANMs/other binaries with a CLEAN error. The tag
     * is copied out BEFORE the free (the message must not read the
     * freed buffer). */
    char camTag[5];
    memcpy(camTag, b + 0x1C + 4, 4);
    camTag[4] = 0;
    if (memcmp(camTag, "%CAM", 4) != 0) {
        free(d->buf); d->buf = NULL;
        LOG_ERR("cutscene: %s: not a DMS file (the inline camera "
                "entry tag is '%s', expected \"%%CAM\")\n", d->path, camTag);
        return 0;
    }
    int chrN = b[1], segN = b[2];
    if (chrN > DMS_MAX_CHARAS) {
        free(d->buf); d->buf = NULL;
        LOG_ERR("cutscene: %s: %d character entries (cap %d)\n",
                d->path, chrN, DMS_MAX_CHARAS);
        return 0;
    }
    if (segN > DMS_MAX_SEGS) {
        free(d->buf); d->buf = NULL;
        LOG_ERR("cutscene: %s: %d segments (cap %d)\n",
                d->path, segN, DMS_MAX_SEGS);
        return 0;
    }
    uint32_t segOff = b[8] | (b[9] << 8) | ((uint32_t)b[10] << 16) |
                      ((uint32_t)b[11] << 24);
    if (!dms_fits(segOff, 4u * (size_t)segN, d->size)) {
        free(d->buf); d->buf = NULL;
        LOG_ERR("cutscene: %s: %d segments @0x%x overrun the %zu B file\n",
                d->path, segN, segOff, d->size);
        return 0;
    }
    uint32_t ceOff = b[24] | (b[25] << 8) | ((uint32_t)b[26] << 16) |
                     ((uint32_t)b[27] << 24);
    if (!dms_fits(ceOff, 16u * (size_t)chrN, d->size)) {
        free(d->buf); d->buf = NULL;
        LOG_ERR("cutscene: %s: %d character entries @0x%x overrun the "
                "%zu B file\n", d->path, chrN, ceOff, d->size);
        return 0;
    }
    for (int i = 0; i < 3; i++)
        d->origin[i] = (int32_t)(b[12 + 4 * i] | (b[13 + 4 * i] << 8) |
                       ((uint32_t)b[14 + 4 * i] << 16) |
                       ((uint32_t)b[15 + 4 * i] << 24));
    d->segCount = segN;
    d->totalFrames = 0;
    for (int i = 0; i < segN; i++) {
        int32_t s = (int16_t)(b[segOff + 4 * i] | (b[segOff + 4 * i + 1] << 8));
        int32_t c = (int16_t)(b[segOff + 4 * i + 2] | (b[segOff + 4 * i + 3] << 8));
        d->segs[i].startFrameIdx = s;
        d->segs[i].frameCount = c;
        int32_t end = s + c;
        if (end > d->totalFrames) d->totalFrames = end;
    }
    /* the camera entry is INLINE at 0x1C (dms.h:63 — a value member of the
     * header, not a pointer); its own holdRanges/keyframes are REL offsets */
    dms_entry_view_init(&d->camera, b, d->size, 0x1C, 1);
    d->charaCount = chrN;
    for (int i = 0; i < chrN; i++)
        dms_entry_view_init(&d->charas[i], b, d->size, ceOff + 16u * (uint32_t)i, 0);
    /* validate every entry's arrays fit the file (kf 12 B chara / 16 B cam) */
    const DmsEntryView *all[DMS_MAX_CHARAS + 1];
    int nAll = 0;
    all[nAll++] = &d->camera;
    for (int i = 0; i < chrN; i++) all[nAll++] = &d->charas[i];
    for (int i = 0; i < nAll; i++) {
        const DmsEntryView *e = all[i];
        if (e->keyframeCount < 1) {
            /* every real entry has >= 1 keyframe (corpus min = 1); 0 would
             * make the kf_idx_get clamp produce -1 and read BEFORE kfOff. */
            free(d->buf); d->buf = NULL;
            LOG_ERR("cutscene: %s: entry '%s' has %d keyframes "
                    "(corpus min is 1)\n", d->path, e->name, e->keyframeCount);
            return 0;
        }
        if (!dms_fits(e->holdOff, 6u * (size_t)e->holdRangeCount, d->size)) {
            free(d->buf); d->buf = NULL;
            LOG_ERR("cutscene: %s: entry '%s' hold ranges @0x%x overrun "
                    "the %zu B file\n", d->path, e->name, e->holdOff, d->size);
            return 0;
        }
        int kfSz = (i == 0) ? 16 : 12;   /* [0] is the camera (16 B kf) */
        if (!dms_fits(e->kfOff, (size_t)kfSz * (size_t)e->keyframeCount,
                      d->size)) {
            free(d->buf); d->buf = NULL;
            LOG_ERR("cutscene: %s: entry '%s' keyframes @0x%x overrun "
                    "the %zu B file\n", d->path, e->name, e->kfOff, d->size);
            return 0;
        }
    }
    LOG_INFO("[cutscene] %s: %d segments, %d playback frames (%.2f s @30), "
           "origin (%.2f, %.2f, %.2f) m (engine Y-down), camera %d kf / %d holds, "
           "%d actor%s:",
           d->path, d->segCount, d->totalFrames, d->totalFrames / 30.0,
           d->origin[0] / 256.0, d->origin[1] / 256.0, d->origin[2] / 256.0,
           d->camera.keyframeCount, d->camera.holdRangeCount, chrN,
           chrN == 1 ? "" : "s");
    for (int i = 0; i < chrN && sh1_log_verbose(); i++)
        printf(" %s(%d kf/%d holds)", d->charas[i].name,
               d->charas[i].keyframeCount, d->charas[i].holdRangeCount);
    printf("\n");
    return 1;
}

/* W114-R2: the GLB-FIRST load — the byte-exact payload from the authored
 * room's GLB embed. Returns 1 with d parsed; 0 = no embed (or an embed
 * that failed validation — the loud note, then the loose file fallback). */
static int sh1_dms_load_glb(Sh1Dms *d, const char *name) {
    if (!name || !name[0]) return 0;
    Glb g;
    char glbPath[600];
    const JValue *node = dms_glb_node(name, &g, glbPath, sizeof glbPath);
    if (!node) return 0;   /* no embed — the loose file stands */
    int ok = 0;
    const char *b64 = jstr(node, "dmsBytes", NULL);
    int need = jint(node, "dmsSize", -1);
    if (!b64 || !b64[0]) {
        LOG_ERR("[cutscene] %s: the room GLB %s embed carries no "
                "dmsBytes — the loose file fallback stands\n", name, glbPath);
    } else if (need < 0x2C) {
        LOG_ERR("[cutscene] %s: the room GLB %s embed dmsSize %d is "
                "not a DMS (the embed is INVALID) — the loose file "
                "fallback stands\n", name, glbPath, need);
    } else {
        uint8_t *raw = (uint8_t *)malloc((size_t)need);
        if (!raw) {
            LOG_ERR("cutscene: out of memory\n");
        } else {
            int nb = sh_b64_decode(b64, raw, need);
            if (nb != need) {
                free(raw);
                LOG_ERR("[cutscene] %s: the room GLB %s embed "
                        "dmsBytes decodes to %d B (dmsSize %d) — the embed "
                        "is INVALID, the loose file fallback stands\n",
                        name, glbPath, nb, need);
            } else {
                /* the label: the room GLB path + the NAME — the base-name
                 * law (dms_base_name / the driver attach / the audio arm)
                 * keys "OPEN" off it, and the ".glb/" form routes the
                 * driver attach's own GLB-first read. 672 = the glbPath
                 * cap (600) + '/' + the name cap (63) + the NUL (8 slack
                 * for the 512-bounded d->path copy below). */
                char label[672];
                snprintf(label, sizeof(label), "%s/%s", glbPath, name);
                ok = sh1_dms_parse_buf(d, raw, (size_t)nb, label);
                if (ok)
                    LOG_INFO("[cutscene] %s: served from the ROOM GLB embed "
                           "(scenes[0].extras.SH1X.cutscenes.%s: %d B, "
                           "dmsSha256-verified at embed time) — the law's "
                           "room half (W114-R2)\n", name, name, nb);
            }
        }
    }
    glb_close(&g);
    return ok;
}

/* Load + validate one DMS. Bounds-checked with clean errors (never a
 * crash, never a traceback — the camera_roads.py parse_dms discipline).
 * Every one of the 44 rip files passes: each offset chain closes at
 * exactly EOF (see cutscene_findings.md §2). W114-R2 (the owner's law):
 * the ROOM GLB's embed FIRST — the room GLB = the only file for its
 * cutscenes; the loose input/anim file is the fallback (the W113
 * map-ANM law's structure, mirrored). */
static int sh1_dms_load(Sh1Dms *d, const char *path) {
    char base[64];
    dms_base_name(path, base, sizeof(base));
    if (base[0] && sh1_dms_load_glb(d, base))
        return 1;
    FILE *f = fopen(path, "rb");
    if (!f) {
        LOG_ERR("cutscene: cannot open %s (the room GLB embed for "
                "'%s' was not found either — the BOOTED GLB's own dir, "
                "then glbs_all/glbs/input/. were probed)\n", path, base);
        return 0;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0x2C) { fclose(f); LOG_ERR("cutscene: %s: not a DMS file "
            "(%ld B < the 44 B header + inline camera entry)\n", path, sz); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); LOG_ERR("cutscene: out of memory\n"); return 0; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f); free(buf);
        LOG_ERR("cutscene: %s: short read\n", path); return 0;
    }
    fclose(f);
    return sh1_dms_parse_buf(d, buf, (size_t)sz, path);
}

static void sh1_dms_free(Sh1Dms *d) {
    free(d->buf);
    d->buf = NULL;
}

/* ---- the verbatim sampling pipeline (dms.c:54-323: the transform
 * getters :54-218 + the segment/interp/hold-range samplers :220-323) --- */

/* dms.c:285-318 — walk the hold ranges: freeze inside, compress after. */
static int32_t dms_keyframe_idx_get(int32_t frameIdx, const DmsEntryView *e,
                                    const uint8_t *buf) {
    int32_t keyframeIdx = frameIdx;
    for (int32_t i = 0; i < e->holdRangeCount; i++) {
        const uint8_t *p = buf + e->holdOff + 6u * (uint32_t)i;
        int32_t s = (int16_t)(p[0] | (p[1] << 8));
        int32_t t = (int16_t)(p[2] | (p[3] << 8));
        int32_t k = (int16_t)(p[4] | (p[5] << 8));
        if (frameIdx < s) break;
        if (frameIdx <= t) { keyframeIdx = k; break; }
        keyframeIdx -= t - s;
    }
    if (keyframeIdx < 0) keyframeIdx = 0;
    if (keyframeIdx > e->keyframeCount - 1) keyframeIdx = e->keyframeCount - 1;
    return keyframeIdx;
}

/* dms.c:256-283 — Interpolating / SingleFrame / Ending at the segment ends. */
static e_DmsSegmentState dms_segment_state_get(int32_t timeQ12, const Sh1Dms *d) {
    int32_t frameIdx = DMS_FP_FROM(timeQ12, DMS_Q12_SHIFT);
    for (int i = 0; i < d->segCount; i++) {
        int32_t end = d->segs[i].startFrameIdx + d->segs[i].frameCount;
        if (frameIdx != end - 1) continue;
        return d->segs[i].frameCount > 1 ? DmsSegmentState_Ending
                                         : DmsSegmentState_SingleFrame;
    }
    return DmsSegmentState_Interpolating;
}

/* dms.c:220-254 — the playback frame -> keyframe pair + alpha. */
static void dms_keyframe_interp_get(int32_t *prevKeyframeIdx, int32_t *nextKeyframeIdx,
                                    int32_t *alphaQ12, int32_t timeQ12,
                                    const DmsEntryView *e, const Sh1Dms *d) {
    int32_t prevFrameIdx = 0, nextFrameIdx = 0;
    switch (dms_segment_state_get(timeQ12, d)) {
    case DmsSegmentState_Interpolating:
        prevFrameIdx = DMS_FP_FROM(timeQ12, DMS_Q12_SHIFT);
        nextFrameIdx = prevFrameIdx + 1;
        *alphaQ12 = DMS_Q12_FRACT(timeQ12);
        break;
    case DmsSegmentState_SingleFrame:
        prevFrameIdx = DMS_FP_FROM(timeQ12, DMS_Q12_SHIFT);
        nextFrameIdx = prevFrameIdx;
        *alphaQ12 = 0;
        break;
    case DmsSegmentState_Ending:
        prevFrameIdx = DMS_FP_FROM(timeQ12, DMS_Q12_SHIFT) - 1;
        nextFrameIdx = prevFrameIdx + 1;
        *alphaQ12 = DMS_Q12_FRACT(timeQ12) + DMS_Q12(1.0f);
        break;
    }
    *prevKeyframeIdx = dms_keyframe_idx_get(prevFrameIdx, e, d->buf);
    *nextKeyframeIdx = dms_keyframe_idx_get(nextFrameIdx, e, d->buf);
}

/* dms.c:320-323 — normalized Q3.12 shortest-arc lerp. */
static int32_t dms_angle_lerp(int32_t from, int32_t to, int32_t alphaQ12) {
    int32_t d = to - from;
    d = DMS_Q12_ANGLE_NORM_S(d);
    return DMS_Q12_ANGLE_NORM_S(DMS_Q12_MULT_PRECISE(d, alphaQ12) + from);
}

static int16_t dms_rd_s16(const uint8_t *p, int i) {
    const uint8_t *q = p + 2 * i;
    return (int16_t)(q[0] | (q[1] << 8));
}

/* W81-a3: the decomp's interpolate results are STORED through the s16 fields
 * of s_DmsKeyframeCharacter/s_DmsKeyframeCamera (SVECTOR3, types.h:55-60;
 * projectionDistance is q3_12 = s16, types.h:20) — i.e. every result is
 * truncated to s16 on the way out (dms.c:130-137/204-215 assign the lerped
 * int into those fields). For in-range values this is a no-op (Interpolating
 * stays inside [min(a,c), max(a,c)] ⊂ s16); only the Ending-state
 * extrapolation (alpha ∈ (4096, 8191]) can exceed s16 and then the engine
 * WRAPS — the uint16_t intermediate spells that wrap without the ISO-C
 * out-of-range-conversion UB, same idiom as DMS_Q8_TO_Q12 above. Verified
 * byte-identical on OPEN/AMUSE1/PARK (the 3-file corpus never overflows). */
#define DMS_S16_STORE(v) ((int32_t)(int16_t)(uint16_t)(v))

/* dms.c:125-138 — the character keyframe lerp (Q8 positions, Q3.12 rot). */
static void dms_character_keyframe_interpolate(int32_t posOut[3], int32_t rotOut[3],
                                               const uint8_t *k0, const uint8_t *k1,
                                               int32_t alphaQ12) {
    for (int i = 0; i < 3; i++) {
        int32_t a = dms_rd_s16(k0, i), c = dms_rd_s16(k1, i);
        posOut[i] = DMS_S16_STORE(a + DMS_Q12_MULT_PRECISE(c - a, alphaQ12));
        int32_t ra = dms_rd_s16(k0, 3 + i), rc = dms_rd_s16(k1, 3 + i);
        rotOut[i] = dms_angle_lerp(ra, rc, alphaQ12);
    }
}

/* dms.c:95-123 — Dms_CharacterTransformGetByIdx: the actor's world TRS.
 * pos out Q19.12 meters (engine Y-down), rot Q3.12. */
static void dms_character_transform_get_by_idx(int32_t posQ12[3], int32_t rotQ12[3],
                                               int charaIdx, int32_t timeQ12,
                                               const Sh1Dms *d) {
    const DmsEntryView *e = &d->charas[charaIdx];
    int32_t prevIdx, nextIdx, alphaQ12;
    dms_keyframe_interp_get(&prevIdx, &nextIdx, &alphaQ12, timeQ12, e, d);
    const uint8_t *k0 = d->buf + e->kfOff + 12u * (uint32_t)prevIdx;
    const uint8_t *k1 = d->buf + e->kfOff + 12u * (uint32_t)nextIdx;
    int32_t pos[3], rot[3];
    dms_character_keyframe_interpolate(pos, rot, k0, k1, alphaQ12);
    /* dms.c:115-117: Q8_TO_Q12(kf + origin) — the origin is ADDED at raw Q8
     * (the keyframe and the origin share the Q8 unit), then shifted Q12. */
    for (int i = 0; i < 3; i++)
        posQ12[i] = DMS_Q8_TO_Q12(DMS_S32_ADD(pos[i], d->origin[i]));
    for (int i = 0; i < 3; i++) rotQ12[i] = rot[i];
}

/* dms.c:199-218 — the camera keyframe lerp; returns the lerped
 * projectionDistance (the raw SetGeomScreen value). */
static int32_t dms_camera_keyframe_lerp(int32_t posOut[3], int32_t lookOut[3],
                                        int32_t *unusedAngle, int32_t *projOut,
                                        const uint8_t *k0, const uint8_t *k1,
                                        int32_t alphaQ12) {
    for (int i = 0; i < 3; i++) {
        int32_t a = dms_rd_s16(k0, i), c = dms_rd_s16(k1, i);
        posOut[i] = DMS_S16_STORE(a + DMS_Q12_MULT_PRECISE(c - a, alphaQ12));
        a = dms_rd_s16(k0, 3 + i); c = dms_rd_s16(k1, 3 + i);
        lookOut[i] = DMS_S16_STORE(a + DMS_Q12_MULT_PRECISE(c - a, alphaQ12));
    }
    *unusedAngle = dms_angle_lerp(dms_rd_s16(k0, 6), dms_rd_s16(k1, 6), alphaQ12);
    int32_t p0 = dms_rd_s16(k0, 7), p1 = dms_rd_s16(k1, 7);
    *projOut = DMS_S16_STORE(p0 + DMS_Q12_MULT_PRECISE(p1 - p0, alphaQ12));
    return *projOut;
}

/* dms.c:145-182 — Dms_CameraTargetsGet: the per-tick camera targets.
 * pos/look out Q19.12 meters (engine Y-down); returns projectionDistance. */
static int32_t dms_camera_targets_get(int32_t posQ12[3], int32_t lookQ12[3],
                                      int32_t timeQ12, const Sh1Dms *d) {
    const DmsEntryView *e = &d->camera;
    int32_t prevIdx, nextIdx, alphaQ12;
    dms_keyframe_interp_get(&prevIdx, &nextIdx, &alphaQ12, timeQ12, e, d);
    const uint8_t *k0 = d->buf + e->kfOff + 16u * (uint32_t)prevIdx;
    const uint8_t *k1 = d->buf + e->kfOff + 16u * (uint32_t)nextIdx;
    int32_t pos[3], look[3], unusedAngle, proj;
    dms_camera_keyframe_lerp(pos, look, &unusedAngle, &proj, k0, k1, alphaQ12);
    /* dms.c:164-171: the origin added at raw Q8, then shifted Q12. */
    for (int i = 0; i < 3; i++) {
        posQ12[i] = DMS_Q8_TO_Q12(DMS_S32_ADD(pos[i], d->origin[i]));
        lookQ12[i] = DMS_Q8_TO_Q12(DMS_S32_ADD(look[i], d->origin[i]));
    }
    return proj;
}

/* dms.c:79-93 — Dms_CharacterGetIdxByName (4-char strncmp). */
static int dms_character_get_idx_by_name(const char *name, const Sh1Dms *d) {
    for (int i = 0; i < d->charaCount; i++)
        if (!strncmp(name, d->charas[i].name, 4)) return i;
    return -1;
}

/* dms.c:54-93 — Dms_CharacterTransformGet (by NAME, the drivers' own API):
 * returns the engine's zero + debug-text state when the name is absent
 * (the PoC returns the caller-visible zero TRS, NO_VALUE stays detectable
 * via the return code). */
static int dms_character_transform_get(int32_t posQ12[3], int32_t rotQ12[3],
                                        const char *name, int32_t timeQ12,
                                        const Sh1Dms *d) {
    int idx = dms_character_get_idx_by_name(name, d);
    if (idx < 0) {
        for (int i = 0; i < 3; i++) { posQ12[i] = 0; rotQ12[i] = 0; }
        return 0;   /* "NAME doesn't exist in dms." (Text_Debug_Draw) */
    }
    dms_character_transform_get_by_idx(posQ12, rotQ12, idx, timeQ12, d);
    return 1;
}

/* ---- the player (the g_Cutscene_Timer driver) --------------------------
 * The engine: g_Cutscene_Timer += Q12_MULT_PRECISE(g_DeltaTime, Q12(rate))
 * clamped MIN(timer, stepEnd) per event step (map0_s00_2.c:142 etc.), the
 * per-step rates 10x/8x/5x/4x/1x being state-machine constants. The PoC
 * exposes the rate directly (--cutscene-rate); the timer stays the engine's
 * own Q19.12 playback-frame counter. */
/* W114-R2: the generated driver table is included HERE (BEFORE the
 * player struct — the player's GLB-side schedule fields below use the
 * table row types Sh1DmsTabRow/Sh1DmsTabAnim); the table's own W101/W102
 * documentation block sits at its original site further below. */
#include "sh1_dms_dr_tab.h"
/* W181: the generated per-step CADENCE table (gen_cadence_tab.py <-
 * tools/driver_cadence.json — the W180 S1 census): the measured
 * per-driver, per-step mean vblanks/tick of the ORIGINAL code, the
 * per-step vcount source the dump/shot walks' dt ladder consumes. */
#include "sh1_dms_cad_tab.h"
/* W123/E1: the generated NPC SetState->anim map (gen_npc_state_map.py) */
#include "sh1_npc_state_map.h"
#include "sh1_player_state_map.h"   /* W137: Harry's states */
/* W130: the controller state-map SUPPLEMENT (the generator's three filter
 * gaps — the bare-numeric case label, the numeric anim arg, the non-switch
 * controller; hand-audited against the decomp, gated by tools/tests/
 * enemy_state_map_gate.py's fresh sweep). Consulted after the generated
 * table: the enemy controllers' state maps (the W123 "wave-2" gap). */
#include "sh1_npc_enemy_state_map.h"
/* W134-A3: the ANM runtime's public API face (the alias/finale-swap
 * surface — replaces the scattered externs the walk used to carry) */
#include "sh1_anm.h"
/* W134-W2b: the map7_s03 lightning/static family's driver face (the
 * storyboard's case hooks + the frame-dt store) */
#include "sh1_lightning.h"
/* W134-W2: the cross-module DMS roster re-bind (sh1_anm.c's B4-F5 pair
 * law — the unity TU's late definition; public so the container re-arm
 * can re-pair the live instances to the new file's chara records) */
void sh1_chara_bind_dms(const Sh1Dms *dms);

/* W96: forward — the driver script type (defined below, after the
 * player; the player carries a const pointer to it) */
typedef struct Sh1DmsDriver Sh1DmsDriver;

/* ==================================================================== */
/* W122-A4: THE DRIVER-SEMANTICS WALK — the full state-machine data       */
/* (the W122 pinned schema, emitted by tools/glb_dms_embed.py from       */
/* tools/driver_semantics.json — the gen_driver_semantics.py decomp      */
/* sweep). The walk replays the engine's own switch(sysStateSteps[0])     */
/* semantics: message-gated states (Event_DisplayMapMsgWithAudio's      */
/* SelectEntry0 advance + the audioCmds firing on each Finish —          */
/* events_util.c:564-576), the per-step timer laws with the VERBATIM    */
/* bools (Event_CutsceneTimerAdvance.h:17-43), the Event_WaitTimer      */
/* gates (events_util.c:87-95), the fade gates (events_util.c:215-291    */
/* — the Wait branch advances the MAIN step when incSubStep=FALSE),     */
/* the crossfade gates (bgm_utils.c:24-58's sub-machine case 3), the    */
/* immediate fall-throughs (SysWork_StateStepIncrement(0)) and the END  */
/* markers (SysWork_StateStepReset -> NO_VALUE -> the default clause,   */
/* game.h:506-514).                                                      */
/* ==================================================================== */
#define SH1_DMS_SEM_MSGS   64
#define SH1_DMS_SEM_STATES 128
#define SH1_DMS_SEM_SPAWNS 48
#define SH1_DMS_SEM_WAITS  32
#define SH1_DMS_SEM_SFX    64
#define SH1_DMS_SEM_TIMERS 128
#define SH1_DMS_SEM_TIMER_MAXES 8   /* W217-F2: the standalone MAX lifts (CAFE2's one row) */
#define SH1_DMS_SEM_FADES  48
#define SH1_DMS_SEM_STEPS  160
#define SH1_DMS_SEM_PAGES  64
#define SH1_DMS_SEM_PAGECH 640
#define SH1_DMS_SEM_JUMPS  32
#define SH1_DMS_SEM_AGATES 16
/* W127/F2: THE AUDIOCMDS CAP — the engine's audioCmds walk is UNBOUNDED
 * (events_util.c:577-578: SD_Call(audioCmds[*audioIdx]); *audioIdx += 1
 * — one fire per page-Finish, a u8 cursor over the BIN array). The
 * corpus max is AQSH1's 84 entries; the old [24] cap silently DROPPED
 * the lines past 24 for AQSH1(84)/SIP(70)/CAFE(44)/AMUSE2(34)/...
 * 96 covers the corpus with margin. */
#define SH1_DMS_SEM_CMDS   96
/* W127/F9: THE READ-PAST WINDOW — the 16 BIN u16s past the array's end
 * (the engine's cursor reads INTO the adjacent .data when the
 * page-finishes exceed the array: NURSE1's 13th finish fires
 * audioCmds[12] = 4665 = D_800E1500's first entry). */
#define SH1_DMS_SEM_ADJ    16
/* W127/F3: THE FN GROUPS — the sequential sub-drivers (AQRM 2, LAST5
 * 2, PARK 4 fns on one DMS) each carry their OWN switch graph; the
 * twin overlays collapse to one group at the extractor. */
#define SH1_DMS_SEM_FNS    8

/* W135-F1: the hostile fnGroup guard — a generated row's fnGroup must
 * index semMaxStep[] only inside [0, SH1_DMS_SEM_FNS); a field-shifted
 * or corrupt row skips the bound write (the reject-not-crash law — the
 * W135 postmortem: a k_semCJumps row emitted in the wrong field order
 * read target as fnGroup and mx[19] walked straight through semJumpsN,
 * arming 15 phantom rows that pinned the walk at step 0) */
#define FGOK(fg) ((fg) >= 0 && (fg) < SH1_DMS_SEM_FNS)
/* W127/F5: THE NPC SLOT TABLE — g_SysWork.npcs[n] (chara.h:39), filled
 * by Chara_Spawn's first-free-slot walk (spawn.c:79-101). */
#define SH1_DMS_SEM_SLOTS  8

typedef struct {
    int  step;
    int  fnGroup;                    /* W127/F3: the row's driver-fn grp  */
    int  msgIdx;                     /* the mapmsg index                  */
    int  audioCmds[SH1_DMS_SEM_CMDS];   /* the BIN array's u16 sfxIds     */
    int  nAudio;
    int  adjacent[SH1_DMS_SEM_ADJ];  /* W127/F9: the u16s past the array  */
    int  nAdj;
    char (*pages)[SH1_DMS_SEM_PAGECH];  /* W127/F4: the malloc'd page run
                                         * (the engine's chain is unbounded,
                                         * map_msg.c:229-283; 64 = the
                                         * extractor's honest bound, was 8) */
    int  nPages;
    int  plain;                      /* the audio-less gate               */
    int  hasTimerGe;                 /* W161-F3: the message's own timer
                                      * guard `g_Cutscene_Timer >= Q12(x)`
                                      * (map6_s04_2.c:2581)               */
    int32_t timerGeQ12;
    char fn[16];                     /* W183-F4: the driver fn the row's
                                      * site lives in (the GLB embed's cite
                                      * source) — the same-fn branch-pair
                                      * law at sem_msg_at; "" = the compiled
                                      * fallback (no fn carried there)     */
} Sh1DmsSemMsg;

/* sh1_anm.c NPC twins (unity include order: sh1_dms.c precedes sh1_anm.c - hoisted
 * above the first use at the sem-slot walk; W127 seam fix) */
extern void sh1_anm_npc_set_status(const char *charaName, int packedStatus);
/* W206: the seed variant — the fc48 split (seed only at the
 * Model_AnimStatusKeyframeSet sites; seedFrom from k_npcStateMap). */
extern void sh1_anm_npc_set_status_seed(const char *charaName,
                                        int packedStatus, int seedFrom);
extern void sh1_anm_npc_set_unlock(const char *charaName, int set);
extern void sh1_anm_npc_set_control_state(const char *charaName, int controlState);
extern void sh1_anm_npc_status_increment(const char *charaName);
extern const char *sh1_anm_dms_chara_name(const char *dmsName);
extern void sh1_anm_player_set_status(int packedStatus);
/* W148: the timer_C6 fade hand-off (sh1_anm.c — the per-instance
 * SubCharacter fade factor the renderer consumes; unity include order
 * hoists the prototype above the walk's first use) */
extern void sh1_anm_npc_timer_c6(const char *charaName, int32_t c6Q12);
extern void sh1_anm_timer_c6_clear(void);
/* W179: the chara-model transparency hand-off (sh1_anm.c — the
 * registered-model state WorldGfx_CharaModelTransparentSet writes,
 * draw.c:1034-1070; the renderer consumes it at the quad pass) */
extern void sh1_anm_chara_transparent_set(const char *charaName, int state);
extern void sh1_anm_chara_blend_mode_set(const char *charaName, int abr);
extern void sh1_anm_transparent_clear(void);
/* W155: the AnimFlag_Visible DRAW gate (sh1_anm.c — the engine skips
 * WorldGfx_CharaDraw when the flag is clear, game_sys_states.c:173-179 /
 * npc_main.c:362-365) */
extern void sh1_anm_player_set_visible(int set);
/* W179 (AQRM fire audit): the cutscene fire family's lit/kill hands
 * (sh1_fire.c — unity include order: sh1_dms.c precedes sh1_fire.c, so
 * the prototypes hoist above the walk's first use, the sh1_anm seam
 * law above). sh1_fire_cutscene_start(cfg, mode): the driver's own
 * config write + the emitter start (map4_s01_2.c:828-847); sh1_fire_
 * kill(): the all-slot clear (map4_s01_2.c:936-939/:1062-1065). */
extern void sh1_fire_cutscene_start(int cfgOverlay, int mode);
extern void sh1_fire_kill(void);
/* W199 (the UFO spawn audit): the UFO family's armed-cutscene law —
 * the hold (the room-level POST-event cadence stands down; the walk's
 * rows own the spawn), the per-tick spawn request, the walk-side
 * motion-law emitter writes, and the tail's per-saucer skip table
 * (sh1_ufo.c's W199 block — the module's own law notes). */
extern void sh1_ufo_cutscene_hold(void);
extern void sh1_ufo_cutscene_arm(int overlayIdx);
extern void sh1_ufo_cutscene_spawn(int sizeQ12, int jitterQ12,
                                   int flagsMode, uint32_t mask);
extern void sh1_ufo_cutscene_emitter_get(int idx, int32_t *x, int32_t *y,
                                         int32_t *z);
extern void sh1_ufo_cutscene_emitter_set(int idx, int32_t x, int32_t y,
                                         int32_t z);
extern int  sh1_ufo_cutscene_skip(int idx);
extern int  sh1_ufo_cutscene_count(void);
extern int32_t sh1_ufo_cutscene_ring_vy(int idx);
extern void sh1_anm_npc_set_visible(const char *charaName, int set);
/* W227: the generalized boot-visibility pass (sh1_anm.c) */
extern int sh1_anm_chara_spawn_pending_boot(const char *const *keep,
                                            int nKeep);
/* W181 (blood audit): the blood family's walk hands (sh1_blood.c —
 * unity include order: sh1_dms.c precedes sh1_blood.c, the prototypes
 * hoist above the walk's first use, the sh1_anm seam law). The
 * splash/pool/clear requests queue as PENDING ROWS consumed at the
 * family's sync head — the engine's own order (the driver case body
 * runs, then the same tick's func_8005E89C advances the family,
 * game_sys_states.c:110-130); sh1_blood_emitter_follow feeds the live
 * emitter target (the engine re-reads the claimed NPC's position every
 * tick — the per-tick RightHand bone-matrix recompute inside the
 * (6.0, 8.0) window, map6_s04_2.c:3885-3892). */
extern void sh1_blood_cutscene_splash(int32_t px, int32_t py, int32_t pz,
                                       int size, int type, int charaId,
                                       int charaNpcIdx,
                                       int32_t cx, int32_t cy, int32_t cz);
extern void sh1_blood_cutscene_pool(int32_t px, int32_t py, int32_t pz,
                                     int32_t radius, int32_t colorArg,
                                     int32_t growthArg);
extern void sh1_blood_cutscene_clear(int filtered);
/* W197 (vfxwire audit): THE CUTSCENE SMOKE STAGES — the AMUSE1
 * parasite-smoke family's own driver fn func_800E7944
 * (map6_s04_2.c:3981-4066), fired through the module's pending-request
 * carrier (the fire family's own W179 discipline): hold = the armed
 * cutscene's boot-suppression in the smoke-lit room (the engine's
 * MAP6_S04 never starts the family itself — the ONE
 * sharedFunc_800CB7F4_1_s01 call is the stage-0 block, :4044), stage =
 * the walk's row (0 the start, 1 the shrink + the follow switch,
 * 2 the per-tick re-anchor, 3 the kill) + the re-anchored emitter
 * origin (the DMS-track stand-in for the engine's bone probe, Q12
 * decomp-frame). The overlay arg is the family binding (1 = MAP6_S04). */
extern void sh1_smoke_cutscene_hold(void);
extern void sh1_smoke_cutscene_stage(int overlay, int stage,
                                     int32_t x, int32_t y, int32_t z);
/* W215 (glassvis): THE GLASS BREAK'S WALK HANDS (sh1_glass.c — unity
 * include order: sh1_dms.c precedes sh1_glass.c, the sh1_anm seam law;
 * the fire family's W179 discipline). hold = the armed walk carries
 * this overlay's glassBreak rows — the room-stand-in fixed-tick
 * heuristic stands down (the engine fires the break from the driver
 * case ONLY: map0_s01_events.c:688/:701 in MapEvent_AirScreamerIntro-
 * Cutscene; the stand-in stays for the no-walk preview modes);
 * break = the walk's row (the module's verbatim table index — the
 * fire's cfg law); reset = the re-arm clear (the stale hold must not
 * survive a fresh no-glass walk); dump_tick = the --audio-dump path's
 * family tick (the module's headless instance — the W178 C.2 gap: the
 * dump path never ticked the glass). */
extern void sh1_glass_cutscene_hold(int overlay);
extern void sh1_glass_cutscene_break(int overlay, int breakIdx);
extern void sh1_glass_cutscene_reset(void);
extern void sh1_glass_cutscene_dump_tick(int stall);
/* W207 (ENDSNOW): the walk's weather fire-hold (sh1_rain.c — the pending
 * slots the module consumes at its per-frame sync; the family binding is
 * the overlay string: the engine's driver fn runs only on its own map).
 * env_set = Particle_EnvironmentSet (particle.c:3733); sys_update = the
 * WeatherParticle_SystemUpdate arm (arg3 0 the case-0 re-init, 1 the
 * per-tick default case that ARMs the MAP7_S03 draw window, game_sys_
 * states.c:166-169); target = sharedFunc_800D0B18_0_s00 (particle.c:3881,
 * the snow->rain cross-fade). */
extern void sh1_weather_cutscene_env_set(const char *overlay, int arg0,
                                        unsigned arg1);
extern void sh1_weather_cutscene_sys_update(const char *overlay, int arg3);
extern void sh1_weather_cutscene_target(const char *overlay, int arg0);
extern void sh1_weather_cutscene_reset(void);
extern void sh1_blood_emitter_follow(int npcIdx, int32_t x, int32_t y,
                                      int32_t z);
/* W155: the positional SFX (sh1_audio.c — Sfx_WithFlagsPlay, sfx.c:151-204:
 * the source-to-player attenuation + the source-to-camera balance) */
extern int sh1_audio_sfx_play_at_world(int sfxId, int volQ8,
                                       double sx, double sy, double sz,
                                       double px, double py, double pz,
                                       double cx, double cy, double cz,
                                       int flags);

typedef struct { int step; int fnGroup; char target[12]; int state;
                int playbackGate; } Sh1DmsSemState;
/* W175: playbackGate 1 = the Player_AnimPlaybackStateGet() Active->End
 * transition gate (func_800E4714 case 3, map7_s03_3.c:5889-5896 — the
 * corpus' ONE site): the SetState fires at the FIRST tick the player's
 * playback is End (the one-shot g_Cutscene_PrevPlayerPlaybackState
 * latch, armed at case 0 :5864), NOT at the step's entry. The gate flag
 * rides the row itself (the embed's optional playbackGate field — the
 * old-vintage embeds patch it from the compiled table,
 * sh1_dms_sem_gate_patch). */
typedef struct { int step; int fnGroup; char chara[24]; int kind;
                int rosterShared;
                /* W188+W187 (the union): the engine's Chara_Spawn
                 * writes (spawn.c:35-127) — the position trio
                 * (spawn.c:111-115: posX/posZ/rotY q19_12/q3_12, the
                 * floor via Collision_SurfaceGet -- the port's
                 * room-plane substitute, the charaSpawn fallback's own
                 * law) PLUS the payload's stateStep/spawnFlags args
                 * (spawn.c:96, applied at the fire through the walk's
                 * sh1_anm_chara_spawn_place seed). hasPos = 0 for the
                 * load/fsimage kinds and the player-relative expression
                 * spawns. */
                int32_t xQ12, zQ12, rotYQ312;
                int stateStep, spawnFlags, hasPos; } Sh1DmsSemSpawn;
typedef struct { int step; int fnGroup; double seconds; } Sh1DmsSemWait;
typedef struct { int step; int fnGroup; int sfxId; int form;
                  int tgQ12; int tgOp; int pend; } Sh1DmsSemSfx;  /* W157: form 0 SD_Call / 1 Sd_SfxStop / 2 WithFlagsPlay(NULL,Mono|NoDistAtten); W159-F2: tgQ12/tgOp = the timer guard (0 none, 1 >=, 2 <, 3 >, 4 <=), pend = the deferred fire */
typedef struct {
    int step; int fnGroup; int32_t fromQ12, rateQ12, capQ12; int clamp, autoAdv;
    int handMin;   /* W156: the hand-written MIN advance (below) */
    int32_t floorQ12; /* W170: the paired MAX floor (-1 = none) */
} Sh1DmsSemTimer;
/* W217-F2: the STANDALONE MAX lift — a case body's
 * `g_Cutscene_Timer = MAX(g_Cutscene_Timer, Q12(v))` with NO hand-MIN
 * in the same case (CAFE2 case 10, map0_s01_events.c:651 — the corpus's
 * one site). The engine re-runs it every tick the case holds; the walk
 * applies the same lift-only-if-lower. */
typedef struct { int step; int fnGroup; int32_t floorQ12; } Sh1DmsSemTimerMax;
/* W187 (the HERO anim-clock audit): KITCHEN1's OWN timer law —
 * `g_Cutscene_Timer = PLAYER_CHARA().model.anim.time -
 * Q12(Player_AnimGetSomething())` (map7_s02_2.c:1489/:1512/:1551/:1561,
 * the ONLY corpus sites): the hero's OWN animation drives the cutscene
 * clock — the anim kf past the CURRENT status row's startKeyframeIdx
 * (Player_AnimGetSomething = HARRY_BASE_ANIM_INFOS[status].startKeyframeIdx,
 * player_control.c:8561-8564). activeGate: the case-4 form's own
 * `if (PLAYER_CHARA().model.anim.status & 1)` guard (:1487 — the ACTIVE
 * bit: the write is SKIPPED while the blend-in half is still current).
 * capQ12 >= 0: the case's cap-if `if (g_Cutscene_Timer > Q12(N)) { [the
 * clamp re-write] [SD_Call] SysWork_StateStepIncrement(0); }` — the
 * engine's OWN advance for the step (the folded stepInc row is dropped,
 * the generator's fold law); clamp: the `g_Cutscene_Timer = Q12(N)`
 * re-write inside (:1490-1492/:1543-1545); sfxId >= 0: the SD_Call inside
 * the same cap-if (case 7's Sfx_XaAudio635, :1553-1555 — fires ONCE at
 * the crossing, before the increment). */
typedef struct { int step; int fnGroup; int activeGate, clampToEnd;
                 int32_t capQ12; int32_t sfxId; } Sh1DmsSemAnimTimer;
/* W128-C: timerGuardQ12 — the fade's mid-case arm guard (ENDC case 12,
 * map7_s03_3.c:7966-7969 `if (g_Cutscene_Timer > Q12(375.0f))` — the
 * ONLY guarded fade site in the 43 overlays): the fade arms only once
 * the timeline passes the guard; -1 = unguarded.
 * W148: cmd (e_ScreenFadeCmd — 0 Start / 1 Wait / 2 Auto) + fadeType
 * (e_ScreenFadeType) + the verbatim fadeTimestep Q12: the walk FIRES the
 * row's Event_ScreenFadeCmd (the Start dispatch, events_util.c:230-271)
 * and completes Wait/Auto on the LIVE fade/border state the engine polls
 * (events_util.c:276-291) — never on the timestep-as-duration: fade.c:
 * 66-79 makes the timestep the Q12-units/SECOND speed (duration =
 * 1/timestep s; 0 = the load-dependent Q12(3.0) default = 1/3 s). */
typedef struct { int step; int fnGroup; int fadeOut; int cmd; int fadeType;
                 double timestepF; int32_t timestepQ12;
                 int32_t timerGuardQ12; } Sh1DmsSemFade;
/* the W127/F3 flat step lists — a per-row {step, fnGroup} (the legacy
 * embeds' bare ints ride as fnGroup 0) */
typedef struct { int step; int fnGroup; int gated; } Sh1DmsSemStepRow;
/* W152: THE PER-CASE CONTROL-FLOW VERDICT (the engine's break/
 * fall-through law — gen_driver_semantics.compute_case_falls): falls 1 =
 * the case's statements leave the switch by fall-through (the engine runs
 * the next sequential case the SAME tick), 0 = a `break` ends the tick.
 * The walk's unified `advanced` flag consults this at the tick bottom. */
typedef struct { int step; int fnGroup; int falls; } Sh1DmsSemFall;
/* W135-A6: THE BGM CROSSFADE/NEW-SONG ROW — Bgm_CrossfadeToTrack
 * (bgm_utils.c:24-65, law 0) / Bgm_NewSongPlay (bgm_utils.c:14-22,
 * law 1) with the target track; the walk's pacing gate reads the same
 * rows (step + fnGroup), sem_enter_step fires the law. */
typedef struct { int step; int fnGroup; int law;
                 char track[16]; } Sh1DmsSemCross;
/* W181 (S3/BGM): THE STICKY MAP-HEADER SONG-CHANGE ROW —
 * Bgm_SongChange(bgmIdx) (bgm_update.c:361-367: `if (bgmIdx !=
 * BgmCmd_UpdateLayers) g_MapOverlayHdr.bgmCmd = bgmIdx;` — NO
 * playback change at the call site). The sticky cmd is consumed at
 * the next load/boot BGM control pass (Sd_BgmControl, song_control.c:
 * 46-89): Sd_BgmUpdate (:137-143) re-runs the map bgmEvent decision
 * ONLY for BgmCmd_UpdateTrack — any OTHER sticky value overrides the
 * map's per-room default — then Sd_ActiveBgmCheck (:91-103): the
 * target already playing => the seamless no-op, else the stop +
 * Sd_BgmSet. The corpus's two driver sites (NURSE1 case 0 x2,
 * map7_s01_2.c:257 / map7_s02_2.c:393, both BgmCmd_Track4, both
 * immediately before the case-1 Bgm_CrossfadeToTrack(BgmCmd_Track4))
 * latch the post-cutscene map's track: the crossfade makes Track4
 * current NOW and the sticky write makes the room KEEP it. The fire
 * (sem_enter_step -> sh1_audio_cutscene_song_change) applies the
 * engine's own UpdateLayers no-write guard. track[20]: the guard's
 * own token ("BgmCmd_UpdateLayers") must fit whole. */
typedef struct { int step; int fnGroup;
                 char track[20]; } Sh1DmsSemSongChange;
/* W135-A6: THE PAD-VIBRATION ROW — Vibration_Rumble() under its
 * pre-switch step-window guard (the four ending sites); the port has
 * no pad, the row fires ONCE as the traced presentation event. */
typedef struct { int fnGroup; int lo; int hi; int fired; } Sh1DmsSemRumble;
/* W171: THE DIRECT PLAY ROW — Vibration_PlayStrength(script, strength)
 * inside a case body (LOCKER case 8: VibScriptIdx_Unk18 @ 96,
 * map1_s01.c:900). One-shot at its step, fired ONCE as the traced
 * presentation event (the port has no pad — the rumble row's honest
 * form); the script/strength ride verbatim from the extraction. */
typedef struct { int step; int fnGroup; int scriptIdx; int strength;
                 int fired; } Sh1DmsSemVibPlay;
/* W127: THE STATE-STEP JUMP LAW — SysWork_StateStepSet(0, N) (game.h:
 * 474-503) re-points sysStateSteps[0] at N DIRECTLY: the driver case
 * graphs are NOT linear step+1 progressions. The walk loads ONLY the
 * UNCONDITIONAL in-case rows (the guarded ones stay the embed's data —
 * the pad-skip/savegame/counter conditions need engine state the
 * headless replay does not carry; tools/driver_semantics.json carries
 * every row verbatim with its guard). The known real case: NURSE2 case
 * 16 jumps to 19 (map7_s01_2.c:512) so cases 17/18 NEVER run in the
 * engine — the linear walk ran case 18's SD_Call(19) and cut Lisa's
 * 4662 line 2.195 s early. target < 0 (NO_VALUE) = the END (the next
 * tick walks the switch's DEFAULT clause). W156-D: guard 5 = the
 * COUNTER-gated form (a bespoke static accrues g_DeltaTime inside the
 * case body and the branch fires at the guard's Q12 threshold —
 * HSPTL2 case 8, map3_s06_2.c:224-231 `D_800D2734 += g_DeltaTime;
 * if (D_800D2734 > Q12(2.0f) && steps[0] == 8) StateStepSet(0, 9)`;
 * UFO5 case 10, map6_s02_2.c:514-521 with the post-switch accrual
 * block :196-200); holdQ12 carries the threshold and the fire lives
 * in the walk's counter stage (NOT the entry loop — the threshold
 * needs the step's own hold). guard 6 = the counter form's flag-TRUE
 * branch (Savegame_EventFlagGet without an else side) — the headless
 * flags-FALSE default never fires it, the loud-reject class. */
typedef struct { int step; int target; int fnGroup; int guard;
                 int holdQ12; } Sh1DmsSemJump;
/* W127: THE AUDIO-STREAMING GATE — Sd_AudioStreamingCheck() (the
 * CD-XA drive state). cls 0 = `none` (the step advances when NO
 * dialogue line streams — NURSE2 case 14's hold-while-playing,
 * map7_s01_2.c:500), 1 = `playing` (the step advances when a line IS
 * streaming — LAST12 cases 17/18's wait-for-start,
 * map7_s03_3.c:5974/:5983). The engine's own gate: the PoC queries
 * the dialogue-XA voice state (sh1_audio_dialogue_xa_active — the
 * fire's synchronous key-on models XaPlaying; a data-only fire has no
 * stream, the gate passes — the engine's silent-drive equivalent). */
typedef struct { int step; int cls; int fnGroup; } Sh1DmsSemAudioGate;
/* W127/F5: THE DMS-READ ATTRIBUTION — the drivers' own
 * Dms_CharacterTransformGet(&NPC_CHARA(n), ..., "NAME") tail reads:
 * the engine's own statement of which chara NPC slot n carries
 * (AMUSE2's NPC0 <- "ARSIA" (Alessa) — the ambient/pre-spawned class;
 * HIDDEN1's NPC0..3 <- KAU/DARIA/DOC1/DOC2 matching its spawn order).
 * name[] is the 4-char DMS track name (ANM_DMS_NAMES resolves it). */
typedef struct { int step; int fnGroup; int npc; char name[8]; } Sh1DmsSemDmsRead;
/* W127/F5: THE SLOT FREE — Chara_ModelCharaIdClear(&NPC_CHARA(n))
 * (spawn.c:128-140): the slot n is freed for the next spawn
 * (AMUSE2 case 29 frees slot 1 before Dahlia's case-45 spawn). */
typedef struct { int step; int fnGroup; int npc; int op; } Sh1DmsSemClear;  /* W160-F6: op 1 = ModelAnim_StatusIncrement (anim.status++), W174: op 2 = ModelAnim_StatusDecrement (anim.status--), 0 = Chara_ModelCharaIdClear */
/* W127/F8: THE AWAIT-ANIM GATE — Event_CharaAnimPlayToEnd(&chara,
 * animState) / Event_CharaAnimCmdExecute(CharaAnimCmd_AwaitAnimEnd,
 * &chara, ...) (events_util.c:715-731 / :110-133): the step advances
 * only when the chara's anim playback reaches End (the chara's OWN
 * anim-info row for the current status, chara_util.c:87-192 — PlayOnce
 * => End iff keyframeIdx == endKeyframeIdx). form 0 = the bare await,
 * 1 = the playtoend (fires its SetState at entry, then awaits). */
typedef struct { int step; int fnGroup; int state; int form; char target[12]; } Sh1DmsSemAwait;
/* W148: THE timer_C6 RAMP — the per-tick SubCharacter fade factor
 * (chara.h:160 `q3_12 timer_C6`, written by the ending drivers' case
 * bodies). THE CONSUMER is WorldGfx_CharaDraw's `timer` arg (draw.c:
 * 1250-1292: CLAMP(0, 1); while timer != 0 the chara draw's lighting
 * params run (1 - timer) * worldTintColor — the chara fades to black;
 * the world tint restores after the draw). Every NPC draw passes its
 * own slot's factor (npc_main.c:364). op: 0 grow (+rateQ12 * dt),
 * 1 decay (-rateQ12 * dt), 2 set (valueQ12); capQ12/floorQ12 = -1 =
 * no follow-up clamp block (LAST5 fn1 case 6, map7_s03_3.c:7147-7150:
 * NPC4 += dt*0.25 capped at 1.0 — THE GOD'S BIRTH FADE-TO-BLACK). */
typedef struct { int step; int fnGroup; int npc; int op;
                 int32_t rateQ12, valueQ12;
                 int32_t capQ12, floorQ12;
                 int firesStepReset; } Sh1DmsSemTimerC6;
/* W127/F11: THE DIRECT TIMER WRITE — g_Cutscene_Timer = Q12(x) (the
 * case body's own assignment, map7_s01_2.c:296 NURSE1 case 8's 21.0f):
 * applied verbatim at the step's entry, BEFORE any gate reads the
 * timer (the msgs under the step gate at the RIGHT value).
 * W135-A4: `guard` = the A7 guard class (0 none; 1 savegame-TRUE;
 * 2 the FALSE else; 3 the Sd_AudioStreamingCheck hold) — the guarded
 * body's write fires under the same branch law the dmsLoads rows ride
 * (AMUSE2 case 43's NO_VALUE + the AMUSE2B read sit in the SAME
 * Sd_AudioStreamingCheck block, map6_s04_2.c:3012-3018). */
typedef struct { int step; int fnGroup; int32_t valueQ12; int guard; } Sh1DmsSemTimerSet;
/* W135-A1: THE SKIP GATE — the pre-switch Pad_ButtonClickedBind(skip)
 * block (the A1 census §2.4: 31 driver fns; NURSE1 map7_s01_2.c:223-227
 * `if (Pad_ButtonClickedBind(skip) && steps[0] >= 4 && steps[0] <= 20)
 * SysWork_StateStepSet(0, 22)`; OPEN map0_s00_2.c:95-102 `steps >= 3
 * && < 13 -> skip = true; SysWork_StateStepReset()`). The engine's own
 * position: BEFORE the switch, EVERY tick — the walk consumes it at
 * the TOP of sh1_dms_sem_walk, before the terminal/step dispatch.
 * kind: 0 = SysWork_StateStepSet(0,N) (target = N); 1 = the RESET
 * form (SysWork_StateStepReset() -> steps[0] = NO_VALUE -> the
 * switch's DEFAULT clause runs the SAME tick — game.h:506-514); 2 =
 * the raw `sysStateSteps[0] = N` write (SQSU map4_s01_2.c:1148-1153).
 * stepLo/stepHi ± loStrict/hiStrict = the guard's verbatim window;
 * exclA/exclB = the nested step exclusions (AMUSE1 map6_s04_2.c:
 * 2440-2448 `!= 20 && != 22`); xaStop = the SD_Call(19)/SD_Call(0x13)
 * side (the dialogue-XA stop at the gate — SQSU :1148, HIDDEN1
 * map7_s02_2.c:1801-1804). The click itself is the ENGINE's
 * Pad_ButtonClicked(Pad_BindingGet(skip)) — the skip binding is
 * ControllerFlag_Start in ALL THREE default controller configs
 * (settings_reset.c:46/:62/:78/:97/:113/:129 — the START button); the
 * port's windowed mode maps it to the Enter key (sh1_main.c's
 * live_action K_ENTER branch) and the headless battery synthesizes it
 * through the FOGPOC_CUTSKIP=<step> harness seam (below). */
typedef struct {
    int fnGroup;
    int stepLo, stepHi;
    int target;                 /* kind 1: -1 = the NO_VALUE sentinel  */
    int loStrict, hiStrict;    /* the guard operators' edge (> / <)   */
    int kind;                  /* 0 set / 1 reset / 2 setraw          */
    int exclA, exclB;          /* the nested != exclusions; -1 = none */
    int xaStop;                /* the SD_Call(19) XA-stop side        */
} Sh1DmsSemSkipGate;
#define SH1_DMS_SEM_SKIPGATES 8

/* W136-T4: THE A7 ROW FAMILIES — the ten the W127-era pinned embed
 * schema did not carry (the stale-embed root cause: the GLB-first boot
 * armed the walk's msgs/states but never the camera/load/jump rows, so
 * semFeedFn[] was NEVER set from the embed, the DMS camera feed never
 * ran, and every GLB-path cutscene rendered a degenerate uniform
 * frame — ER04FD+NURSE2 src=0 pos=(0,0,0), one color). The shapes are
 * the compiled Sh1SemC* rows' own (sh1_dms_dr_tab.h — the same data
 * k_semC* carry, so the embed and the compiled tables never disagree);
 * malloc'd at the embed parse (the glbRows ownership law: freed at the
 * next attach + the player init), count-bounded, and the walk reads them
 * FIRST with the compiled tables as the no-embed fallback (the owner's
 * GLB-alone law: the room GLB is the only file the player needs). */
typedef struct { int step, fnGroup, kind, warp;
                 int32_t vxQ12, vyQ12, vzQ12; } Sh1DmsSemCam;
typedef struct { int step, fnGroup, bone;
                 int32_t vxQ12, vyQ12, vzQ12; } Sh1DmsSemBoneCam;
typedef struct { int step, fnGroup, guard, buf; char file[24]; } Sh1DmsSemDmsLoad;
typedef struct { int step, fnGroup, write; int32_t value; } Sh1DmsSemMachine;
typedef struct { int step, fnGroup; int32_t value; } Sh1DmsSemDmsIndex;
/* W170 (lightIntensity audit): THE WORLD-LIGHT MULTIPLIER ROWS —
 * g_SysWork.lightIntensity = Q12(x) inside a case body. The engine folds
 * the value into the light EVERY frame (effects.c:476-478), so the
 * case body's one-shot write holds for its whole step. Per-STEP rows:
 * one driver writes several values from several cases (LAST3's 12 rows,
 * map7_s03_3.c:6134..6545; AMUSE2 0.5/0.3594/1.0, map6_s04_2.c:2473/
 * :2621/:2671). `valueQ12` is the q19_12 the engine stores (Q12(x) is
 * TO_FIXED — it TRUNCATES, fixed_point.h:30-31). */
typedef struct { int step, fnGroup; int32_t valueQ12; } Sh1DmsSemLightInt;
/* the hostile-count bound: the corpus max is 12 rows on one driver
 * (LAST3); 32 is the loud-reject bound, the same discipline the other
 * fixed families carry. */
#define SH1_DMS_SEM_LIGHTINTS 32
/* W171 (lens-flare audit): THE LENS-FLARE INHIBIT ROWS —
 * LensFlare_LensFlareDisable()/Enable() inside a case body
 * (lens_flare.c:36-44: g_LensFlareWork.flare_inhibit_f = true/false).
 * `set` is the engine boolean (1 Disable, 0 Enable); the flag gates the
 * flare exec (lens_flare.c:63-64) — the water-shimmer branch is OUTSIDE
 * that gate (:83-98, owned by Gate 1 + water_inhibit_f alone) — so the
 * case body's one-shot holds until the next row. The corpus max is 6 rows
 * on one driver (NURSE2's twin fns); 16 is the loud-reject bound. */
typedef struct { int step, fnGroup, set; } Sh1DmsSemLensFlare;
#define SH1_DMS_SEM_LENSFLARES 16
/* W207 (the spawnmap/twin salvage): THE CONTROLLER TWIN SWAP ROWS —
 * the walk fn's own func_800E9498()/func_800E94AC() fires
 * (map7_s03_3.c:8092-8100: charaUpdateFuncs[Chara_Incubator] =
 * MonsterIncubator_Update / Incubator_Update — charaId 36, MAR.ILM,
 * the SAME model runs a different controller on the two ending paths).
 * `to` is 1 the monster twin, 0 the incubator twin (the dispatch-table
 * default, map7_s03/header.c:152). The corpus' one walk-fn site:
 * func_800E7380 case 0's restore at :7096 — the line immediately
 * before the MAR SetState 3 at :7099, so the fire order inside the
 * step entry (this family BEFORE the states rows) carries the
 * engine's own source order. The twin STATE (semCtrlTwinMonster)
 * survives the segment loads — it is the ENGINE's table write, not
 * a walk cursor. */
typedef struct { int step, fnGroup, to; } Sh1DmsSemCtrlTwin;
#define SH1_DMS_SEM_CTRLTWINS 8
/* W172 (world-env audit): THE INSTANT ENV-PRESET ROWS --
 * WorldEnv_PresetsSet(idx0, idx1) inside a case body (world/effects.c:
 * 301-305: TransitionStart(PrimitiveType_None) + WorldEnv_Update, i.e. an
 * IMMEDIATE whole-env swap to MAP_EFFECTS_INFOS[idx0]/[idx1]). The corpus
 * max is 2 rows on one driver; 8 is the loud-reject bound. */
typedef struct { int step, fnGroup, idx0, idx1; } Sh1DmsSemEnvPair;
#define SH1_DMS_SEM_ENVPAIRS 8
/* W219 (the eased WorldEnv transitions): the case bodies'
 * WorldEnv_TransitionStart(idx0, idx1, PrimitiveType_S32, &var,
 * start, end) rows (world/effects.c:335-362) — varId keys the env-side
 * carrier slot (the engine's own file-scope static); seedQ12 -1 = the
 * site has no seed write (the var carries its prior value). */
typedef struct { int step, fnGroup, idx0, idx1, varId;
                 int startQ12, endQ12, seedQ12; } Sh1DmsSemEnvTransition;
#define SH1_DMS_SEM_ENVTRANS 4
/* W219: the carrier's per-tick `VAR += Q12_MULT_FLOAT_PRECISE(
 * g_DeltaTime, N)` advance rows (the later case bodies); clampMaxQ12
 * -1 = the site has no `> Q12(x)` clamp write. */
typedef struct { int step, fnGroup, varId, rateQ12, clampMaxQ12; }
    Sh1DmsSemEnvTransRate;
#define SH1_DMS_SEM_ENVTRANSRATES 12
/* W179 (chara-transparency audit): THE WHOLE-MODEL SEMI-TRANSPARENCY
 * TOGGLE — WorldGfx_CharaModelTransparentSet(Chara_X, bool) inside a
 * case body (draw.c:1034-1070: Lm_TransparentPrimSet flips EVERY
 * prim's isTransparent bit, materials.c:18-37, + the all-256-entry
 * CLUT STP rewrite `data[i] |= 1 << 15` / `&= SHRT_MAX` at :1054-
 * 1065). set = 1 true (the whole model blends; every non-0x0000 texel
 * is the blend class) / 0 false (the prims' AB bit AND the CLUT STP
 * bits cleared — fully opaque, even the STP-baked ghost models). The
 * ABR is NOT in the call: it rides the CHARA_FILE_INFOS
 * materialBlendMode % 4 baked at model load (draw.c:1238) — the chara
 * GLB's per-material sh1xBlendMode extra. The corpus max is 4 rows
 * on one driver (LAST4); 16 is the loud-reject bound. */
typedef struct { int step, fnGroup, set; char chara[24]; } Sh1DmsSemTransp;
#define SH1_DMS_SEM_TRANSP 16
/* W179: THE ONE MATERIAL ABR SWITCH — WorldGfx_CharaModelMaterialSet
 * (draw.c:1072-1079; the game's ONLY call site LAST4 case 19,
 * map7_s03_3.c:6762, BloodyIncubator blendMode 0 = Average, right
 * after the case's own TransparentSet(true) at :6761). blendMode =
 * the tpage ABR bits ((blendMode & 0x3) << 5, materials.c:153-157). */
typedef struct { int step, fnGroup, blendMode; char chara[24]; } Sh1DmsSemMatSet;
#define SH1_DMS_SEM_MATSETS 4
/* W179 (AQRM fire audit): THE CUTSCENE FIRE LIT/KILL ROWS — the case
 * body's OWN s_MapOverlayHdr_5C fire-config write + the
 * sharedFunc_800CAAD0_1_s05() emitter start (map4_s01_2.c:828-847: mode
 * 3, 250 spawns — the values live in sh1_fire.c's verbatim kFireCfgMap4S01)
 * and the BACKWARD all-slot clear (map4_s01_2.c:936-939 case 9 +
 * :1062-1065 the driver's default clause — every g_Particle_Buffer
 * field_A -> 0; the corpus' ONLY sites of the form: the filtered forward
 * clears of the smoke/water families are NOT this loop). The Sfx 1540
 * pair and the WorldEnv_PresetsSet(7,4) ride their own sfxCalls/
 * worldEnvPair rows (step 9). The corpus max is 1 start + 2 kills on one
 * driver; 4/8 are the loud-reject bounds. cfg = the fire overlay index
 * (0 MAP1_S05 / 1 MAP3_S05 / 2 MAP4_S01 — the module's family-binding
 * assertion; the driver writes its OWN room's table). */
typedef struct { int step, fnGroup, mode, cfg; } Sh1DmsSemFireStart;
#define SH1_DMS_SEM_FIRESTARTS 4
typedef struct { int step, fnGroup; } Sh1DmsSemFireKill;
#define SH1_DMS_SEM_FIREKILLS 8
/* W215 (glassvis): THE CUTSCENE GLASS BREAK ROWS — the driver fns' own
 * sharedFunc_800CCB8C_0_s01 call sites (glass.c:32-158, the glass
 * family's BREAK EVENT). The corpus: CAFE2's two cafe windows at steps
 * 15/17 (map0_s01_events.c:688/:701, the consts D_800CCA1C/D_800CCA28
 * @:570-571 / D_800CCA40/D_800CCA4C @:573-574 — the Air Screamer dive;
 * the second window 52 ticks later per the case-15 fall-through). The
 * map7_s01 clock site (map7_s01_2.c:962, func_800D8FF8 case 6) is a
 * NON-driver map event (g_MapEventFuncs[18], map7_s01/header.c:43) —
 * out of the corpus family by definition (the W208 glassfx A11
 * precedent: a non-driver site is never a row). overlay = the port
 * module's family index (0 MAP0_S01 / 1 MAP7_S01 — the verbatim break
 * table binding); breakIdx = the per-overlay source order (the module
 * hand's table index, the fire's cfg law); the ox/nx Q12 pairs = arg0
 * (the pane centre) / arg1 (the normal point), the named VECTOR3
 * consts resolved through the W208 sfxPosNamed order (the const
 * initializer / the overlay BIN at VA - 0x800C9578); force/size/halfW/
 * halfH/grid = the Q12 scalars 2..6 — the exact ints the engine passes
 * (the C-cast truncation, fixed_point.h:30-31). The corpus max is 2
 * rows on one driver (CAFE2); 4 is the loud-reject bound. */
typedef struct { int step, fnGroup, overlay, breakIdx, slot;
                 int32_t oxQ12, oyQ12, ozQ12;
                 int32_t nxQ12, nyQ12, nzQ12;
                 int32_t forceQ12, sizeQ12, halfWQ12, halfHQ12, gridQ12; }
    Sh1DmsSemGlassBreak;
#define SH1_DMS_SEM_GLASSBREAKS 4
/* W199 (the UFO spawn audit): THE PER-FRAME SAUCER ROWS — the five
 * Channeling-Stone drivers' Particle_UfoSpawn sites (ufo.c:13-29;
 * the draw is ONE-SHOT, ufo.c:65, so the case body re-spawns EVERY
 * game frame the step holds — the per-tick family, the sem_blood_tick
 * precedent). sizeQ12/jitterQ12 = the arg1/arg2 Q12 ints, flags = the
 * arg3 form (0 none / 1 the full-screen beam / 2 the i == 0
 * first-saucer beam, map6_s01_2.c:795), emitters = the loop's saucer
 * count, tail = UFO5's POST-SWITCH block rows (map6_s02_2.c:578-592,
 * under steps 10/12/13 — the walk's own D_800D3C8C accumulator + the
 * per-saucer D_800D3C2C[i] skip gate ride them). The corpus max is 6
 * rows on one driver (UFO5: steps 6/8/9 + the tail fan-out); 8 is the
 * loud-reject bound. */
typedef struct { int step, fnGroup, sizeQ12, jitterQ12, flags, emitters,
                 tail; } Sh1DmsSemUfoSpawn;
#define SH1_DMS_SEM_UFOSPAWNS 8
/* W201 (hum): THE SAUCER-HUM ENVELOPE ROWS — the five Channeling-
 * Stone drivers' looping Sfx_Unk1467 drone, driven per-tick by
 * Sd_SfxAttributesUpdate (sd_call.c:502-583; ONE row per driver fn —
 * the extractor's strict-composite law, tools/gen_driver_semantics.py
 * sweep_hum_loop). fadeForm: 0 = the fade at steps >= 10 (UFO1-4) /
 * 1 = the fade at steps == 11 || == 13 (UFO5, map6_s02_2.c:391);
 * wobble: 0 UFO1 / 1 UFO2 / 2 UFO3 / 3 UFO4 (the dead-code form —
 * pitch 0) / 4 UFO5 (the double timer advance); timerPhase: 1 = the
 * wobble timer's += at the FN END (map1_s03.c:1577) / 0 = before the
 * if-chain; keyOff: 1 = the default clause keys the hum off / 0 = NO
 * stop (UFO2 — the engine fades it to register 0 and the voice leaks
 * SILENTLY, map4_s05.c:475-489 — the owner's "full volume forever"
 * was the port artifact of the missing envelope family). The corpus
 * max is 1 row per driver; 4 is the loud-reject bound. */
typedef struct { int step, fnGroup, sfxId, initAtt, rampUpRateQ12,
                 rampUpCapQ12, rampDownRateQ12, fadeForm, wobble,
                 timerPhase, doubleDt, keyOff; } Sh1DmsSemHumLoop;
#define SH1_DMS_SEM_HUMLOOPS 4
/* W231 (the sfx falloff-law audit): THE PER-TICK FALLOFF ROWS —
 * Sfx_WithFalloffAndPitchPlay(sfxId, &NPC_CHARA(n).position, vol,
 * falloff, pitch) (sfx.c:250-296), the per-tick Sd_SfxAttributes-
 * Update OVERWRITE stream (sd_call.c:502-592 — the no-op-when-not-
 * playing law :540-543): the case body re-runs EVERY tick the step
 * holds and the engine overwrites the sfxPoses key-on volume with
 * the falloff law — atten0 = (vol * dist) / falloff (the s32
 * truncating division), dist = |PLAYER - pos| Q12 (Math_Vector3Mag-
 * CalcSafe: Q6_TO_Q12(SquareRoot0(SQUARE(Q12_TO_Q6(x)) + ...)),
 * math.h:215-216); the adjVol ladder (sfx.c:268-293): vol clamped to
 * Q8_CLAMPED(1.0f) = 255 (fixed_point.h:303-304 — the CLAMP's own
 * Q8(1.0f)-1 upper bound), unkVol = vol - 255, the (atten0 - unkVol)
 * >= 255 || >= 0 branch, atten2 = atten0 - unkVol, adjVol = 255 when
 * atten2 >= 255 (the FAR FIELD: the u16 adjVol carries 255 = MUTE in
 * Sd's inverted domain, sd_call.c:551-552) else atten1 =
 * (uint8_t)(atten0 - (vol + 1)) — THE u8 WRAP IS THE
 * LAW (the PS1 quirk, accuracy over modernity; AMUSE1's vol 32:
 * atten0 = 2*dist_m, atten1 = 223 + 2*dist_m for dist < 16 m).
 * posSource: 1 = npcSlot (the &NPC_CHARA(n).position live DMS
 * sample — the driver's own dmsReads feed, sem_sfxpos_row_fire's
 * resolution law); timerGuardQ12/timerGuardOp: the case-13
 * `if (g_Cutscene_Timer < Q12(202.0f))` window (map6_s04_2.c:2559;
 * op 1 '>=' / 2 '<' / 3 '>' / 4 '<='; 0/0 = unguarded) — the
 * W159-F2 stop twin's else side. The corpus max is 3 rows on one
 * driver (AMUSE1 steps 9/11/13); 8 is the loud-reject bound. */
typedef struct { int step, fnGroup, sfxId, volQ8, falloffQ12, pitch,
                 posSource, npcSlot, timerGuardQ12,
                 timerGuardOp; } Sh1DmsSemSfxFalloff;
#define SH1_DMS_SEM_FALLOFFS 8
/* W206 (lightcon): THE LIGHTSETS POSE FAMILY — the case bodies' FIXED
 * light writes (Math_Vector3Set(&g_SysWork.lightPosition, ...) +
 * Math_SetSVectorFast(&g_SysWork.lightRotation, ...), the 8 corpus rows:
 * HSPTL6 map7_s00_2.c:149-150/:251-253, AQRM fn2 map4_s01_2.c:839-852/
 * :949-950/:1009-1010, HSPTL4 map4_s04_2.c:322-324, HSPTL3
 * map3_s04_2.c:296-298, SQSU map4_s01_2.c:1176-1182) + the AMUSE1
 * finale orbit's state writes (D_800ED5B6/D_800EBA30/D_800ED5B4 —
 * PARK map6_s04_2.c:2309-2310, AMUSE1 :2453-2454/:2612) + the one
 * orbit-pose row (map6_s04_2.c:2682-2698: pos = (sin(a-896)*19660>>12)
 * +81920, -4096, (cos(a-896)*19660>>12)+409600; rot = (-448, a+2080, 0)
 * — the per-tick steps-22..27 window; the LIGH block is NO_VALUE-dead
 * there, case 21 sets g_Cutscene_Timer = NO_VALUE :2617, so the orbit
 * is the ONLY light writer of the finale). var: 0 = the angle
 * D_800ED5B6, 1 = the base rate D_800EBA30, 2 = the extra rate
 * D_800ED5B4. The corpus max is 8/5/1 rows; the bounds are the loud
 * rejects. */
typedef struct { int step, fnGroup; int32_t posQ12[3], rotQ12[3];
                 int hasRot; } Sh1DmsSemLightSet;
typedef struct { int step, fnGroup, var; int32_t valueQ12;
                 } Sh1DmsSemLightOrbitParam;
typedef struct { int fnGroup, stepLo, stepHi; int32_t phaseQ12,
                 radiusQ12, cxQ12, cyQ12, czQ12, rotXQ12, rotYOffQ12,
                 rotZQ12; } Sh1DmsSemLightOrbit;
#define SH1_DMS_SEM_LIGHTSETS 16
#define SH1_DMS_SEM_LIGHTORBITPARAMS 16
#define SH1_DMS_SEM_LIGHTORBITS 4
/* W181 (blood audit): THE CUTSCENE BLOOD FAMILY — the case bodies'
 * func_8005F6B0 splash / func_800625F4 pool / func_8005E70C clear
 * rows (env_effects.c:782-1089/:1861-1882/:311-344). The corpus sites:
 * AMUSE1 case 2 (the red-liquid throw — the helper func_800E73B4
 * re-fired EVERY tick while the timer is inside (Q12(6.0), Q12(8.0)),
 * map6_s04_2.c:2493/:3878-3905, pos = Harry's right-hand bone +
 * SVECTOR(10,-17,30) Q8, USA (…, 9, 15)) and LAST3 case 49 (the birth
 * spurts on the engine's own accumulator re-fire: += g_DeltaTime,
 * fire at > Q12(0.3), then -= Q12(0.2) and -= Rng(0, Q12(0.1)-1),
 * map7_s03_3.c:6457-6468, pos = NPC0 + (0.2, -0.9, 0.2) Q12; cleared
 * by the case-50 func_8005E70C :6487); the pools HP1F03 case 0 x3
 * (map3_s00_2.c:163-165) + POOL1 case 21 (map5_s02_2.c:650) + the
 * case-45 skip-tail twin (:781, D_800D94F4 == 1-guarded — the only
 * route to case 43+ is the fn's pre-switch skip gate
 * (Pad_ButtonClickedBind(skip) at step 3..40 → SysWork_StateStepSet(0,
 * 43), :504-507 — jumped BEFORE case 21's = 2 write, so case 44's
 * !D_800D94F4 sets 1 and the guard PASSES on every route that reaches
 * it) — carried as a plain row; the linear no-skip walk ends at case
 * 42's StateStepReset → the default END, the #869 part-2 precedent)
 * + the case-46 FILTERED type-1 clear (:789-793 — the corpus's ONLY
 * filtered form). posMode: 0 =
 * npc0Offset / 1 = playerBone; repeat: 0 = once / 1 = window (the
 * timer strictly inside (winLoQ12, winHiQ12)) / 2 = interval (the
 * accumulator). The corpus max is 1 splash row / 5 pools / 2 clears
 * on one driver; 4/8/4 are the loud-reject bounds. */
typedef struct { int step, fnGroup, size, type, posMode, repeat;
                 char dmsChara[8]; int32_t offXQ12, offYQ12, offZQ12;
                 int32_t winLoQ12, winHiQ12, intervalQ12; }
    Sh1DmsSemBloodSplash;
#define SH1_DMS_SEM_BLOODSPLASHES 4
typedef struct { int step, fnGroup, radius, colorArg, growthArg;
                 int32_t xQ12, yQ12, zQ12; } Sh1DmsSemBloodPool;
#define SH1_DMS_SEM_BLOODPOOLS 8
typedef struct { int step, fnGroup, filtered; } Sh1DmsSemBloodClear;
#define SH1_DMS_SEM_BLOODCLEARS 4
/* W197 (vfxwire): the smoke stage rows (the func_800E7944 family —
 * AMUSE1's parasite smoke). stage 0/1/2/3, repeat 0 = the step-entry
 * one-shot / 1 = per-tick (the stage-2 re-anchor of the case-7/9
 * timer-advance steps); dmsChara = the emitter's DMS track (MSB =
 * Cybil, ICU = the parasite, map6_s04_2.c:2703-2704) + the bone offset
 * in world space at Q12 (the engine's Q8 SVECTOR * 16, :3998-4007).
 * The corpus max is 6 rows on one driver; 8 is the loud-reject bound. */
typedef struct { int step, fnGroup, stage, repeat;
                 char dmsChara[8]; int32_t offXQ12, offYQ12, offZQ12; }
    Sh1DmsSemSmokeStage;
#define SH1_DMS_SEM_SMOKESTAGES 8
/* W207 (ENDSNOW): the cutscene weather rows -- the END family's pre-switch
 * Particle_EnvironmentSet(2,127) + the per-tick WeatherParticle_SystemUpdate
 * (0, mapIdx, steps != N) window (map7_s03_3.c:7258-7266 ENDAA step 31 /
 * :7665-7673 ENDBA step 8) + RSU's recipe switches (map6_s00.c:184-186
 * case 0 incl. the D0B18(6) cross-fade, :236-237 case 10, :303-304 the
 * default). form: 0 envSet(arg0,arg1) / 1 sysUpdate / 2 target(arg0 the
 * D0B18); repeat 0 = the step-entry one-shot, 1 = the per-tick window
 * (stepGe: fires every tick while step >= stepGe, arg3 = step != stepGe);
 * overlay = the driver fn's compile overlay (the family binding -- the
 * engine's driver runs only on its map). The corpus max is 7 rows on one
 * driver; 8 is the loud-reject bound. */
typedef struct { int step, fnGroup, form, arg0, arg1, stepGe, repeat;
                 char overlay[12]; } Sh1DmsSemWeather;
#define SH1_DMS_SEM_WEATHERS 8
typedef struct { int step, fnGroup, kind, slot, guard;
                 char swapStem[24]; char chara[24]; } Sh1DmsSemSpawn2;
/* the hostile-chunk count bound for the malloc'd A7 rows (the corpus
 * maxima: 84 camSets/44 dmsLoads/56 spawns2 — 512 is the loud-reject
 * bound, the same discipline the tab rows' 1024 carries) */
#define SH1_DMS_SEM_A7ROWS 512


typedef struct Sh1DmsPlayer {
    Sh1Dms   dms;
    int32_t  timerQ12;      /* g_Cutscene_Timer (playback frames, Q19.12) */
    int32_t  rateQ12;       /* Q12(rate) — playback frames per second     */
    int      ended;         /* the terminal chain completed (W99: was    */
                           /* timer >= last cap — now states 11-13 gate)  */
    /* W96: the ported map-driver script (the per-step rate schedule +
     * the anim-state rows), NULL = the single-rate fallback (--cutscene-
     * rate / the runtime UP/DOWN rate) */
    const Sh1DmsDriver *driver;
    int                  driverRow;   /* the schedule's current row */
    /* W101: the generic table schedule (the 40 non-OPEN files) — the
     * row cursor into k_dmsTabFiles[tabIdx]'s rows; -1 = no table
     * entry (the fallback law). rateScaleQ12 = the runtime rate
     * ladder's Q12 multiplier on the ACTIVE rate (1.0 = 4096). */
    int                  tabIdx;
    int                  tabRow;
    int32_t              rateScaleQ12;
    /* W99: the OPENING's post-26 sub-state machine (map0_s00_2.c's
     * EventStates 7..13 — the map-message gating + the terminal holds
     * BEFORE the default-step release): phase = 0 pre-26, 7..13 the
     * engine's own state numbers, 99 = the default-step end. phaseWait
     * = the active Event_WaitTimer's g_DeltaTimeRaw accumulator
     * (sysStateStepData[1], events_util.c:88-95). msg = the embedded
     * Gfx_MapMsg_Draw state (sh1_mapmsg.c). */
    /* W137: PLAYER_EXTRA().state as the steps set it and the status it writes
     * (New: 1 = not written yet, 2 = the idle pose without a blend); an
     * AnimReset's request; the state his own state machine enters next tick */
    int      semPlState, semPlStatus, semPlNew, semPlReset, semPlNext;
    /* W175: the playback-end-gated PLAYER SetState's pending slot — the
     * armed row (semStates[].playbackGate) defers its fire until the
     * player's playback reaches End (sh1_anm_player_playback_end), the
     * engine's one-shot Prev-latch law; cancelled when the walk leaves
     * the gated step (the engine's gate only polls inside its case). */
    int      semPlGateOn, semPlGateStep, semPlGateState;
    int      drvPhase;
    double   phaseWait;
    Sh1MapMsg msg;
    /* W114-R2: the GLB-EMBEDDED driver table — the room GLB's own
     * cutscenes.<NAME>.driver rows (the GLB-FIRST source; malloc'd at the
     * attach, freed at the next). NULL/0 = no embed (the compiled
     * k_dmsTabFiles fallback stands). glbRow = the cursor (tabRow's
     * twin). */
    Sh1DmsTabRow  *glbRows;
    int            glbRowCount;
    Sh1DmsTabAnim *glbAnims;
    int            glbAnimCount;
    char           glbMapAnmName[24];
    int32_t        glbMapAnmBaseKf;
    int            glbRow;
    /* W118-P0: the verbatim Event_CutsceneTimerAdvance law state —
     * tabWait = the active row's CONCURRENT Event_WaitTimer accumulator
     * (sysStateStepData[1], events_util.c:88-95), lawRow = the row the
     * accumulator belongs to (any cursor change resets it). W118-P1a:
     * npcAnimRow = the last-fired driver NPC SetState row (-1 = none);
     * lastTimerQ12 = the prior tick's timer (a backward timer — the
     * scrub — re-arms the NPC row latch). */
    double         tabWait;
    int            lawRow;
    int            npcAnimRow;
    int32_t        lastTimerQ12;
    /* W122-A4: the driver-semantics walk state — the semantics data is
     * loaded at the attach (sh1_dms_glb_tab_load reads the W122 pinned
     * fields); semN > 0 arms the WALK (the old timer-row walk stands as
     * the no-semantics fallback). The walk's own state: semStep = the
     * engine's sysStateSteps[0]; semEntered[] = the per-step one-shot
     * entry latch (the engine's case body runs every tick but the
     * SetState/spawn/sfx writes are stateStep==0-gated — model.h:146-150);
     * semMsgIdx = the ACTIVE message's msgIdx (-1 = none — the message
     * persists across case changes like the engine's own statics);
     * semAudioIdx = the audioCmds cursor (the driver's D_800E2C64);
     * semWaitAcc/semFadeAcc/semCrossAcc = the per-gate accumulators
     * (reset at every step change — the engine's sysStateStepData[1]). */
    Sh1DmsSemMsg    semMsgs[SH1_DMS_SEM_MSGS];
    Sh1DmsSemState  semStates[SH1_DMS_SEM_STATES];
    Sh1DmsSemSpawn  semSpawns[SH1_DMS_SEM_SPAWNS];
    Sh1DmsSemWait   semWaits[SH1_DMS_SEM_WAITS];
    Sh1DmsSemSfx    semSfx[SH1_DMS_SEM_SFX];
    Sh1DmsSemTimer  semTimers[SH1_DMS_SEM_TIMERS];
    Sh1DmsSemTimerMax semTimerMaxes[SH1_DMS_SEM_TIMER_MAXES]; /* W217-F2 */
    Sh1DmsSemAnimTimer semAnimTimers[SH1_DMS_SEM_STEPS];
    Sh1DmsSemFade   semFades[SH1_DMS_SEM_FADES];
    /* W127: the JUMP graph (unconditional in-case StateStepSet rows) +
     * the AUDIO gates (the Sd_AudioStreamingCheck class pairs) */
    Sh1DmsSemJump     semJumps[SH1_DMS_SEM_JUMPS];
    Sh1DmsSemAudioGate semAGates[SH1_DMS_SEM_AGATES];
    /* W127/F5: the slot attribution reads + the frees + the F8/F11 rows */
    Sh1DmsSemDmsRead  semDmsReads[SH1_DMS_SEM_SLOTS * 4];
    Sh1DmsSemClear    semClears[SH1_DMS_SEM_SLOTS * 4];
    Sh1DmsSemAwait    semAwaits[SH1_DMS_SEM_WAITS];
    Sh1DmsSemTimerSet semTimerSets[SH1_DMS_SEM_TIMERS];
    /* W170: the case bodies' g_SysWork.lightIntensity = Q12(x) writes */
    Sh1DmsSemLightInt semLightInts[SH1_DMS_SEM_LIGHTINTS];
    int               semLightIntsN;
    int32_t           semLightIntBootQ12;   /* the pre-cutscene value the
                                             * END restores when the driver
                                             * has no step==-1 restoration
                                             * row (effects.c:211-218's
                                             * Game_FlashlightAttribsSet is
                                             * the general END law) */
    /* W171: the case bodies' LensFlare_LensFlareDisable/Enable rows */
    Sh1DmsSemLensFlare semLensFlares[SH1_DMS_SEM_LENSFLARES];
    int                semLensFlaresN;
    /* W207 (the spawnmap/twin salvage): the controller twin swap rows +
     * the twin state (0 = the incubator twin, the header.c:152 dispatch
     * default; 1 = the MonsterIncubator twin, armed past the case-8
     * no-vial staging — the bit itself is the ENGINE's dispatch-table
     * write, so it does NOT reset with the segment loads). */
    Sh1DmsSemCtrlTwin semCtrlTwinSwaps[SH1_DMS_SEM_CTRLTWINS];
    int               semCtrlTwinSwapsN;
    int               semCtrlTwinMonster;
    /* W172: the case bodies' WorldEnv_PresetsSet(idx0, idx1) rows */
    Sh1DmsSemEnvPair  semEnvPairs[SH1_DMS_SEM_ENVPAIRS];
    int               semEnvPairsN;
    /* W219: the eased env-transition rows + the carrier advance rows.
     * The var slots themselves live in src/sh1_env.c (one per carrier
     * id — the engine's own file-scope statics, which persist across
     * arms and across the endings' shared D_800F483C carrier). */
    Sh1DmsSemEnvTransition semEnvTransitions[SH1_DMS_SEM_ENVTRANS];
    int               semEnvTransitionsN;
    Sh1DmsSemEnvTransRate semEnvTransRates[SH1_DMS_SEM_ENVTRANSRATES];
    int               semEnvTransRatesN;
    /* W179: the case bodies' WorldGfx_CharaModelTransparentSet /
     * CharaModelMaterialSet rows (the whole-model semi-transparency
     * toggle + the one ABR switch) */
    Sh1DmsSemTransp  semTransps[SH1_DMS_SEM_TRANSP];
    int              semTranspsN;
    Sh1DmsSemMatSet  semMatSets[SH1_DMS_SEM_MATSETS];
    int              semMatSetsN;
    /* W179: the case bodies' fire lit/kill rows (the emitter start + the
     * all-slot clear — the engine's ONLY MAP4_S01 fire path) */
    Sh1DmsSemFireStart semFireStarts[SH1_DMS_SEM_FIRESTARTS];
    int                semFireStartsN;
    Sh1DmsSemFireKill  semFireKills[SH1_DMS_SEM_FIREKILLS];
    int                semFireKillsN;
    /* W215 (glassvis): the case bodies' glass break rows (the
     * sharedFunc_800CCB8C_0_s01 sites — CAFE2's two cafe windows) +
     * semGlassHoldArmed = the one-shot latch of the walk-top hold arm
     * (the double-fire resolution: the armed rows own the break, the
     * module's room-stand-in fixed tick stands down) */
    Sh1DmsSemGlassBreak semGlassBreaks[SH1_DMS_SEM_GLASSBREAKS];
    int                 semGlassBreaksN;
    int                 semGlassHoldArmed;
    /* W199: the case bodies' per-frame saucer rows (the five
     * Channeling-Stone drivers' Particle_UfoSpawn sites) + the
     * walk-side motion-law state — semUfoStepDataQ12 = the engine's
     * sysStateStepData[0] twin of the drift laws (zeroed at every step
     * change, the StateStepIncrement/Reset law, game.h:448-513),
     * semUfoTailAccQ12 = the UFO5 tail's OWN D_800D3C8C accumulator
     * (map6_s02_2.c:437 case-0 init, :576 the post-switch advance on
     * steps 10/12/13 ONLY — never reset between steps, unlike the
     * counter rows' own twin), semUfoBobDir = UFO2's D_800D7D95 vy-bob
     * direction latch (map4_s05.c:397/:429-447) */
    Sh1DmsSemUfoSpawn semUfoSpawns[SH1_DMS_SEM_UFOSPAWNS];
    int               semUfoSpawnsN;
    int               semUfoOverlay;  /* -1 none / 0 MAP1_S03 .. 4 MAP6_S02 */
    int32_t           semUfoStepDataQ12;
    int32_t           semUfoTailAccQ12;
    int               semUfoBobDir;
    int               semUfoLastStep;
    /* W201 (hum): the saucer-hum envelope rows + the walk-side law state
     * — semHumVolQ12 = the driver's own D_800xxxxx envelope accumulator
     * (map1_s03.c:1488/:1463-1468, map4_s05.c:369/:332-352, map5_s01.c
     * :839/:805-824, map6_s01_2.c:732/:699-716, map6_s02_2.c:433/:391-
     * 408 — zeroed at the case-0 entry, held across the steps),
     * semHumTQ12 = the wobble timer (D_800E201C/D_800D7D6C/D_800F0360/
     * D_800D41B4/D_800D3C90 — reset at case 0, advanced per the row's
     * timerPhase/doubleDt law), semHumKeyed = the case-0 key-on latch
     * (the initial attenuation 255 fires ONCE at the step-0 entry,
     * after the sfxCalls row's SD_Call) */
    Sh1DmsSemHumLoop  semHumLoops[SH1_DMS_SEM_HUMLOOPS];
    int               semHumLoopsN;
    int32_t           semHumVolQ12;
    int32_t           semHumTQ12;
    int               semHumKeyed;
    int               semHumLastStep;
    /* W231 (the sfx falloff-law audit): the per-tick falloff rows
     * (sfx.c:250-296 — the Sd_SfxAttributesUpdate OVERWRITE stream;
     * AMUSE1's parasite-bed 1624 voice at steps 9/11/13, the
     * case-13 timer window the engine's own < Q12(202.0f) gate) */
    Sh1DmsSemSfxFalloff semFalloffLoops[SH1_DMS_SEM_FALLOFFS];
    int               semFalloffLoopsN;
    /* W206 (lightcon): the lightsets pose family's rows + the orbit
     * state — semLightOrbitAngleQ12 = the engine's D_800ED5B6 (the
     * q3_12 orbit angle, reset at the AMUSE1/PARK case-0 rows),
     * semLightOrbitBaseQ12 = D_800EBA30 (the base rate; the +50/CLAMP
     * ramp of func_800E636C:3554-3569 never moves it off 0 during the
     * cutscenes — NPC health is NO_VALUE there, the +=50 arm clamps
     * at 0), semLightOrbitExtraQ12 = D_800ED5B4 (the -122 finale rate,
     * AMUSE1 case 21). The advance itself is the func_800E636C twin
     * (map6_s04_2.c:3531-3551): angle += (s64)dt*base >> 12; angle =
     * (((s64)dt*extra >> 12) + angle) & 4095 — per game tick. */
    Sh1DmsSemLightSet semLightSets[SH1_DMS_SEM_LIGHTSETS];
    int               semLightSetsN;
    Sh1DmsSemLightOrbitParam semLightOrbitParams[
                                    SH1_DMS_SEM_LIGHTORBITPARAMS];
    int               semLightOrbitParamsN;
    Sh1DmsSemLightOrbit semLightOrbits[SH1_DMS_SEM_LIGHTORBITS];
    int               semLightOrbitsN;
    int32_t           semLightOrbitAngleQ12;
    int32_t           semLightOrbitBaseQ12;
    int32_t           semLightOrbitExtraQ12;
    /* W181: the case bodies' blood rows (the splash/pool/clear of the
     * func_8005F6B0/func_800625F4/func_8005E70C family) + the LAST3
     * re-fire accumulator (the engine's sysStateStepData[0] twin,
     * zeroed at the interval row's step entry — the engine's own value
     * at entry is a map-global leftover the corpus cannot fix) and the
     * walk's own rng stream for the interval jitter (the engine draws
     * its one global Rng_Rand16, main/rng.c — the module's stream is
     * the family's own twin, the fire family's documented discipline) */
    Sh1DmsSemBloodSplash semBloodSplash[SH1_DMS_SEM_BLOODSPLASHES];
    int                   semBloodSplashN;
    Sh1DmsSemBloodPool    semBloodPools[SH1_DMS_SEM_BLOODPOOLS];
    int                   semBloodPoolsN;
    Sh1DmsSemBloodClear   semBloodClears[SH1_DMS_SEM_BLOODCLEARS];
    int                   semBloodClearsN;
    int32_t               semBloodAccQ12;
    uint32_t              semBloodRng;
    /* W208 (glass-crash): the DRIVR cooldown-countdown twin — the
     * engine's own D_800E1690.field_2 / D_800EA494.field_2 s16 field
     * (map7_s01_2.c:1682-1704 / map7_s02_2.c:2768-2794): seeded at the
     * fn's case 0, decremented every tick the cooldown cases hold, the
     * SFX fires the tick it reads 0 and re-arms. The field is the FN's
     * own state (it carries across the cooldown cases 1->2); the walk
     * seeds it at the first cooldown step it enters and only ticks it
     * at a step that carries a cooldown row. */
    int32_t               semSfxPosAccQ12;
    int                   semSfxPosAccArmed;
    /* W220 (HSPTL2's time-gated doors): the per-step stepData clock
     * + the once-per-step-entry latch mask (the D_800D2738 counter
     * law, map3_s06_2.c case 5/6 + case 27/28) */
    int32_t               semSfxPosOffStep, semSfxPosOffAccQ12;
    int32_t               semSfxPosOffFired;
    /* W197 (vfxwire): the smoke stage rows (the func_800E7944 family —
     * AMUSE1's parasite smoke: the start/re-anchor/shrink/kill stages
     * the engine's driver fires at its own case steps) */
    Sh1DmsSemSmokeStage   semSmokeStages[SH1_DMS_SEM_SMOKESTAGES];
    int                   semSmokeStagesN;
    Sh1DmsSemWeather      semWeathers[SH1_DMS_SEM_WEATHERS];
    int                   semWeathersN;
    /* W148: the timer_C6 ramp rows + the per-slot fade state (the
     * SubCharacter's own timer_C6 values — the draw consumes them) */
    Sh1DmsSemTimerC6  semTimerC6[SH1_DMS_SEM_TIMERS];
    int32_t           semNpcC6[SH1_DMS_SEM_SLOTS];
    int               semTimerC6N;
    int               semEpiStep;   /* the last D_800ED8B0 row fed below */
    /* W135-A1: the pre-switch skip gates + the click latch (the skip
     * bool — OPEN's default-clause steering, map0_s00_2.c:199-215) */
    Sh1DmsSemSkipGate semSkipGates[SH1_DMS_SEM_SKIPGATES];
    int             semSkipGatesN;
    int             semSkipUsed;    /* OPEN's `skip` bool (the END variant) */
    int             semSkipClick;   /* this tick's Pad click (one-shot latch) */
    Sh1DmsSemStepRow semStepInc[SH1_DMS_SEM_STEPS];
    Sh1DmsSemStepRow semStepReset[SH1_DMS_SEM_STEPS];
    Sh1DmsSemFall   semFalls[SH1_DMS_SEM_STEPS];
    int             semFallsN;
    Sh1DmsSemCross   semCross[SH1_DMS_SEM_STEPS];
    Sh1DmsSemSongChange semSongChange[SH1_DMS_SEM_STEPS];
    Sh1DmsSemRumble  semRumble[SH1_DMS_SEM_STEPS];
    Sh1DmsSemVibPlay semVibPlays[SH1_DMS_SEM_STEPS];
    int             semMaxStep[SH1_DMS_SEM_FNS];
    int             semMsgsN, semStatesN, semSpawnsN, semWaitsN;
    /* W187: the spawn-pending pass is due on the next walk tick (set at
     * every arm — sh1_dms_sem_reset; the boot's chara staging creates
     * the instances AFTER the attach, so the pass cannot run there) */
    int             semSpawnPending;
    int             semSfxN, semTimersN, semFadesN;
    int             semTimerMaxesN;   /* W217-F2: the standalone lifts */
    int             semAnimTimersN;   /* W187: KITCHEN1's anim clock */
    int             semStepIncN, semStepResetN, semCrossN, semRumbleN;
    int             semSongChangeN;   /* W181: the sticky song rows */
    int             semVibPlayN;
    int             semJumpsN, semAGatesN;
    int             semDmsReadsN, semClearsN, semAwaitsN, semTimerSetsN;
    /* W127/F3: the fn groups + the walk's current group + the per-group
     * step cursor (the sequential sub-driver hand-off state) */
    int             semFnGroups, semFnIdx;
    /* W195R: the per-fn-group dispatch class (the fn-group terminal
     * hand-off's own law) — 0 sequential (the walk hands off to the
     * next group), 1 event (the groups are separate g_MapEventFuncs
     * rows — never auto-follow; A1 §6 D-2a), 2 event-chain (the
     * hand-off rides the MAP_EVENTS Tick scan GATED ON ITS SAVEGAME
     * FLAG — UFO5's EventFlag_469, map_events.c:93-101 — which the
     * headless replay holds FALSE, so the walk never auto-follows it
     * either: the same END as the event class + the flag-gate reason
     * on the trace; the flag-TRUE branch stays reachable through the
     * chain gate at the terminal — the next group's eventArms
     * requiredFlag read through the in-session event-flag state, the
     * same law the worldobj scanner enforces at events_main.c:80-83,
     * plus the FOGPOC_SEMCHAIN_FOLLOW test seam). The compiled loader
     * copies k_semCDrivers' disp[]; the EMBED loader reads the embed
     * fnGroups' own "dispatch" field (an OLD embed without the field
     * defaults 0 — the pre-W195 sequential behavior, documented). */
    int8_t          semFnDisp[SH1_DMS_SEM_FNS];
    /* W127/F5: the NPC slot table (the live slot -> chara map; the
     * spawn timeline + the dmsReads seeds) */
    char            semSlots[SH1_DMS_SEM_SLOTS][24];
    int             semSlotSeeded[SH1_DMS_SEM_SLOTS];
    int             semStep;
    int             semAtStep;   /* W137: the step whose case body ran last
                                  * (-1 = none): the step-exit calls fire
                                  * once semStep has moved off it */
    unsigned char   semEntered[SH1_DMS_SEM_STEPS];
    /* W189: the audio-gate spawns2 rows' fired latch — the class-3 rows
     * (LAST3 case 36 / ENDAA case 13) fire on the tick the gate PASSES
     * (the engine re-tests the branch every tick the step holds,
     * map7_s03_3.c:6368-6372), never at the step's entry — the entry
     * latch above must not suppress them. Indexed by the ACTIVE row
     * list's own order (embed rows / compiled rows). */
    unsigned char   semS2AGateFired[SH1_DMS_SEM_A7ROWS];
    int             semMsgIdx;
    int             semAudioIdx;
    /* W197-1: the split-second-half boot's audio-cursor seed latch —
     * consumed ONCE at the walk's first tick (never re-armed by a
     * sh1_dms_sem_reset: the E-SPLIT re-arm and the scrub-back keep
     * their own cursor laws; only sh1_dms_player_init clears it, so a
     * K_R restart re-seeds exactly like a fresh boot) */
    int             semAudioSeedDone;
    /* W227: the boot-visibility pass latch — ONCE per player init (the
     * segment hand-offs' sem re-arms must NOT re-run it: a chara a
     * earlier segment spawned PERSISTS across the fn boundary exactly
     * like the engine's slot — the god born in the god-birth stays on
     * screen through E70F0 and the farewell until its own 9490) */
    int             semVisBootDone;
    /* W234: THE STEP-22 ONE-SHOT LATCH — the engine's D_800F481B
     * (map7_s03_3.c:6017-6039): the case-22 sub-branch ladder's own
     * counter (0 -> 1 at the t>230 crossing: the Alessa Clear :6020 +
     * func_800E1788(2) :6022; 1 -> 2 at t>260, :6027-6030 the pure
     * bump; 2 -> 3 at t>285: func_800E1788(3) :6036).  Resets ONLY at
     * sh1_dms_player_init — the master's case-0 init block twin
     * (D_800F481B = 0 at :5296); the fn-group hand-offs never touch it
     * (the engine's global survives the fn boundary). */
    int             semD800F481B;
    double          semWaitAcc, semFadeAcc, semCrossAcc, semHoldAcc;
    /* W195R: the W103-A input-gate's own TICK counter. The reference's
     * hold law is tick-COUNT-keyed, NOT dt-integrated: the emulator's
     * pads() counts one `hold++` per emulated MainLoop tick while
     * (isMsgStringSet && g_MapMsg_AudioType == None) and asserts the X
     * click (raw pad 0x4000 = the NTSC default config's `enter`,
     * settings_reset.c:44) on every `hold && hold % 30 == 0` tick
     * (cutscene-emulator scene.inc:42 — "a text without voice waits
     * for the player: confirm it after a second"; all.py sets E_YES=1
     * so the click drives the Enter path with selectedEntryIdx 0 ->
     * SelectEntry0). ONE walk tick = ONE MainLoop iteration (the W181
     * cadence walk), so the law here is 30 TICKS — a 1.0-second
     * accumulator equals 30 ticks ONLY on the 2.0-vb ladder rungs: 61
     * ticks on the 1-vb rungs (GARAGE1 steps 5/6/8 — the old form held
     * msg 24's pages 2x the reference), ~20 on the 3-4-vb rungs. The
     * counter counts the page's DISPLAY ticks: the emulator's hold
     * starts on the page's first display tick (the INIT tick's pads
     * read isMsgStringSet still false) and carries through a voiceless
     * chain (the successor's own 30th display tick is the next
     * hold%30 click — the chain tick itself is consumed by the click
     * that chained; the counter resets at the message INIT, the
     * emulator's `else hold = 0` on the isMsgStringSet-false gap
     * between two messages). */
    int             semMsgHoldTicks;
    /* W156-D: the counter-jump stage's own accumulator — the bespoke
     * static the guard tests accrues g_DeltaTime inside the case body;
     * the (step, fn) pair re-arms it (a self-resetting law: the engine's
     * counter keeps its value across the corpus's linear walks, and no
     * corpus driver re-enters its counter step) */
    double          semCountAcc;
    int             semCountStep, semCountFn;
    /* W134-W2a: THE CHAIN + THE COMPILED SEMANTICS SOURCE — the A7
     * fields the W127-era GLB embeds do not carry (chain, spawns2,
     * dmsLoads, machineSets, dmsIndexWrites, the fnGroups'
     * dispatch classes) come from the GENERATED compiled tables
     * (sh1_dms_dr_tab.h <- tools/gen_cutscene_drivers.py <- tools/
     * driver_semantics.json — the same data the embeds carry for the
     * W127 fields, so the two sources never disagree). semC = the
     * armed driver's compiled entry (the dispatch classes + the
     * A7 rows); semChain = the master chain when the driver is one of
     * its default-path sub-drivers (LAST12/LAST5 — the armed fn is
     * among the chain's no-flags segments; the vial/449-branch
     * entries LAST3/LAST4/ENDAA/... walk standalone); semSeg = the
     * segment cursor; semSegDms = the ACTIVE segment's DMS base (the
     * dmsLoads rows' re-arm owns the container — the segment load
     * never re-arms past it); semDmsOff = the NO_VALUE sentinel latch
     * (a timerSets row with raw "NO_VALUE" — the DMS-off window,
     * A1 §6 D-10: the per-tick body gates on g_Cutscene_Timer >= 0,
     * map0_s00_2.c:227 — the samplers FREEZE, the timer is never
     * floored to 0; the next >= 0 write ends the window). */
    const Sh1SemCDriver *semC;
    const Sh1SemCChain  *semChain;
    const Sh1SemCDriver *semSegDrv;
    char                semSegDms[24];
    int                 semSeg;
    int                 semDmsOff;
    /* W135-A4: the container-swap hand-off latch — the walk followed a
     * dmsLoads row into its successor entry's rows (AMUSE2 -> AMUSE2B,
     * the engine's ONE fn func_800E3EF4 walking 0-66 over the swapped
     * FS_BUFFER_14); the latch is the belt against a self-referencing
     * pair of compiled entries looping the terminal hand-off. */
    int                 semSwapDone;
    /* W137: THE TWO DMS BUFFERS — the finale keeps two DMS files resident
     * and samples D_800ED230[D_800F4806] (Map_CutsceneObjectsUpdate,
     * map7_s03_3.c:5187-5253). `dms` is the file being sampled and
     * semDmsBuf the FS_BUFFER it sits in; semDmsIdle/semDmsIdleBuf are the
     * other file and its buffer. 0 = no row has named the buffer yet. */
    Sh1Dms              semDmsIdle;
    int                 semDmsBuf, semDmsIdleBuf;
    /* W135-A2 (A5 D5/D6/D4): THE SCRIPTED-CAMERA STATE — the camSet rows
     * latch their constants here (the engine's vcWork.cam_tgt_pos/
     * watch_tgt_pos after the case body's Event_CameraPositionSet/
     * LookAtSet writes, events_util.c:582-713); semFeedFn[] marks the
     * fnGroups carrying the DMS-feed tail (the post-switch
     * vcUserCamTarget/vcUserWatchTarget pairs — map0_s00_2.c:231-232 —
     * the fn's own per-tick camera source); semCamShiftXQ12 = the UFO3
     * world-shift delta (map5_s01.c:1044-1049, applied INSIDE the feed
     * — both camera targets AND the HERO actor — under the feed's own
     * `g_Cutscene_Timer >= Q12(0.0f)` gate). semCamWarp = the row's
     * warp_cam_f (the hard-glue class; the walk's replay always glues —
     * the warp=false scripted-blend family has no corpus site). */
    int32_t semCamPosQ12[3], semCamWatchQ12[3];
    int      semCamArmed, semCamWarp;
    unsigned char semFeedFn[SH1_DMS_SEM_FNS];
    int32_t  semCamShiftXQ12;
    /* W167 (HALLWAY audit): the hero-rotation offset -- the
     * PLAYER_CHARA().rotation.vy += Q12_ANGLE(deg) twin of the
     * camShift family (map7_s02_2.c:2255 +192 HALLWAY;
     * map6_s04_2.c:3404 +256 LOOKAR): a CONSTANT Q3.12 angular
     * offset on the HERO actor's DMS-rotation sample, applied
     * inside the feed under the same gates as the camShift actor
     * twin (the sample is overwritten every feed tick, so the
     * += never accumulates). 0 = no write (42 drivers). */
    int32_t  semHeroRotYQ12;
    /* W136-T4: the embed's OWN A7 row families (cams/boneCams/dmsLoads/
     * machines/dmsIndex/spawns2 — the malloc'd kinds; jumps/agates/
     * skipGates ride the existing fixed arrays). NULL/0 = the embed
     * carried none (the compiled tables serve — the same law the
     * msgs/states arrays follow on the no-embed fallback). */
    Sh1DmsSemCam      *semCams;     int semCamsN;
    Sh1DmsSemBoneCam  *semBoneCams; int semBoneCamsN;
    Sh1DmsSemDmsLoad  *semDmsLoads; int semDmsLoadsN;
    Sh1DmsSemMachine  *semMachines; int semMachinesN;
    Sh1DmsSemDmsIndex *semDmsIndex; int semDmsIndexN;
    Sh1DmsSemSpawn2   *semSpawn2s;  int semSpawn2sN;
} Sh1DmsPlayer;

/* the singleton --cutscene player (sh1_main.c boots it; the LiveApp copies
 * the ovr struct — the player must outlive every copy's ->cut pointer) */
Sh1DmsPlayer g_cutPlayer;

static void sh1_dms_player_init(Sh1DmsPlayer *p, double rate) {
    /* NOTE: does NOT touch p->dms — the caller loads the file INTO it
     * first (sh1_main.c: sh1_dms_load(&p->dms, ...) THEN init). Only the
     * playback state is initialized. */
    /* W214 (V1-verified): the engine global boots NO_VALUE (map2_s01_2.c:176
     * 'q19_12 g_Cutscene_Timer = NO_VALUE;') and the per-tick feed gate is
     * 'if (g_Cutscene_Timer >= Q12(0.0f))' (map0_s00_2.c:227) — CLOSED from
     * boot until a case body writes the timer. Booting 0 here opened the
     * feed from arm-time for the 9 drivers with NO step-0 timerSet row
     * (AMUSE2B, DWSTWY, ENDAA, ENDAB, ENDBA, ENDBB, LAST12, LOCKER, OPEN —
     * the load-wait window class): the camera sampled keyframe 0 while the
     * engine held its pre-cutscene standing shot until the driver's own
     * write (e.g. OPEN case 2, map0_s00_2.c:132). -1 alone is NOT enough —
     * player_step's floor (12146 'timerQ12 < 0 && !semDmsOff') would zero
     * it on the first tick — so semDmsOff boots 1 too (the latch the first
     * timerSet >= 0 write clears at 9117-9119; the 8 boot-NO_VALUE drivers'
     * writes keep it, 9111-9113, matching the engine's own NO_VALUE write). */
    p->timerQ12 = -1;
    p->ended = 0;
    p->driver = NULL;
    p->driverRow = 0;
    p->tabIdx = -1;
    p->tabRow = 0;
    p->rateScaleQ12 = DMS_Q12(1.0);
    p->drvPhase = 0;
    p->phaseWait = 0.0;
    memset(&p->msg, 0, sizeof(p->msg));
    /* W114-R2: the GLB tab arrays are the ATTACH's — freed HERE too (a
     * re-init without a fresh attach must not leak the prior embed's
     * rows), then NULL so a never-attached player cannot free garbage */
    free(p->glbRows);
    free(p->glbAnims);
    p->glbRows = NULL;
    p->glbRowCount = 0;
    p->glbAnims = NULL;
    p->glbAnimCount = 0;
    p->glbMapAnmName[0] = 0;
    p->glbMapAnmBaseKf = 0;
    p->glbRow = 0;
    /* W136-T4: the embed's malloc'd A7 rows ride the same ownership */
    free(p->semCams);   free(p->semBoneCams);  free(p->semDmsLoads);
    free(p->semMachines); free(p->semDmsIndex); free(p->semSpawn2s);
    p->semCams = NULL;      p->semCamsN = 0;
    p->semBoneCams = NULL;  p->semBoneCamsN = 0;
    p->semDmsLoads = NULL;  p->semDmsLoadsN = 0;
    p->semMachines = NULL;  p->semMachinesN = 0;
    p->semDmsIndex = NULL;  p->semDmsIndexN = 0;
    p->semSpawn2s = NULL;   p->semSpawn2sN = 0;
    /* W118: the verbatim-law state (a fresh arm = a fresh case table) */
    p->tabWait = 0.0;
    p->lawRow = 0;
    p->npcAnimRow = -1;
    p->lastTimerQ12 = 0;
    /* W122-A4: the semantics-walk state (the DATA itself is the attach's —
     * sh1_dms_driver_attach reloads it per arm; this init only resets the
     * WALK cursors) */
    p->semStep = 0;
    p->semAtStep = -1;
    memset(p->semEntered, 0, sizeof(p->semEntered));
    memset(p->semS2AGateFired, 0, sizeof(p->semS2AGateFired));
    p->semMsgIdx = -1;
    p->semAudioIdx = 0;
    p->semAudioSeedDone = 0;   /* W197-1: the boot seed runs at the first walk tick */
    p->semVisBootDone = 0;     /* W227: the boot-visibility pass runs at the first walk tick */
    p->semD800F481B = 0;       /* W234: the D_800F481B latch (map7_s03_3.c:5296's boot reset) */
    p->semWaitAcc = p->semFadeAcc = p->semCrossAcc = p->semHoldAcc = 0.0;
    p->semMsgHoldTicks = 0;   /* W195R: the W103-A tick counter */
    p->semPlState = p->semPlStatus = p->semPlNew = 0;   /* W137: Harry's state (PlayerState_None) */
    p->semPlReset = p->semPlNext = 0;
    p->semPlGateOn = 0;   /* W175: the deferred row dies with the arm */
    p->semPlGateStep = p->semPlGateState = 0;
    p->semCountAcc = 0.0; p->semCountStep = -1; p->semCountFn = -1;
    p->semJumpsN = 0;
    p->semAGatesN = 0;
    p->semFallsN = 0;
    /* W135-A1: the skip-gate state (the walk's own; the data loads at
     * the attach) */
    p->semSkipGatesN = 0;
    p->semSkipUsed = 0;
    /* W207 (the spawnmap/twin salvage): the controller twin state — the
     * engine's dispatch-table default is the incubator twin
     * (charaUpdateFuncs[Chara_Incubator] = Incubator_Update,
     * map7_s03/header.c:152); a fresh boot starts there (the master's
     * case-0 func_800E94AC restore, map7_s03_3.c:5316, re-writes the
     * same value at every finale entry). The ROWS reset with the
     * arm; the BIT is the engine's table write — only the boot (here)
     * re-writes it. */
    p->semCtrlTwinMonster = 0;
    p->semCtrlTwinSwapsN = 0;
    sh1_anm_incubator_twin_set(0);
    p->semSkipClick = 0;
    p->semFnGroups = p->semFnIdx = 0;
    memset(p->semFnDisp, 0, sizeof(p->semFnDisp));   /* W195R */
    memset(p->semSlots, 0, sizeof(p->semSlots));
    memset(p->semSlotSeeded, 0, sizeof(p->semSlotSeeded));
    /* W134-W2a: the chain + the compiled-source state */
    p->semC = NULL;
    p->semChain = NULL;
    p->semSegDrv = NULL;
    p->semSegDms[0] = 0;
    p->semSeg = 0;
    p->semDmsOff = 1;   /* W214: the NO_VALUE boot — see the timerQ12 init
                         * above; the first timerSet >= 0 write clears it */
    p->semSwapDone = 0;
    /* W137: the idle DMS buffer (a chain segment's sem_reset must not touch
     * it — the finale preloads across segments) */
    sh1_dms_free(&p->semDmsIdle);
    p->semDmsBuf = p->semDmsIdleBuf = 0;
    /* W135-A2: the scripted-camera state (the arm resets it — a fresh
     * cutscene has no latched camera; the PRE-DMS boot pose falls back
     * to the DMS keyframe exactly like the engine's map-load boot) */
    memset(p->semCamPosQ12, 0, sizeof(p->semCamPosQ12));
    memset(p->semCamWatchQ12, 0, sizeof(p->semCamWatchQ12));
    p->semCamArmed = 0;
    p->semCamWarp = 0;
    memset(p->semFeedFn, 0, sizeof(p->semFeedFn));
    p->semCamShiftXQ12 = 0;
    p->semHeroRotYQ12 = 0;
    /* W170: the world-light multiplier's pre-cutscene value — the END
     * restores it when the driver carries no default-clause row
     * (effects.c:211-218's Game_FlashlightAttribsSet is the END law) */
    p->semLightIntBootQ12 = sh1_scene_light_intensity_q12_get();
    sh1_mapmsg_clear();
    p->rateQ12 = (int32_t)(rate * (double)(1 << DMS_Q12_SHIFT));
    if (p->rateQ12 < 1) p->rateQ12 = 1;    /* 0 would freeze the cutscene */
}

/* ==================================================================== */
/* W183-E1b: THE EVENT-FLAG STATE — the E-SPLIT surface's savegame side.  */
/* ==================================================================== */
/* The engine's savegame eventFlags[52] (s_Savegame, savegame.h:57 — the
 * e_EventFlag bit space, event_flags.h: None 0, the plain EventFlag_NNN
 * members, the NAMED members, EventFlag_MapMark_Begin 867) with the
 * accessors' own bit-law VERBATIM (savegame.h:148-191):
 *   Savegame_EventFlagGet(flagIdx)    eventFlags[flagIdx >> 5] &  (1u << (flagIdx & 0x1F))
 *   Savegame_EventFlagSet(flagIdx)    eventFlags[flagIdx >> 5] |= 1u << (flagIdx & 0x1F)
 *   Savegame_EventFlagClear(flagIdx)  eventFlags[flagIdx >> 5] &= ~(1u << (flagIdx & 0x1F))
 * A render engine has no savegame FILE — this is the in-session model the
 * E-SPLIT chain drives: the driver fns' own flagWrites (the case bodies +
 * the default-clause END rows), the map events' completeFlag writes (the
 * EventCallback arm law, the Fmv state, the EventSetFlag fire), and the
 * E2E gate's staged flags. An out-of-range index (the NAMED -1 token, a
 * value past 52*32) reads FALSE and writes nowhere — the engine-faithful
 * fresh-session form for every unresolved token. Non-static: the worldobj
 * scanner (sh1_worldobj.c, a LATER unity component) consults it for
 * Event_Update's flag gates. */
uint32_t g_sh1xEventFlags[52];

int sh1x_event_flag_get(int idx) {
    if (idx < 0 || idx >= (int)(sizeof(g_sh1xEventFlags) /
                                sizeof(g_sh1xEventFlags[0])) * 32)
        return 0;   /* -1 = the NAMED token's never-set form */
    return (g_sh1xEventFlags[idx >> 5] & (1u << (idx & 0x1F))) != 0;
}

void sh1x_event_flag_set(int idx) {
    if (idx <= 0 || idx >= (int)(sizeof(g_sh1xEventFlags) /
                                 sizeof(g_sh1xEventFlags[0])) * 32) {
        LOG_INFO("[cutscene] the flag write EventFlag_%d — OUT OF RANGE, "
               "not written (the NAMED/None token's own form; the engine's "
               "52-word savegame array, savegame.h:57)\n", idx);
        return;
    }
    g_sh1xEventFlags[idx >> 5] |= 1u << (idx & 0x1F);
}

void sh1x_event_flag_clear(int idx) {
    if (idx <= 0 || idx >= (int)(sizeof(g_sh1xEventFlags) /
                                 sizeof(g_sh1xEventFlags[0])) * 32) {
        LOG_INFO("[cutscene] the flag clear EventFlag_%d — OUT OF RANGE, "
               "not written (the NAMED/None token's own form)\n", idx);
        return;
    }
    g_sh1xEventFlags[idx >> 5] &= ~(1u << (idx & 0x1F));
}


/* ---- W96: the ported map-driver scripts ---------------------------------
 * The event-step state machines that DRIVE a .DMS are compiled C in each
 * map overlay (the design doc §1: "a cutscene is a map event state
 * machine"); the DMS alone carries camera+actor keyframes, NOT the
 * timer's rate schedule, the anim-state switches, or the map messages.
 * The player below ports the drivers' own timer law VERBATIM — the
 * opening (MapEvent_CutsceneOpening, map0_s00_2.c:105-226):
 *   step 3:  Event_CharaAnimCmdExecute(SetState, PLAYER, 53, false)
 *            -> PlayerState_WalkForward -> sharedFunc_800CDAA8_0_s02
 *               clamps moveSpeed Q12(1.4) and sets anim status
 *               ANIM_STATUS(HarryAnim_WalkForward=2,false)=4 — the base
 *               walk blend (HARRY_BASE_ANIM_INFOS row 4 -> 5, kf 1-23,
 *               variable duration 22.0 kf/s)
 *   step 4:  g_Cutscene_Timer = MIN(timer + dt*Q12(10.0), Q12(22.0))
 *   step 5:  SetState(74) -> PlayerState_Unk74 -> func_8007FB94 scans
 *            g_MapHeaderTable_38, row 14 {0x6968, 0x15E, 0x39E, 0x3CC}
 *            -> status 0x68=104 — the map0_s00 map anim 52 blend
 *            (HARRY_M0S00_ANIM_INFOS rows 28 -> 29: PlayOnce kf 926-972
 *            @4.0 kf/s, the self-link holds the final frame; global kf
 *            676+ = the headerless HB_M0S00.ANM block, FS_BUFFER_4)
 *   step 6:  MIN(timer + dt*Q12(8.0),  Q12(26.0))
 *   steps 7-10: MIN(timer + dt*Q12(4.0), Q12(72.0))
 * (the timer law and the caps are map0_s00_2.c:142-177 VERBATIM; the
 * 926-972 one-shot is 46 kf @ 4 kf/s = 11.5 s == the 26->72 rate-4
 * span — the driver's own lockstep).
 * Other .DMS files keep the single-rate fallback until their map
 * drivers are ported (each is its own overlay function). */
typedef struct Sh1DmsDriverRate {
    int32_t fromQ12;   /* the row owns timer >= from */
    int32_t capQ12;    /* the step's own MIN(timer, cap) */
    int32_t rateQ12;   /* Q12(rate) — playback frames per second */
} Sh1DmsDriverRate;

typedef struct Sh1DmsDriverAnim {
    int32_t atQ12;        /* the SetState fires when the timer reaches it */
    int     playerState;  /* the e_PlayerState value (53/74, player.h:125/:146) */
    int     status;       /* the resolved packed anim status (the chain above) */
} Sh1DmsDriverAnim;

typedef struct Sh1DmsDriver {
    const char            *dmsName;    /* the upper-cased base-name match */
    const Sh1DmsDriverRate *rates;
    int                    rateCount;
    const Sh1DmsDriverAnim *anims;      /* timer-sorted, the LAST atQ12<=timer wins */
    int                    animCount;
    const char            *mapAnmName; /* the headerless map ANM (NULL = base only) */
    int32_t                mapAnmBaseKf; /* its global keyframe base (676) */
    /* W99: the OPENING's map-message schedule + the terminal holds —
     * map0_s00_2.c's EventStates 7..13 (the driver's OWN overlay's
     * map_msgs.inc — MAP0_S00's rows 15/16/19, VERBATIM strings):
     *   state 7  (timer >= 26):  DisplayMapMsg(15) "Cheryl. Where could
     *                             you be?" (~J0(2.5) timer)
     *   state 8  (msg 15 done):   WaitTimer(0.8)
     *   state 9  (wait done):    DisplayMapMsg(16) "It's strange..."
     *                             (~J0(1.5))
     *   state 10 (msg 16 done):  timer runs to 72
     *   state 11 (timer >= 72):  WaitTimer(1.5)
     *   state 12 (hold done):     DisplayMapMsg(19) "Cheryl." (~J0(3.0))
     *   state 13 (msg 19 done):  WaitTimer(1.0) -> default: the release
     * The messages gate the STATE (Event_DisplayMapMsg advances only on
     * Gfx_MapMsg_Draw's > Idle return, events_util.c:185-196) while the
     * TIMER itself keeps its rate-4 law through states 7-10 — the timer
     * law is the rate rows'; the sub-machine only gates the terminal
     * release. NULL msgState7 = no sub-machine (the single-rate files). */
    const char            *msgState7;   /* MAP0_S00 msg 15 */
    double                 waitState8;  /* Event_WaitTimer Q12(0.8) */
    const char            *msgState9;   /* msg 16 */
    /* V54: msg 16 is '\0' (Terminate)-formed — the engine CHAINS it to
     * msgs 17 and 18 on each ~J timer expiry (map_msg.c:229-283;
     * Gfx_MapMsg_Draw advances g_MapMsg_CurrentIdx itself, the driver
     * state does NOT advance until the ~E-formed msg 18 finishes —
     * map0_s00_2.c's state 9 waits ~6.5 s of chained dialog, not msg
     * 16's own 1.5 s). The successors: MAP0_S00 map_msgs.inc rows
     * 17/18, VERBATIM. */
    const char            *msgState9Chain[4];  /* msgs 17, 18 (NULL-term ok) */
    int                    msgState9ChainN;
    const char            *msgState12;  /* msg 19 (the terminal) */
    double                 waitState11; /* Q12(1.5) */
    double                 waitState13; /* Q12(1.0) */
} Sh1DmsDriver;

/* W101: the generated per-DMS timer-schedule table — the 40 decomp-proven
 * non-OPEN files (tools/gen_cutscene_drivers.py from room_cutscene_table
 * .json; HIDDEN1/KITCHEN1/LAST12 have no extracted rows yet — the fallback
 * law covers them). The generic walk in sh1_dms_player_step replays each
 * file's OWN rate schedule: the engine's Event_CutsceneTimerAdvance /
 * inline MIN / add idioms, one row per distinct timer law in
 * state-machine order (consecutive duplicates collapsed).
 * W102: the table now ALSO carries each file's PLAYER anim-status
 * schedule (k_dmsTabAnims — the SetState rows from tools/cutscene_anim
 * _status.json, timer-sorted {atQ12, status}) + the map-ANM name/base
 * for the files whose resolved statuses are >= the map range 76. The
 * anim application rides the SAME edge-triggered law the OPEN driver's
 * Sh1DmsDriverAnim rows use (the selfview call site, unchanged); the
 * APIs below grew the table branch only. status -1 = UNRESOLVED (the
 * map's g_MapHeaderTable_38 unreconstructed in the decomp — the
 * engine's own no-row-matching write-nothing law). */
/* (the #include itself moved ABOVE the player struct — W114-R2: the
 * player's GLB-side schedule fields use the row types. The generated
 * tables below this point are unchanged.) */

/* the OPEN.DMS script (MapEvent_CutsceneOpening, VERBATIM rows) */
static const Sh1DmsDriverRate s_openRates[] = {
    { DMS_Q12(0.0),  DMS_Q12(22.0), DMS_Q12(10.0) },
    { DMS_Q12(22.0), DMS_Q12(26.0), DMS_Q12(8.0)  },
    { DMS_Q12(26.0), DMS_Q12(72.0), DMS_Q12(4.0)  },
};
static const Sh1DmsDriverAnim s_openAnims[] = {
    { DMS_Q12(0.0),  53, 4   },  /* WalkForward -> base walk blend  */
    { DMS_Q12(22.0), 74, 104 },  /* Unk74 -> map anim 52 blend     */
};
/* W99: MAP0_S00's map_msgs.inc rows 15/16/19 — VERBATIM (map0_s00/
 * map_msgs.inc:3-5 + the shared 0-14 block above them). The '~J0(x)'
 * code arms the display timer; '_' is the message space. */
static const char s_openMsg15[] = "~J0(2.5)\tCheryl.__Where_could_you_be? ~E ";
static const char s_openMsg16[] = "~J0(1.5)\tIt's_strange... ";
/* V54: the '\0'-chain successors — map_msgs.inc rows 17/18 VERBATIM
 * (msg 16 Terminate-forms into 17; 17 Terminate-forms into 18; 18's
 * ~E finishes -> the driver state advances). */
static const char s_openMsg17[] = "~J0(2.0)\tIt's_quiet.__Too_quiet. ";
static const char s_openMsg18[] = "~J0(3.0)\tThis_place_is ~N\n\t\t\tlike_a_ghost_town. ~E ";
static const char s_openMsg19[] = "~J0(3.0)\tCheryl. ~E ";
static const Sh1DmsDriver s_openDriver = {
    "OPEN.DMS", s_openRates, 3, s_openAnims, 2, "HB_M0S00.ANM", 676,
    s_openMsg15, 0.8, s_openMsg16,
    { s_openMsg17, s_openMsg18 }, 2,
    s_openMsg19, 1.5, 1.0,
};

/* ---- W114-R2: the GLB-EMBEDDED driver table (the attach's GLB source) --
 * The room GLB's cutscenes.<NAME>.driver node carries the SAME rows the
 * gen_cutscene_drivers output compiles in (rows/anims/mapAnm — see the
 * embed tool's DRIVER_LAW note); the player walks them with the IDENTICAL
 * law of the compiled branch (floor clamp-up / advance / cap / the
 * autoAdvance on the NEXT tick / the latch; the last row's cap = the
 * driver's own exit, the A1-F1 law). */

/* the GLB label split — the GLB-first load writes d->path as
 * "<roomglbpath>/<NAME>"; this recovers the room GLB path (the prefix
 * before the last '/' ends in .glb). 0 = a plain path (a loose-loaded
 * file: no GLB driver to read; the compiled fallback stands). */
static int dms_glb_label_split(const char *path, char *glbOut, size_t cap) {
    if (!path) return 0;
    const char *slash = strrchr(path, '/');
#ifdef _WIN32
    { const char *bs = strrchr(path, '\\');
      if (bs && (!slash || bs > slash)) slash = bs; }
#endif
    if (!slash || slash == path) return 0;
    size_t n = (size_t)(slash - path);
    if (n < 5 || n >= cap) return 0;
    /* the .glb suffix test, case-insensitive (no <strings.h> in the
     * unity build's platform layer — the local compare) */
    {
        const char *e = path + n - 4;
        char a[5];
        for (int i = 0; i < 4; i++) a[i] = (char)toupper((unsigned char)e[i]);
        if (memcmp(a, ".GLB", 4) != 0) return 0;
    }
    memcpy(glbOut, path, n);
    glbOut[n] = 0;
    return 1;
}

/* the prior attach's GLB rows (every attach re-derives; the player init
 * frees them too for the disarm path) */
static void sh1_dms_glb_tab_free(Sh1DmsPlayer *p) {
    free(p->glbRows);
    free(p->glbAnims);
    p->glbRows = NULL;
    p->glbRowCount = 0;
    p->glbAnims = NULL;
    p->glbAnimCount = 0;
    p->glbMapAnmName[0] = 0;
    p->glbMapAnmBaseKf = 0;
    p->glbRow = 0;
    /* W127/F4: the semantics msgs' malloc'd page runs (the disarm side
     * of the same ownership the loader re-frees at each re-arm) */
    for (int i = 0; i < p->semMsgsN; i++) {
        free(p->semMsgs[i].pages);
        p->semMsgs[i].pages = NULL;
        p->semMsgs[i].nPages = 0;
    }
    p->semMsgsN = 0;
    /* W136-T4: the embed's malloc'd A7 rows (the same ownership) */
    free(p->semCams);   free(p->semBoneCams);  free(p->semDmsLoads);
    free(p->semMachines); free(p->semDmsIndex); free(p->semSpawn2s);
    p->semCams = NULL;      p->semCamsN = 0;
    p->semBoneCams = NULL;  p->semBoneCamsN = 0;
    p->semDmsLoads = NULL;  p->semDmsLoadsN = 0;
    p->semMachines = NULL;  p->semMachinesN = 0;
    p->semDmsIndex = NULL;  p->semDmsIndexN = 0;
    p->semSpawn2s = NULL;   p->semSpawn2sN = 0;
}

/* W155-A (the T2-A repair): THE GUARD-CLASS BRANCH LAW — the class of a
 * savegame-guarded row derives from the guard text's BRANCH STRUCTURE
 * (the decomp's own C semantics), never from which token the string
 * starts with. The headless default replays every savegame flag FALSE
 * (the fresh-game walk), so the question per row is: does the row's
 * branch FIRE under all-flags-FALSE? The extractor's guard text is a
 * chain of branch components joined by " && ":
 *   "if (COND) { && if (COND2) {"   — the row sits in the TRUE branch
 *                                     of COND2 under COND
 *   "COND { && else (of CHAIN) {"   — the row sits in the ELSE of
 *                                     CHAIN's own last if
 * A component "if (COND)" fires under all-flags-FALSE iff COND requires
 * no flag TRUE: a NON-negated Savegame_EventFlagGet term requires it
 * (rejected); a negated term — !Savegame_EventFlagGet — fires exactly
 * when the flag IS FALSE (fires in the default); a condition with no
 * savegame term at all is runtime-only (the walk cannot evaluate it —
 * the class answers only the FLAG question, so it does not block).
 * A component "else (of CHAIN)" fires under all-flags-FALSE iff the
 * CHAIN's own LAST if-component DOES require a flag TRUE (the else of a
 * flag-TRUE if fires when the flag is FALSE; the else of a negated-flag
 * if needs the flag TRUE — rejected).
 * The row is class 2 (fires in the default) when EVERY component fires,
 * class 1 (the loud reject) when ANY component requires a flag TRUE.
 * The two rows the old `starts with "if ("` heuristic misclassed: UFO5
 * case 10's ELSE (map6_s02_2.c:509-521 — the else of the inner flag-469
 * if nested under the outer D_800D3C8C > Q12(8.0f) guard: the row is
 * the flags-FALSE branch, stepSet(0, 11) at :516-519) and GARAGE1 case
 * 6 (map5_s03_2.c:372-381 — `if (steps != 6 && !Savegame_EventFlagGet(
 * EventFlag_204))`: the TRUE branch fires exactly when flag 204 is
 * FALSE — the "Skip next step if event flag not set" comment's own law).
 * tools/gen_cutscene_drivers.py's guard_class carries the SAME rule —
 * the two implementations must agree. */

/* True when the condition text carries a NON-negated
 * Savegame_EventFlagGet term (the branch needs that flag TRUE); every
 * negated term (!Savegame_EventFlagGet) needs its flag FALSE — no flag
 * requirement blocks the all-flags-FALSE default. */
static int sem_guard_cond_requires_flag_true(const char *cond) {
    const char *p = cond;
    while ((p = strstr(p, "Savegame_EventFlagGet")) != NULL) {
        const char *q = p - 1;
        while (q >= cond && (*q == ' ' || *q == '\t')) q--;
        if (q < cond || *q != '!') return 1;
        p += 21;               /* strlen("Savegame_EventFlagGet") */
    }
    return 0;
}

/* the condition text of an `if (COND) {` component — its first
 * paren-balanced group (the caller bounds the buffer). */
static void sem_guard_cond_of_if(const char *comp, char *out,
                                 size_t cap) {
    const char *j = strchr(comp, '(');
    size_t n = 0;
    out[0] = 0;
    if (!j) return;
    int depth = 0;
    for (const char *k = j; *k; k++) {
        if (*k == '(') depth++;
        else if (*k == ')') {
            depth--;
            if (depth == 0) {
                n = (size_t)(k - j - 1);
                if (n >= cap) n = cap - 1;
                memcpy(out, j + 1, n);
                out[n] = 0;
                return;
            }
        }
    }
    n = strlen(j + 1);
    if (n >= cap) n = cap - 1;
    memcpy(out, j + 1, n);
    out[n] = 0;
}

/* True when the component's branch is taken under every savegame flag
 * FALSE — see the W155-A law above. comp is one branch component of the
 * guard chain (the caller splits at depth-0 " && "). */
static int sem_guard_comp_fires_in_default(const char *comp) {
    if (!strncmp(comp, "else", 4)) {
        const char *pre = "else (of ";
        const char *j = strstr(comp, pre);
        if (!j) return 0;      /* an opaque else — the honest reject */
        const char *k = j + strlen(pre);
        int depth = 1;
        const char *end = k;
        while (*end) {
            if (*end == '(') depth++;
            else if (*end == ')') {
                depth--;
                if (depth == 0) break;
            }
            end++;
        }
        /* the CHAIN — find its own LAST `if (...)` component: the chain
         * is small (the guard texts top out ~150 chars); walk it with
         * the same depth-0 " && " split, remembering the last `if` */
        char cond[192];
        const char *lastIf = NULL;
        int d = 0;
        const char *cs = k;
        while (cs < end) {
            if (d == 0 && end - cs >= 4 && !strncmp(cs, " && ", 4)) {
                cs += 4;
                continue;
            }
            if (*cs == '(') d++;
            else if (*cs == ')') d--;
            if (d == 0 && end - cs >= 4 && !strncmp(cs, "if (", 4))
                lastIf = cs;
            cs++;
        }
        if (!lastIf) return 0;
        sem_guard_cond_of_if(lastIf, cond, sizeof(cond));
        /* the else of a flag-TRUE if fires when the flag is FALSE */
        return sem_guard_cond_requires_flag_true(cond);
    }
    if (!strncmp(comp, "if", 2)) {
        char cond[192];
        sem_guard_cond_of_if(comp, cond, sizeof(cond));
        return !sem_guard_cond_requires_flag_true(cond);
    }
    return 0;                  /* an opaque component — the honest reject */
}

/* the guard class from the branch law: 0 none; 1 = some component
 * requires a savegame flag TRUE (the loud reject); 2 = every component
 * fires under all-flags-FALSE; 3 = the Sd_AudioStreamingCheck hold; 4 =
 * another guarded form; W156-D: 5/6 = the counter form (a bespoke
 * D_8.. static vs a Q12 threshold — 6 = the savegame flag-TRUE branch,
 * 5 = the else side or no flag clause). Mirrors
 * tools/gen_cutscene_drivers.py's guard_class — the two implementations
 * must agree. */
static int sem_guard_is_counter(const char *g) {
    /* W156-D: the counter form — a bespoke D_8.. static tested against a
     * Q12 threshold (the generator's guardcls regex
     * r"\bD_\w+\s*>\s*Q12\(" — the same corpus: D_800D2734 > Q12(2.0f),
     * D_800D3C8C > Q12(8.0f)). g_Cutscene_Timer comparisons (the W123
     * timer-cond class) never match — the lvalue must be a D_-static. */
    if (!g) return 0;
    for (const char *p = strstr(g, "D_"); p; p = strstr(p + 1, "D_")) {
        if (p != g && (isalnum((unsigned char)p[-1]) || p[-1] == '_'))
            continue;                 /* the \\b: D_ must start its word */
        const char *q = p + 2;
        while (*q && (isalnum((unsigned char)*q) || *q == '_')) q++;
        if (q == p + 2) continue;     /* \\w+ needs at least one char */
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '>') {
            q++;
            while (*q == ' ' || *q == '\t') q++;
            if (!strncmp(q, "Q12(", 4)) return 1;
        }
    }
    return 0;
}

static int sem_guard_class(const char *g) {
    if (!g || !g[0]) return 0;
    if (sem_guard_is_counter(g)) {
        /* W156-D: class 6 = the savegame flag-TRUE branch (the headless
         * flags-FALSE default rejects); class 5 = the else side or no
         * flag clause (fires at the threshold in the walk's counter
         * stage — never in the entry loop). */
        if (strstr(g, "Savegame_EventFlagGet") && !strstr(g, "else (of"))
            return 6;
        return 5;
    }
    if (strstr(g, "Savegame_EventFlagGet")) {
        /* split the chain at depth-0 " && " (round-paren depth only —
         * len(" && ") is 4: space, &, &, space) and evaluate every
         * component in order (bounded copies; the guard texts top out
         * ~150 chars) */
        char comp[256];
        const char *cs = g, *compStart = g;
        int d = 0;
        while (*cs) {
            if (d == 0 && !strncmp(cs, " && ", 4)) {
                size_t n = (size_t)(cs - compStart);
                if (n >= sizeof(comp)) n = sizeof(comp) - 1;
                memcpy(comp, compStart, n);
                comp[n] = 0;
                if (!sem_guard_comp_fires_in_default(comp)) return 1;
                cs += 4;        /* past the separator */
                compStart = cs;
                continue;
            }
            if (*cs == '(') d++;
            else if (*cs == ')') d--;
            cs++;
        }
        {                      /* the LAST component (to the end) */
            size_t n = strlen(compStart);
            if (n >= sizeof(comp)) n = sizeof(comp) - 1;
            memcpy(comp, compStart, n);
            comp[n] = 0;
            if (!sem_guard_comp_fires_in_default(comp)) return 1;
        }
        return 2;
    }
    if (strstr(g, "Sd_AudioStreamingCheck")) return 3;
    return 4;
}

static int sem_guard_hold(const char *g) {
    /* W156-D: the counter threshold as raw Q12 (0 = not a counter row) —
     * the first `> Q12(x)` in the guard text; the generator's
     * counterhold() twin — W217-F4: the plain truncating cast (the W183
     * law, TO_FIXED fixed_point.h:30-31), the old +0.5 shifted
     * fractional guards +1 (dormant: every corpus guard is an integer). */
    if (!g) return 0;
    const char *c = strstr(g, "> Q12(");
    if (!c) return 0;
    return (int)(atof(c + 6) * 4096.0);
}

/* the loader: the room GLB's cutscenes.<NAME>.driver -> the player's GLB
 * schedule. 1 = attached (p->glb* malloc'd); 0 = no driver node / a
 * refused payload (the compiled k_dmsTabFiles fallback stands). */
static int sh1_dms_glb_tab_load(Sh1DmsPlayer *p, const char *glbPath,
                                const char *name) {
    Glb g;
    if (!glb_open(&g, glbPath)) return 0;
    const JValue *scenes = jarr(g.json, "scenes");
    const JValue *scene0 = jat(scenes, 0);
    const JValue *ex = scene0 ? jget(scene0, "extras") : NULL;
    const JValue *sh = ex ? jget(ex, "SH1X") : NULL;
    const JValue *cs = sh ? jget(sh, "cutscenes") : NULL;
    const JValue *node = cs ? jget(cs, name) : NULL;
    const JValue *drv = node ? jget(node, "driver") : NULL;
    int ok = 0;
    if (drv && drv->type == JV_OBJ) {
        const JValue *rowsJ = jarr(drv, "rows");
        const JValue *animJ = jarr(drv, "anims");
        int nRows = jcount(rowsJ), nAnim = jcount(animJ);
        /* the semantics-armed condition (W127/F12): the WALK's own data —
         * msgs/timerSteps/charaStates — arms the semantics walk; rows[]
         * (the OLD timer-row walk's data) is a SEPARATE surface. The
         * not-yet-extracted files (HIDDEN1/KITCHEN1/LAST12) carry rows:[]
         * EMPTY but their semantics PRESENT — the old nRows>=1 refusal
         * discarded the whole driver node, so their msgs never armed
         * (the single-rate fallback, ZERO dialogue). rows[] <= 1024 stays
         * the hostile-chunk bound for the tab side. */
        const JValue *msgsJ0 = jarr(drv, "msgs");
        int semAny = jcount(msgsJ0) > 0 ||
                     jcount(jarr(drv, "timerSteps")) > 0 ||
                     jcount(jarr(drv, "charaStates")) > 0;
        if ((nRows >= 1 || semAny) && nRows <= 1024 && nAnim <= 1024) {
            Sh1DmsTabRow *rows = NULL;
            if (nRows >= 1)
                rows = (Sh1DmsTabRow *)malloc(
                    sizeof(Sh1DmsTabRow) * (size_t)nRows);
            Sh1DmsTabAnim *anims = NULL;
            if (nAnim > 0)
                anims = (Sh1DmsTabAnim *)malloc(
                    sizeof(Sh1DmsTabAnim) * (size_t)nAnim);
            if ((!nRows || rows) && (!nAnim || anims)) {
                for (int i = 0; i < nRows; i++) {
                    const JValue *r = jat(rowsJ, i);
                    rows[i].fromQ12 = jint(r, "fromQ12", 0);
                    rows[i].rateQ12 = jint(r, "rateQ12", 0);
                    rows[i].capQ12 = jint(r, "capQ12", -1);
                }
                for (int i = 0; i < nAnim; i++) {
                    const JValue *a = jat(animJ, i);
                    anims[i].atQ12 = jint(a, "atQ12", 0);
                    anims[i].status = jint(a, "status", -1);
                }
                const JValue *ma = jget(drv, "mapAnm");
                const char *mn = (ma && ma->type == JV_OBJ)
                                 ? jstr(ma, "name", NULL) : NULL;
                int32_t base = (ma && ma->type == JV_OBJ)
                               ? (int32_t)jint(ma, "baseKf", 676) : 676;
                sh1_dms_glb_tab_free(p);
                p->glbRows = rows;
                p->glbRowCount = nRows;
                p->glbAnims = anims;
                p->glbAnimCount = nAnim;
                if (mn && mn[0]) {
                    snprintf(p->glbMapAnmName, sizeof(p->glbMapAnmName),
                             "%s", mn);
                    p->glbMapAnmBaseKf = base;
                }
                p->glbRow = 0;
                ok = 1;
                /* W224 (the W203-B law, extended to the GLB-first arm): the
                 * ACTIVE-DMS name arms at EVERY load — the standalone LAST4
                 * walk loads from the ROOM GLB embed (W114-R2: the compiled
                 * table is only the fallback), so load_compiled's W203-B set
                 * never ran and the per-driver hooks (the W134/W224 ln rows)
                 * gated on an EMPTY semSegDms — measured: the LAST4 rows
                 * matched fn AND step but the strcmp refused 100% of the
                 * entries. The embed arm sets the same name law. */
                snprintf(p->semSegDms, sizeof(p->semSegDms), "%s", name);
                LOG_INFO("[cutscene] driver table from the ROOM GLB embed "
                       "(%s: %d row(s), %d anim row(s)%s%s) — the GLB-first "
                       "law (W114-R2; the compiled table is the fallback)\n",
                       name, nRows, nAnim,
                       p->glbMapAnmName[0] ? ", mapAnm" : "",
                       nRows == 0 ? "; W127/F12: rows[] EMPTY — the "
                       "SEMANTICS walk arms on its own data" : "");
                /* W122-A4: the DRIVER-SEMANTICS fields (the walk data):
                 * msgs/charaStates/spawns/waits/sfxCalls/timerSteps/
                 * stepInc/fades/crossfades/stepReset + the message page
                 * lists. Deduped by full-row content (the dual-overlay
                 * files — e.g. NURSE1@MAP7_S01/S02 — carry identical
                 * rows; a content-equal duplicate is dropped, a distinct
                 * row at the same step is kept). Bounded copies, refusal
                 * = the old timer-row walk stands (the no-semantics
                 * fallback) — a hostile chunk cannot overflow.
                 * W127/F3: EVERY row carries its fnGroup (the
                 * sequential sub-drivers' own graphs); F2: audioCmds up
                 * to 96 (the corpus max AQSH1 84 — was [24], dropping
                 * lines); F9: the adjacent read-past tail; F4: the
                 * malloc'd page run (was 8); F5/F8/F11: the new row
                 * kinds. */
                for (int e = 0; e < p->semMsgsN; e++)
                    free(p->semMsgs[e].pages);   /* the prior arm's runs */
                p->semMsgsN = p->semStatesN = p->semSpawnsN = 0;
                p->semWaitsN = p->semSfxN = p->semTimersN = 0;
                p->semTimerMaxesN = 0;   /* W217-F2 */
                p->semAnimTimersN = 0;
                p->semFadesN = p->semStepIncN = p->semStepResetN = 0;
                p->semCrossN = 0;
                p->semSongChangeN = 0;   /* W181: the sticky rows */
                p->semRumbleN = 0;
                p->semVibPlayN = 0;
                p->semJumpsN = 0;
                p->semAGatesN = 0;
                p->semDmsReadsN = p->semClearsN = 0;
                p->semAwaitsN = p->semTimerSetsN = 0;
                p->semLightIntsN = 0;
                p->semEnvPairsN = 0;   /* W172: the env rows re-arm with
                                         * the rest — a re-armed player must
                                         * not carry the prior arm's rows */
                p->semEnvTransitionsN = 0;   /* W219: the eased rows ride
                                              * the same re-arm law */
                p->semEnvTransRatesN = 0;
                p->semFireStartsN = 0;   /* W179: the fire rows re-arm with
                                          * the rest — the prior arm's lit/
                                          * kill rows must not leak */
                p->semFireKillsN = 0;
                p->semUfoSpawnsN = 0;     /* W199: the saucer rows re-arm
                                          * with the rest */
                p->semUfoOverlay = -1;
                p->semUfoStepDataQ12 = 0;
                p->semUfoTailAccQ12 = 0;
                p->semUfoBobDir = 0;
                p->semUfoLastStep = -99;
                p->semHumLoopsN = 0;      /* W201: the hum rows + the
                                          * envelope state re-arm too */
                p->semHumVolQ12 = 0;
                p->semHumTQ12 = 0;
                p->semHumKeyed = 0;
                p->semHumLastStep = -99;
                p->semFalloffLoopsN = 0;  /* W231: the falloff rows
                                          * re-arm with the rest */
                p->semLightSetsN = 0;     /* W206: the lightset rows +
                                          * the orbit state re-arm too */
                p->semLightOrbitParamsN = 0;
                p->semLightOrbitsN = 0;
                p->semLightOrbitAngleQ12 = 0;
                p->semLightOrbitBaseQ12 = 0;
                p->semLightOrbitExtraQ12 = 0;
                p->semBloodSplashN = 0;  /* W181: the blood rows re-arm
                                          * with the rest */
                p->semBloodPoolsN = 0;
                p->semBloodClearsN = 0;
                p->semBloodAccQ12 = 0;
                p->semBloodRng = 1u;
                p->semSfxPosAccQ12 = 0;   /* W208: the DRIVR cooldown
                                           * field re-arms with the fn */
                p->semSfxPosAccArmed = 0;
                p->semSfxPosOffStep = -1; /* W220: the offset latch
                                           * re-arms with the fn too */
                p->semSfxPosOffAccQ12 = 0;
                p->semSfxPosOffFired = 0;
                p->semSmokeStagesN = 0;  /* W197: the smoke rows re-arm
                                          * with the rest */
                p->semWeathersN = 0;     /* W207: the weather rows re-arm
                                          * with the rest */
                /* W148: the timer_C6 ramp state */
                p->semTimerC6N = 0;
                memset(p->semNpcC6, 0, sizeof(p->semNpcC6));
                p->semEpiStep = -1;
                /* W136-T4: the A7 families' walk state — the embed's own
                 * skipGates (previously the W135-A1 compiled-only patch)
                 * + the camera-feed state the new cams/camShifts rows own */
                p->semSkipGatesN = 0;
                free(p->semCams);   free(p->semBoneCams);  free(p->semDmsLoads);
                free(p->semMachines); free(p->semDmsIndex); free(p->semSpawn2s);
                p->semCams = NULL;      p->semCamsN = 0;
                p->semBoneCams = NULL;  p->semBoneCamsN = 0;
                p->semDmsLoads = NULL;  p->semDmsLoadsN = 0;
                p->semMachines = NULL;  p->semMachinesN = 0;
                p->semDmsIndex = NULL;  p->semDmsIndexN = 0;
                p->semSpawn2s = NULL;   p->semSpawn2sN = 0;
                memset(p->semFeedFn, 0, sizeof(p->semFeedFn));
                p->semCamShiftXQ12 = 0;
                p->semHeroRotYQ12 = 0;
                memset(p->semMaxStep, 0, sizeof(p->semMaxStep));
                p->semFnGroups = 0;
                p->semFnIdx = 0;
                memset(p->semFnDisp, 0, sizeof(p->semFnDisp)); /* W195R */
                memset(p->semSlots, 0, sizeof(p->semSlots));
                memset(p->semSlotSeeded, 0, sizeof(p->semSlotSeeded));
                /* W127/F3: the fn groups (the embed's ordered list; the
                 * pre-W127 embeds carry none — fnGroup 0 everywhere).
                 * W195R: the per-group dispatch class rides each
                 * entry's own "dispatch" field ("event" -> 1,
                 * "event-chain" -> 2 — glb_dms_embed.py emits it from
                 * tools/driver_semantics.json's fnGroups; an OLD embed
                 * without the field stays 0 = sequential, the
                 * pre-W195 behavior, documented) */
                {
                    const JValue *fgJ = jarr(drv, "fnGroups");
                    int ng = jcount(fgJ);
                    if (ng > SH1_DMS_SEM_FNS) ng = SH1_DMS_SEM_FNS;
                    p->semFnGroups = ng;
                    for (int i = 0; i < ng; i++) {
                        const JValue *fgv = jat(fgJ, i);
                        const char *ds = (fgv && fgv->type == JV_OBJ)
                                         ? jstr(fgv, "dispatch", NULL)
                                         : NULL;
                        p->semFnDisp[i] =
                            !ds ? 0 :
                            !strcmp(ds, "event") ? 1 :
                            !strcmp(ds, "event-chain") ? 2 : 0;
                    }
                }
                const JValue *msgsJ = msgsJ0;
                int nMsgs = jcount(msgsJ);
                for (int i = 0; i < nMsgs; i++) {
                    const JValue *mv = jat(msgsJ, i);
                    if (!mv || mv->type != JV_OBJ) continue;
                    int step = jint(mv, "step", 0);
                    int fg = jint(mv, "fnGroup", 0);
                    int idx  = jint(mv, "msgIdx", -1);
                    /* the dedupe: an equal (fnGroup, step, msgIdx) with
                     * equal cmds — the twin overlays' identical rows */
                    int dup = 0;
                    for (int e = 0; e < p->semMsgsN && !dup; e++)
                        if (p->semMsgs[e].fnGroup == fg &&
                            p->semMsgs[e].step == step &&
                            p->semMsgs[e].msgIdx == idx &&
                            p->semMsgs[e].nAudio ==
                                jcount(jarr(mv, "audioCmds")))
                            dup = 1;
                    if (dup) continue;
                    if (p->semMsgsN >= SH1_DMS_SEM_MSGS) break;
                    Sh1DmsSemMsg *m = &p->semMsgs[p->semMsgsN++];
                    memset(m, 0, sizeof(*m));
                    m->step = step;
                    m->fnGroup = fg;
                    m->msgIdx = idx;
                    m->plain = jint(mv, "plain", 0) != 0;
                    /* W183-F4: the row's driver fn (the branch-pair law
                     * below — the same case body's if/else sites); the
                     * compiled fallback carries none ("") */
                    snprintf(m->fn, sizeof(m->fn), "%s", jstr(mv, "fn", ""));
                    /* W161-F3: the timer guard (absent = unguarded) */
                    m->hasTimerGe = jint(mv, "timerGe", 0) != 0;
                    m->timerGeQ12 = jint(mv, "timerGuardQ12", 0);
                    /* W127/F2: ALL the BIN array's entries copy (the
                     * engine's audioCmds walk is unbounded, one fire per
                     * page-Finish — events_util.c:577-578; the old 24
                     * cap dropped AQSH1's 84-entry tail) */
                    const JValue *cmds = jarr(mv, "audioCmds");
                    int nc = jcount(cmds);
                    if (nc > SH1_DMS_SEM_CMDS) nc = SH1_DMS_SEM_CMDS;
                    for (int c = 0; c < nc; c++) {
                        const JValue *e = jat(cmds, c);
                        /* W189-F: the JV_NUM gate alone left the C11
                         * 6.3.1.4 cast class open (hostile audioCmds
                         * 1e999 -> strtod inf -> (int)inf UB); jd2i
                         * keeps every in-range command bit-identical
                         * and maps every hostile one to INT_MIN — the
                         * x86-64 cvttsd2si result every validated build
                         * produced. */
                        m->audioCmds[c] = (e && e->type == JV_NUM)
                                          ? jd2i(e->num) : 0;
                    }
                    m->nAudio = nc;
                    /* W127/F9: the READ-PAST TAIL — the u16s past the
                     * array end (the engine's u8 cursor reads into the
                     * adjacent .data; NURSE1's 13th page-finish fires
                     * 4665 = D_800E1500's first entry) */
                    const JValue *adjJ = jarr(mv, "audioAdjacent");
                    int na = jcount(adjJ);
                    if (na > SH1_DMS_SEM_ADJ) na = SH1_DMS_SEM_ADJ;
                    for (int c = 0; c < na; c++) {
                        const JValue *e = jat(adjJ, c);
                        /* W189-F: the audioCmds law (see above) — the
                         * 6.3.1.4 cast class, hostile audioAdjacent
                         * 1e999 -> inf; jd2i == (int) in range,
                         * INT_MIN out. */
                        m->adjacent[c] = (e && e->type == JV_NUM)
                                         ? jd2i(e->num) : 0;
                    }
                    m->nAdj = na;
                    /* W127/F4: the malloc'd page run — the engine's
                     * chain is unbounded (map_msg.c:229-283); 64 is the
                     * extractor's honest bound (was 8, truncating 17
                     * msg rows) */
                    const JValue *pages = jarr(mv, "pages");
                    int np = jcount(pages);
                    if (np > SH1_DMS_SEM_PAGES) np = SH1_DMS_SEM_PAGES;
                    if (np > 0) {
                        m->pages = (char (*)[SH1_DMS_SEM_PAGECH])malloc(
                            sizeof(*m->pages) * (size_t)np);
                        if (!m->pages) np = 0;
                    }
                    for (int g = 0; g < np; g++) {
                        const JValue *pv = jat(pages, g);
                        const char *s = (pv && pv->type == JV_STR)
                                        ? pv->str : NULL;
                        if (!s) s = "";
                        snprintf(m->pages[g], SH1_DMS_SEM_PAGECH, "%s", s);
                    }
                    m->nPages = np;
                }
                const JValue *csJ = jarr(drv, "charaStates");
                for (int i = 0; i < jcount(csJ); i++) {
                    const JValue *cv = jat(csJ, i);
                    if (!cv || cv->type != JV_OBJ) continue;
                    if (p->semStatesN >= SH1_DMS_SEM_STATES) break;
                    int step = jint(cv, "step", 0);
                    int fg = jint(cv, "fnGroup", 0);
                    int dup = 0;
                    for (int e = 0; e < p->semStatesN && !dup; e++)
                        if (p->semStates[e].fnGroup == fg &&
                            p->semStates[e].step == step &&
                            p->semStates[e].state == jint(cv, "state", 0) &&
                            !strcmp(p->semStates[e].target,
                                    jstr(cv, "target", "")))
                            dup = 1;
                    if (dup) continue;
                    Sh1DmsSemState *s = &p->semStates[p->semStatesN++];
                    memset(s, 0, sizeof(*s));
                    s->step = step;
                    s->fnGroup = fg;
                    s->state = jint(cv, "state", 0);
                    /* W175: the optional embed field (the old-vintage
                     * embeds carry 0 — the gate patch below fills it) */
                    s->playbackGate = jint(cv, "playbackGate", 0);
                    const char *t = jstr(cv, "target", "PLAYER");
                    snprintf(s->target, sizeof(s->target), "%s", t);
                }
                const JValue *spJ = jarr(drv, "spawns");
                for (int i = 0; i < jcount(spJ); i++) {
                    const JValue *sv = jat(spJ, i);
                    if (!sv || sv->type != JV_OBJ) continue;
                    if (p->semSpawnsN >= SH1_DMS_SEM_SPAWNS) break;
                    int step = jint(sv, "step", 0);
                    int fg = jint(sv, "fnGroup", 0);
                    const char *ch = jstr(sv, "chara", "");
                    const char *kd = jstr(sv, "kind", "spawn");
                    int kdv = !strcmp(kd, "load") ? 1 :
                             !strcmp(kd, "fsimage") ? 2 : 0;
                    int dup = 0;
                    /* W136-T4a: the dedupe key carries the KIND — the
                     * compiled emitter's own key (gen_cutscene_
                     * drivers.py's _rowkey ["fnGroup","step","chara",
                     * "kind"]). NURSE1's case 24 has BOTH rows (the
                     * Chara_FsImageCalc :373 + Chara_Load :374 — two
                     * distinct engine calls); the kind-less key was
                     * collapsing them and dropping the Load row (the
                     * embed/compiled divergence the W135-A1 gate caught
                     * through the fresh-embed staging). */
                    for (int e = 0; e < p->semSpawnsN && !dup; e++)
                        if (p->semSpawns[e].fnGroup == fg &&
                            p->semSpawns[e].step == step &&
                            p->semSpawns[e].kind == kdv &&
                            !strcmp(p->semSpawns[e].chara, ch))
                            dup = 1;
                    if (dup) continue;
                    Sh1DmsSemSpawn *s = &p->semSpawns[p->semSpawnsN++];
                    memset(s, 0, sizeof(*s));
                    s->step = step;
                    s->fnGroup = fg;
                    snprintf(s->chara, sizeof(s->chara), "%s", ch);
                    s->kind = kdv;
                    /* W188: the engine's Chara_Spawn position writes
                     * (spawn.c:111-115) -- the embed row carries the
                     * extractor's x/z/angle fields; the constant form
                     * only (the player-relative expression rows carry
                     * no static position -- the engine evaluates them
                     * at runtime; the port keeps the old no-write). */
                    if (kdv == 0 && jget(sv, "x") != NULL &&
                        jget(sv, "x")->type == JV_NUM) {
                        s->xQ12 = (int32_t)jint(sv, "x", 0);
                        s->zQ12 = (int32_t)jint(sv, "z", 0);
                        s->rotYQ312 = (int32_t)jint(sv, "angle", 0);
                        s->hasPos = 1;
                    }
                    /* W164-A (the #781 union row): the roster-union
                     * rows (rosterSharedFrom) belong to the OTHER
                     * DMS's window — the OWNING walk never reaches
                     * their step. They ride for the slot-SEEDING
                     * consumer only (the driverSpawned check); the
                     * walk's anyRow source and the spawn-firing stage
                     * must skip them (else the walk parks at a step
                     * with no advancing row — the AMUSE2 45-stall the
                     * clock gate's A3 caught). */
                    s->rosterShared =
                        jget(sv, "rosterSharedFrom") != NULL;
                    /* W187: the kind-0 payload — x/z/angle/stateStep/
                     * spawnFlags (spawn.c:79-96). jint/jnum return 0 for
                     * an absent field (load/fsimage rows, pre-payload
                     * embeds); a NON-LITERAL driver argument keeps its
                     * raw text in the JSON, so hasPos gates on BOTH
                     * fields being present-and-numeric. */
                    if (kdv == 0) {
                        s->xQ12 = (int32_t)jnum(sv, "x", 0.0);
                        s->zQ12 = (int32_t)jnum(sv, "z", 0.0);
                        s->rotYQ312 = (int32_t)jnum(sv, "angle", 0.0);
                        s->stateStep = jint(sv, "stateStep", 0);
                        s->spawnFlags = jint(sv, "spawnFlags", 0);
                        const JValue *xj = jget(sv, "x");
                        const JValue *zj = jget(sv, "z");
                        s->hasPos = (xj && zj &&
                                     xj->type == JV_NUM &&
                                     zj->type == JV_NUM) ? 1 : 0;
                    }
                }
                const JValue *waJ = jarr(drv, "waits");
                for (int i = 0; i < jcount(waJ); i++) {
                    const JValue *wv = jat(waJ, i);
                    if (!wv || wv->type != JV_OBJ) continue;
                    if (p->semWaitsN >= SH1_DMS_SEM_WAITS) break;
                    int step = jint(wv, "step", 0);
                    int fg = jint(wv, "fnGroup", 0);
                    double secs = jnum(wv, "secondsF", 0.0);
                    if (secs <= 0.0) {
                        int q = jint(wv, "seconds", 0);
                        secs = (double)q / 4096.0;
                    }
                    int dup = 0;
                    for (int e = 0; e < p->semWaitsN && !dup; e++)
                        if (p->semWaits[e].fnGroup == fg &&
                            p->semWaits[e].step == step &&
                            p->semWaits[e].seconds == secs) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemWait *s = &p->semWaits[p->semWaitsN++];
                    s->step = step;
                    s->fnGroup = fg;
                    s->seconds = secs;
                }
                const JValue *sfJ = jarr(drv, "sfxCalls");
                for (int i = 0; i < jcount(sfJ); i++) {
                    const JValue *fv = jat(sfJ, i);
                    if (!fv || fv->type != JV_OBJ) continue;
                    if (p->semSfxN >= SH1_DMS_SEM_SFX) break;
                    int step = jint(fv, "step", 0);
                    int fg = jint(fv, "fnGroup", 0);
                    int id = jint(fv, "sfxId", 0);
                    /* W157: the row form (absent = the SD_Call form) */
                    const char *formS = jstr(fv, "form", "");
                    int form = !strcmp(formS, "stop") ? 1
                               : !strcmp(formS, "withFlagsMonoNoDist") ? 2 : 0;
                    /* W159-F2: the timer guard (absent = unguarded) */
                    int tgQ12 = jint(fv, "timerGuardQ12", 0);
                    int tgOp  = jint(fv, "timerGuardOp", 0);
                    int dup = 0;
                    for (int e = 0; e < p->semSfxN && !dup; e++)
                        if (p->semSfx[e].fnGroup == fg &&
                            p->semSfx[e].step == step &&
                            p->semSfx[e].sfxId == id &&
                            p->semSfx[e].form == form &&
                            p->semSfx[e].tgOp == tgOp &&
                            p->semSfx[e].tgQ12 == tgQ12) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemSfx *s = &p->semSfx[p->semSfxN++];
                    s->step = step;
                    s->fnGroup = fg;
                    s->sfxId = id;
                    s->form = form;
                    s->tgQ12 = tgQ12;
                    s->tgOp = tgOp;
                    s->pend = 0;
                }
                const JValue *tmJ = jarr(drv, "timerSteps");
                for (int i = 0; i < jcount(tmJ); i++) {
                    const JValue *tv = jat(tmJ, i);
                    if (!tv || tv->type != JV_OBJ) continue;
                    if (p->semTimersN >= SH1_DMS_SEM_TIMERS) break;
                    int step = jint(tv, "step", 0);
                    int fg = jint(tv, "fnGroup", 0);
                    int32_t from = (int32_t)jint(tv, "fromQ12", 0);
                    int32_t rate = (int32_t)jint(tv, "rateQ12", 0);
                    int32_t cap  = (int32_t)jint(tv, "capQ12", -1);
                    int clamp = jintb(tv, "clampToEnd", 0);
                    int autoA = jintb(tv, "autoAdvance", 0);
                    int handM = jintb(tv, "handMin", 0);
                    int32_t floorQ = (int32_t)jint(tv, "floorQ12", -1);
                    int dup = 0;
                    for (int e = 0; e < p->semTimersN && !dup; e++) {
                        const Sh1DmsSemTimer *t = &p->semTimers[e];
                        if (t->fnGroup == fg && t->step == step &&
                            t->fromQ12 == from &&
                            t->rateQ12 == rate && t->capQ12 == cap &&
                            t->clamp == clamp && t->autoAdv == autoA &&
                            t->handMin == handM &&
                            t->floorQ12 == floorQ) dup = 1;
                    }
                    if (dup) continue;
                    Sh1DmsSemTimer *t = &p->semTimers[p->semTimersN++];
                    t->step = step;
                    t->fnGroup = fg;
                    t->fromQ12 = from; t->rateQ12 = rate; t->capQ12 = cap;
                    t->clamp = clamp;  t->autoAdv = autoA;  t->handMin = handM;
                    t->floorQ12 = floorQ;
                }
                /* W217-F2: the standalone MAX lifts (CAFE2 case 10) */
                const JValue *tmxJ = jarr(drv, "timerMaxes");
                for (int i = 0; i < jcount(tmxJ); i++) {
                    const JValue *tv = jat(tmxJ, i);
                    if (!tv || tv->type != JV_OBJ) continue;
                    if (p->semTimerMaxesN >= SH1_DMS_SEM_TIMER_MAXES) break;
                    int dup = 0;
                    int step = jint(tv, "step", 0);
                    int fg = jint(tv, "fnGroup", 0);
                    int32_t floorQ = (int32_t)jint(tv, "floorQ12", -1);
                    for (int e = 0; e < p->semTimerMaxesN && !dup; e++)
                        if (p->semTimerMaxes[e].fnGroup == fg &&
                            p->semTimerMaxes[e].step == step &&
                            p->semTimerMaxes[e].floorQ12 == floorQ) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemTimerMax *tm = &p->semTimerMaxes[p->semTimerMaxesN++];
                    tm->step = step; tm->fnGroup = fg; tm->floorQ12 = floorQ;
                }
                const JValue *fdJ = jarr(drv, "fades");
                for (int i = 0; i < jcount(fdJ); i++) {
                    const JValue *fv = jat(fdJ, i);
                    if (!fv || fv->type != JV_OBJ) continue;
                    if (p->semFadesN >= SH1_DMS_SEM_FADES) break;
                    int step = jint(fv, "step", 0);
                    int fg = jint(fv, "fnGroup", 0);
                    int out = jintb(fv, "fadeOut", 0);
                    double ts = jnum(fv, "fadeTimestepF", 1.0);
                    /* W148: the cmd/fadeType/timestepQ12 the Start dispatch
                     * and the live-state poll need — the embed rows carry
                     * them (glb_dms_embed.py's fade rows); a legacy
                     * absent/null cmd rides the Start form (the pre-W148
                     * walk treated every row as the plain gate). */
                    const char *cmdS = jstr(fv, "cmd", "");
                    int cmd = 0;
                    if (!strcmp(cmdS, "ScreenFadeCmd_Wait")) cmd = 1;
                    else if (!strcmp(cmdS, "ScreenFadeCmd_Auto")) cmd = 2;
                    int ftype = jint(fv, "fadeType", 0);
                    int32_t tsQ = (int32_t)jint(fv, "fadeTimestepQ12",
                                                (int)(ts * 4096.0));
                    /* W128-C: the TIMER-GUARDED FADE (see the struct's
                     * note) */
                    int32_t tg = (int32_t)jint(fv, "timerGuardQ12", -1);
                    int dup = 0;
                    for (int e = 0; e < p->semFadesN && !dup; e++)
                        if (p->semFades[e].fnGroup == fg &&
                            p->semFades[e].step == step &&
                            p->semFades[e].fadeOut == out &&
                            p->semFades[e].cmd == cmd &&
                            p->semFades[e].fadeType == ftype &&
                            p->semFades[e].timestepF == ts) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemFade *f = &p->semFades[p->semFadesN++];
                    f->step = step; f->fnGroup = fg;
                    f->fadeOut = out; f->timestepF = ts;
                    f->cmd = cmd; f->fadeType = ftype;
                    f->timestepQ12 = tsQ;
                    f->timerGuardQ12 = tg;
                }
                /* W127/F3: the flat step lists — the per-row {step,
                 * fnGroup, gated} form (the new embeds); the legacy INT
                 * form (the pre-W127 embeds) rides as fnGroup 0 */
                const JValue *incJ = jarr(drv, "stepInc");
                for (int i = 0; i < jcount(incJ); i++) {
                    const JValue *ev = jat(incJ, i);
                    int v, fg, gd;
                    if (ev && ev->type == JV_NUM) {
                        /* W189-F: the 6.3.1.4 cast class (hostile
                         * stepInc 1e999 -> inf); jd2i == (int) in
                         * range, INT_MIN — the x86-64 result — out. */
                        v = jd2i(ev->num); fg = 0; gd = 0;
                    } else {
                        v = jint(ev, "step", 0);
                        fg = jint(ev, "fnGroup", 0);
                        gd = jintb(ev, "gated", 0);
                    }
                    int dup = 0;
                    for (int e = 0; e < p->semStepIncN && !dup; e++)
                        if (p->semStepInc[e].fnGroup == fg &&
                            p->semStepInc[e].step == v) dup = 1;
                    if (!dup && p->semStepIncN < SH1_DMS_SEM_STEPS) {
                        p->semStepInc[p->semStepIncN].step = v;
                        p->semStepInc[p->semStepIncN].fnGroup = fg;
                        p->semStepInc[p->semStepIncN].gated = gd;
                        p->semStepIncN++;
                    }
                }
                const JValue *rstJ = jarr(drv, "stepReset");
                for (int i = 0; i < jcount(rstJ); i++) {
                    const JValue *ev = jat(rstJ, i);
                    int v, fg;
                    int gd = 0;
                    if (ev && ev->type == JV_NUM) {
                        /* W189-F: the stepInc law (see above) — the
                         * 6.3.1.4 cast class, hostile stepReset 1e999 */
                        v = jd2i(ev->num); fg = 0;
                    } else { v = jint(ev, "step", 0);
                           fg = jint(ev, "fnGroup", 0);
                           /* W189: the cap-gated reset (HALLWAY case 10 —
                            * the SysWork_StateStepReset INSIDE the
                            * timer_C6 cap test, map7_s02_2.c:2197-2203):
                            * the walk HOLDS the step and the W169
                            * cap-crossing path fires the END, instead of
                            * the terminal check ending the cutscene at
                            * step 10's FIRST tick */
                           const char *gt = jstr(ev, "gate", NULL);
                           gd = (gt && !strcmp(gt, "timerC6")); }
                    int dup = 0;
                    for (int e = 0; e < p->semStepResetN && !dup; e++)
                        if (p->semStepReset[e].fnGroup == fg &&
                            p->semStepReset[e].step == v) dup = 1;
                    if (!dup && p->semStepResetN < SH1_DMS_SEM_STEPS) {
                        p->semStepReset[p->semStepResetN].step = v;
                        p->semStepReset[p->semStepResetN].fnGroup = fg;
                        p->semStepReset[p->semStepResetN].gated = gd;
                        p->semStepResetN++;
                    }
                }
                /* W152: the per-case control-flow verdict rows */
                const JValue *flJ = jarr(drv, "falls");
                for (int i = 0; i < jcount(flJ); i++) {
                    const JValue *ev = jat(flJ, i);
                    int v, fg, fv;
                    if (ev && ev->type == JV_NUM) {
                        /* W189-F: the stepInc law (see above) — the
                         * 6.3.1.4 cast class, hostile falls 1e999 */
                        v = jd2i(ev->num); fg = 0;
                        fv = 1;
                    } else { v = jint(ev, "step", 0);
                           fg = jint(ev, "fnGroup", 0);
                           fv = jintb(ev, "falls", 0); }
                    int dup = 0;
                    for (int e = 0; e < p->semFallsN && !dup; e++)
                        if (p->semFalls[e].fnGroup == fg &&
                            p->semFalls[e].step == v) dup = 1;
                    if (!dup && p->semFallsN < SH1_DMS_SEM_STEPS) {
                        p->semFalls[p->semFallsN].step = v;
                        p->semFalls[p->semFallsN].fnGroup = fg;
                        p->semFalls[p->semFallsN].falls = fv;
                        p->semFallsN++;
                    }
                }
                const JValue *crJ = jarr(drv, "crossfades");
                for (int i = 0; i < jcount(crJ); i++) {
                    const JValue *ev = jat(crJ, i);
                    int v, fg;
                    if (ev && ev->type == JV_NUM) {
                        /* W189-F: the stepInc law (see above) — the
                         * 6.3.1.4 cast class, hostile crossfades 1e999 */
                        v = jd2i(ev->num); fg = 0;
                    } else { v = jint(ev, "step", 0);
                           fg = jint(ev, "fnGroup", 0); }
                    int dup = 0;
                    for (int e = 0; e < p->semCrossN && !dup; e++)
                        if (p->semCross[e].fnGroup == fg &&
                            p->semCross[e].step == v) dup = 1;
                    if (!dup && p->semCrossN < SH1_DMS_SEM_STEPS) {
                        /* W135-A6: the embed's crossfade rows carry the
                         * target track + the law class (the pre-W135
                         * embeds carry only step/fnGroup — the pacing
                         * gate; the law stays 0/blank = the trace-only
                         * fire, the W134-era form) */
                        Sh1DmsSemCross *r = &p->semCross[p->semCrossN];
                        r->step = v;
                        r->fnGroup = fg;
                        r->law = jint(ev, "law", 0);
                        snprintf(r->track, sizeof(r->track), "%s",
                                 jstr(ev, "track", ""));
                        p->semCrossN++;
                    }
                }
                /* W181 (S3/BGM): the STICKY SONG-CHANGE rows — the embed's
                 * songChanges[] list (the same (fnGroup, step) key the
                 * cross family rides; the twin overlays' content-equal
                 * rows dedupe). A pre-W181 embed carries no key: absent
                 * = no row, and the compiled patch pass below back-fills
                 * from the generated tables (the skipGates precedent). */
                const JValue *scJ = jarr(drv, "songChanges");
                for (int i = 0; i < jcount(scJ); i++) {
                    const JValue *ev = jat(scJ, i);
                    if (!ev || ev->type != JV_OBJ) continue;
                    int v = jint(ev, "step", 0);
                    int fg = jint(ev, "fnGroup", 0);
                    int dup = 0;
                    for (int e = 0; e < p->semSongChangeN && !dup; e++)
                        if (p->semSongChange[e].fnGroup == fg &&
                            p->semSongChange[e].step == v) dup = 1;
                    if (!dup && p->semSongChangeN < SH1_DMS_SEM_STEPS) {
                        Sh1DmsSemSongChange *r =
                            &p->semSongChange[p->semSongChangeN++];
                        r->step = v;
                        r->fnGroup = fg;
                        snprintf(r->track, sizeof(r->track), "%s",
                                 jstr(ev, "track", ""));
                    }
                }
                /* W135-A6: the pad-vibration rows — the pre-switch
                 * Vibration_Rumble() step windows (the embed's rumbles
                 * list; fires once as the traced presentation event) */
                const JValue *rbJ = jarr(drv, "rumbles");
                for (int i = 0; i < jcount(rbJ); i++) {
                    const JValue *ev = jat(rbJ, i);
                    if (!ev || ev->type != JV_OBJ) continue;
                    if (p->semRumbleN < SH1_DMS_SEM_STEPS) {
                        Sh1DmsSemRumble *r = &p->semRumble[p->semRumbleN++];
                        r->fnGroup = jint(ev, "fnGroup", 0);
                        r->lo = jint(ev, "lo", -2);
                        r->hi = jint(ev, "hi", -2);
                        r->fired = 0;
                    }
                }
                /* W171: the direct Vibration_PlayStrength rows — the
                 * case-body one-shots (the embed's vibPlays list) */
                const JValue *vpJ = jarr(drv, "vibPlays");
                for (int i = 0; i < jcount(vpJ); i++) {
                    const JValue *ev = jat(vpJ, i);
                    if (!ev || ev->type != JV_OBJ) continue;
                    if (p->semVibPlayN < SH1_DMS_SEM_STEPS) {
                        Sh1DmsSemVibPlay *v = &p->semVibPlays[p->semVibPlayN++];
                        v->step = jint(ev, "step", 0);
                        v->fnGroup = jint(ev, "fnGroup", 0);
                        v->scriptIdx = jint(ev, "scriptIdx", -1);
                        v->strength = jint(ev, "strength", 0);
                        v->fired = 0;
                    }
                }
                /* W127: THE JUMP LAW rows — ONLY the UNCONDITIONAL in-case
                 * StateStepSet sites load (the walk takes them verbatim,
                 * the engine's own case graphs); the guarded rows stay the
                 * embed's DATA (the pad-skip/savegame/counter conditions
                 * are not headless-replayable — the clock gate re-checks
                 * every row from the decomp). The dedupe: the dual-overlay
                 * twins carry identical rows. */
                const JValue *jsJ = jarr(drv, "stepSet");
                for (int i = 0; i < jcount(jsJ); i++) {
                    const JValue *jv = jat(jsJ, i);
                    if (!jv || jv->type != JV_OBJ) continue;
                    const char *cond = jstr(jv, "cond", "");
                    /* W155: the guarded (savegame) stepSet rows ride too —
                     * the guard class is derived from the verbatim guard
                     * text (the same guardcls law as the compiled rows).
                     * W156-D: the counter rows ride as well — a bespoke
                     * static tested against a Q12 threshold
                     * (`D_800D2734 > Q12(2.0f)`, map3_s06_2.c:226;
                     * `D_800D3C8C > Q12(8.0f)`, map6_s02_2.c:514) — the
                     * class derives from the branch side (the flag-TRUE
                     * branch = 6, the else side or no flag clause = 5)
                     * and the threshold parses out of the same text. */
                    if (!cond || (strcmp(cond, "unconditional") != 0 &&
                                  strcmp(cond, "savegame") != 0 &&
                                  strcmp(cond, "counter") != 0))
                        continue;
                    int step = jint(jv, "step", 0);
                    int target = jint(jv, "target", 0);
                    int fg = jint(jv, "fnGroup", 0);
                    const char *g = jstr(jv, "guard", "");
                    /* W155-A (the T2-A repair): the guard class rides the
                     * BRANCH law (sem_guard_class above) — the same rule
                     * tools/gen_cutscene_drivers.py's guard_class applies
                     * to the compiled rows; the two must agree. W156-D:
                     * the counter threshold rides its own helper
                     * (sem_guard_hold) — class 5/6 rows fire in the
                     * walk's counter stage, not the entry loop. */
                    int gc = sem_guard_class(g);
                    int hold = sem_guard_hold(g);
                    if (step < 0) continue;   /* the pre-switch pad sites */
                    int dup = 0;
                    for (int e = 0; e < p->semJumpsN && !dup; e++)
                        if (p->semJumps[e].fnGroup == fg &&
                            p->semJumps[e].step == step &&
                            p->semJumps[e].target == target) dup = 1;
                    if (!dup && p->semJumpsN < SH1_DMS_SEM_JUMPS) {
                        p->semJumps[p->semJumpsN].step = step;
                        p->semJumps[p->semJumpsN].target = target;
                        p->semJumps[p->semJumpsN].fnGroup = fg;
                        p->semJumps[p->semJumpsN].guard = gc;
                        p->semJumps[p->semJumpsN].holdQ12 = hold;
                        p->semJumpsN++;
                    }
                }
                /* W127: THE AUDIO GATES — the class pairs (none/playing).
                 * Deduped by (fnGroup, step, class): the dual-overlay
                 * twins. */
                const JValue *agJ = jarr(drv, "audioGates");
                for (int i = 0; i < jcount(agJ); i++) {
                    const JValue *av = jat(agJ, i);
                    if (!av || av->type != JV_OBJ) continue;
                    int step = jint(av, "step", 0);
                    int fg = jint(av, "fnGroup", 0);
                    const char *cls = jstr(av, "class", "");
                    int c = cls && !strcmp(cls, "playing") ? 1
                        : cls && !strcmp(cls, "notXaPlaying") ? 2 : 0;
                    int dup = 0;
                    for (int e = 0; e < p->semAGatesN && !dup; e++)
                        if (p->semAGates[e].fnGroup == fg &&
                            p->semAGates[e].step == step &&
                            p->semAGates[e].cls == c) dup = 1;
                    if (!dup && p->semAGatesN < SH1_DMS_SEM_AGATES) {
                        p->semAGates[p->semAGatesN].step = step;
                        p->semAGates[p->semAGatesN].cls = c;
                        p->semAGates[p->semAGatesN].fnGroup = fg;
                        p->semAGatesN++;
                    }
                }
                /* W127/F5: THE DMS-READ ATTRIBUTION + the slot frees */
                const JValue *drJ = jarr(drv, "dmsReads");
                for (int i = 0; i < jcount(drJ); i++) {
                    const JValue *rv = jat(drJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semDmsReadsN >= SH1_DMS_SEM_SLOTS * 4) break;
                    Sh1DmsSemDmsRead *r =
                        &p->semDmsReads[p->semDmsReadsN++];
                    r->step = jint(rv, "step", -2);
                    r->fnGroup = jint(rv, "fnGroup", 0);
                    r->npc = jint(rv, "npc", 0);
                    snprintf(r->name, sizeof(r->name), "%s",
                             jstr(rv, "name", ""));
                }
                const JValue *clJ = jarr(drv, "charaClears");
                for (int i = 0; i < jcount(clJ); i++) {
                    const JValue *rv = jat(clJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semClearsN >= SH1_DMS_SEM_SLOTS * 4) break;
                    Sh1DmsSemClear *r = &p->semClears[p->semClearsN++];
                    r->step = jint(rv, "step", 0);
                    r->fnGroup = jint(rv, "fnGroup", 0);
                    r->npc = jint(rv, "npc", 0);
                    r->op = !strcmp(jstr(rv, "op", ""), "statusInc") ? 1
                            : !strcmp(jstr(rv, "op", ""), "statusDec") ? 2 : 0;
                }
                /* W127/F8: THE AWAIT-ANIM GATES */
                const JValue *awJ = jarr(drv, "awaitAnims");
                for (int i = 0; i < jcount(awJ); i++) {
                    const JValue *rv = jat(awJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semAwaitsN >= SH1_DMS_SEM_WAITS) break;
                    Sh1DmsSemAwait *r = &p->semAwaits[p->semAwaitsN++];
                    r->step = jint(rv, "step", 0);
                    r->fnGroup = jint(rv, "fnGroup", 0);
                    r->state = jint(rv, "state", 0);
                    r->form = !strcmp(jstr(rv, "form", "await"),
                                      "playtoend") ? 1 : 0;
                    snprintf(r->target, sizeof(r->target), "%s",
                            jstr(rv, "target", "PLAYER"));
                }
                /* W148: THE timer_C6 RAMP ROWS (the SubCharacter fade
                 * factor — WorldGfx_CharaDraw's `timer` arg, draw.c:
                 * 1250-1292; the embed path's twin of the compiled
                 * k_semCTimerC6s rows) */
                const JValue *c6J = jarr(drv, "timerC6s");
                for (int i = 0; i < jcount(c6J); i++) {
                    const JValue *rv = jat(c6J, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semTimerC6N >= SH1_DMS_SEM_TIMERS) break;
                    Sh1DmsSemTimerC6 *r =
                        &p->semTimerC6[p->semTimerC6N++];
                    r->step = jint(rv, "step", 0);
                    r->fnGroup = jint(rv, "fnGroup", 0);
                    r->npc = jint(rv, "npc", 0);
                    r->op = !strcmp(jstr(rv, "op", "grow"), "decay") ? 1
                          : (!strcmp(jstr(rv, "op", "grow"), "set") ? 2 : 0);
                    r->rateQ12 = (int32_t)jint(rv, "rateQ12", 0);
                    r->valueQ12 = (int32_t)jint(rv, "valueQ12", 0);
                    r->capQ12 = (int32_t)jint(rv, "capQ12", -1);
                    r->floorQ12 = (int32_t)jint(rv, "floorQ12", -1);
                    r->firesStepReset = jintb(rv, "firesStepReset", 0);
                }
                /* W127/F11: THE DIRECT TIMER WRITES */
                const JValue *tsJ = jarr(drv, "timerSets");
                for (int i = 0; i < jcount(tsJ); i++) {
                    const JValue *rv = jat(tsJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semTimerSetsN >= SH1_DMS_SEM_TIMERS) break;
                    int step = jint(rv, "step", 0);
                    int fg = jint(rv, "fnGroup", 0);
                    int32_t v = (int32_t)jint(rv, "valueQ12", 0);
                    int dup = 0;
                    for (int e = 0; e < p->semTimerSetsN && !dup; e++)
                        if (p->semTimerSets[e].fnGroup == fg &&
                            p->semTimerSets[e].step == step &&
                            p->semTimerSets[e].valueQ12 == v) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemTimerSet *r =
                        &p->semTimerSets[p->semTimerSetsN++];
                    r->step = step;
                    r->fnGroup = fg;
                    r->valueQ12 = v;
                    r->guard = (int)jint(rv, "guard", 0);
                }
                /* W187: KITCHEN1's OWN anim-driven clock rows (the
                 * embed's own rows first — the compiled twin is the
                 * no-embed fallback, sh1_dms_sem_load_animtimers) */
                const JValue *atJ = jarr(drv, "animTimers");
                for (int i = 0; i < jcount(atJ); i++) {
                    const JValue *rv = jat(atJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semAnimTimersN >= SH1_DMS_SEM_STEPS) break;
                    int step = jint(rv, "step", 0);
                    int fg = jint(rv, "fnGroup", 0);
                    int dup = 0;
                    for (int e = 0; e < p->semAnimTimersN && !dup; e++)
                        if (p->semAnimTimers[e].fnGroup == fg &&
                            p->semAnimTimers[e].step == step) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemAnimTimer *r =
                        &p->semAnimTimers[p->semAnimTimersN++];
                    r->step = step;
                    r->fnGroup = fg;
                    r->activeGate = jintb(rv, "activeGate", 0);
                    r->capQ12 = (int32_t)jint(rv, "capQ12", -1);
                    r->clampToEnd = jintb(rv, "clampToEnd", 0);
                    r->sfxId = (int32_t)jint(rv, "sfxId", -1);
                }
                /* W171: THE LENS-FLARE INHIBIT ROWS — the case
                 * bodies' LensFlare_LensFlareDisable()/Enable()
                 * (lens_flare.c:36-44). Same embed-first law as every
                 * other family: the GLB's own rows serve, the compiled
                 * k_semCLensFlares twin is the no-embed fallback. */
                const JValue *lfJ = jarr(drv, "lensFlares");
                for (int i = 0; i < jcount(lfJ); i++) {
                    const JValue *rv = jat(lfJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semLensFlaresN >= SH1_DMS_SEM_LENSFLARES) break;
                    int step = jint(rv, "step", 0);
                    int fg = jint(rv, "fnGroup", 0);
                    int set = jint(rv, "set", 0) ? 1 : 0;
                    int dup = 0;
                    for (int e = 0; e < p->semLensFlaresN && !dup; e++)
                        if (p->semLensFlares[e].fnGroup == fg &&
                            p->semLensFlares[e].step == step &&
                            p->semLensFlares[e].set == set) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemLensFlare *r =
                        &p->semLensFlares[p->semLensFlaresN++];
                    r->step = step;
                    r->fnGroup = fg;
                    r->set = set;
                }
                /* W170: THE WORLD-LIGHT MULTIPLIER ROWS — the case
                 * bodies' g_SysWork.lightIntensity = Q12(x) writes
                 * (effects.c:476-478). Same embed-first law as every
                 * other family: the GLB's own rows serve, the compiled
                 * k_semCLightInts twin is the no-embed fallback. */
                const JValue *liJ = jarr(drv, "lightIntensities");
                for (int i = 0; i < jcount(liJ); i++) {
                    const JValue *rv = jat(liJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semLightIntsN >= SH1_DMS_SEM_LIGHTINTS) break;
                    int step = jint(rv, "step", 0);
                    int fg = jint(rv, "fnGroup", 0);
                    int32_t v = (int32_t)jint(rv, "valueQ12", 0);
                    int dup = 0;
                    for (int e = 0; e < p->semLightIntsN && !dup; e++)
                        if (p->semLightInts[e].fnGroup == fg &&
                            p->semLightInts[e].step == step &&
                            p->semLightInts[e].valueQ12 == v) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemLightInt *r = &p->semLightInts[p->semLightIntsN++];
                    r->step = step;
                    r->fnGroup = fg;
                    r->valueQ12 = v;
                }
                /* W206 (lightcon): THE LIGHTSETS POSE ROWS — the case
                 * bodies' fixed lightPosition/lightRotation writes +
                 * the AMUSE1 orbit family. Same embed-first law as
                 * every other family: the GLB's own rows serve, the
                 * compiled k_semCLightSets/k_semCLightOrbitParams/
                 * k_semCLightOrbits twins are the no-embed fallback. */
                {
                    const JValue *lsJ = jarr(drv, "lightSets");
                    for (int i = 0; i < jcount(lsJ); i++) {
                        const JValue *rv = jat(lsJ, i);
                        if (!rv || rv->type != JV_OBJ) continue;
                        if (p->semLightSetsN >=
                            SH1_DMS_SEM_LIGHTSETS) break;
                        int step = jint(rv, "step", 0);
                        int fg = jint(rv, "fnGroup", 0);
                        int dup = 0;
                        for (int e = 0; e < p->semLightSetsN; e++)
                            if (p->semLightSets[e].fnGroup == fg &&
                                p->semLightSets[e].step == step) dup = 1;
                        if (dup) continue;
                        Sh1DmsSemLightSet *r =
                            &p->semLightSets[p->semLightSetsN++];
                        memset(r, 0, sizeof(*r));
                        r->step = step;
                        r->fnGroup = fg;
                        r->hasRot = jint(rv, "hasRot", 0);
                        const JValue *pj = jarr(rv, "posQ12");
                        const JValue *rj = jarr(rv, "rotQ12");
                        for (int e = 0; e < 3 && e < jcount(pj); e++) {
                            const JValue *ev = jat(pj, e);
                            r->posQ12[e] = (ev && ev->type == JV_NUM)
                                          ? jd2i(ev->num) : 0;
                        }
                        for (int e = 0; e < 3 && e < jcount(rj); e++) {
                            const JValue *ev = jat(rj, e);
                            r->rotQ12[e] = (ev && ev->type == JV_NUM)
                                          ? jd2i(ev->num) : 0;
                        }
                    }
                    const JValue *lpJ = jarr(drv, "lightOrbitParams");
                    for (int i = 0; i < jcount(lpJ); i++) {
                        const JValue *rv = jat(lpJ, i);
                        if (!rv || rv->type != JV_OBJ) continue;
                        if (p->semLightOrbitParamsN >=
                            SH1_DMS_SEM_LIGHTORBITPARAMS) break;
                        int step = jint(rv, "step", 0);
                        int fg = jint(rv, "fnGroup", 0);
                        int var = jint(rv, "var", 0);
                        int dup = 0;
                        for (int e = 0; e < p->semLightOrbitParamsN; e++)
                            if (p->semLightOrbitParams[e].fnGroup == fg &&
                                p->semLightOrbitParams[e].step == step &&
                                p->semLightOrbitParams[e].var == var)
                                dup = 1;
                        if (dup) continue;
                        Sh1DmsSemLightOrbitParam *r =
                            &p->semLightOrbitParams[
                                      p->semLightOrbitParamsN++];
                        r->step = step;
                        r->fnGroup = fg;
                        r->var = var;
                        r->valueQ12 = (int32_t)jint(rv, "valueQ12", 0);
                    }
                    const JValue *loJ = jarr(drv, "lightOrbits");
                    for (int i = 0; i < jcount(loJ); i++) {
                        const JValue *rv = jat(loJ, i);
                        if (!rv || rv->type != JV_OBJ) continue;
                        if (p->semLightOrbitsN >=
                            SH1_DMS_SEM_LIGHTORBITS) break;
                        Sh1DmsSemLightOrbit *r =
                            &p->semLightOrbits[p->semLightOrbitsN++];
                        memset(r, 0, sizeof(*r));
                        r->fnGroup = jint(rv, "fnGroup", 0);
                        r->stepLo = jint(rv, "stepLo", 0);
                        r->stepHi = jint(rv, "stepHi", 0);
                        r->phaseQ12 = (int32_t)jint(rv, "phaseQ12", 0);
                        r->radiusQ12 = (int32_t)jint(rv, "radiusQ12", 0);
                        r->cxQ12 = (int32_t)jint(rv, "cxQ12", 0);
                        r->cyQ12 = (int32_t)jint(rv, "cyQ12", 0);
                        r->czQ12 = (int32_t)jint(rv, "czQ12", 0);
                        r->rotXQ12 = (int32_t)jint(rv, "rotXQ12", 0);
                        r->rotYOffQ12 = (int32_t)jint(rv, "rotYOffQ12", 0);
                        r->rotZQ12 = (int32_t)jint(rv, "rotZQ12", 0);
                    }
                }
                /* W172: THE INSTANT ENV-PRESET ROWS — the case bodies'
                 * WorldEnv_PresetsSet(idx0, idx1) (world/effects.c:301).
                 * Same embed-first law as every other family: the GLB's
                 * own rows serve, the compiled k_semCEnvPairs twin is the
                 * no-embed fallback. */
                const JValue *weJ = jarr(drv, "worldEnvPairs");
                for (int i = 0; i < jcount(weJ); i++) {
                    const JValue *rv = jat(weJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semEnvPairsN >= SH1_DMS_SEM_ENVPAIRS) break;
                    int step = jint(rv, "step", 0);
                    int fg = jint(rv, "fnGroup", 0);
                    int i0 = jint(rv, "idx0", 0);
                    int i1 = jint(rv, "idx1", 0);
                    int dup = 0;
                    for (int e = 0; e < p->semEnvPairsN && !dup; e++)
                        if (p->semEnvPairs[e].fnGroup == fg &&
                            p->semEnvPairs[e].step == step &&
                            p->semEnvPairs[e].idx0 == i0 &&
                            p->semEnvPairs[e].idx1 == i1) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemEnvPair *r = &p->semEnvPairs[p->semEnvPairsN++];
                    r->step = step;
                    r->fnGroup = fg;
                    r->idx0 = i0;
                    r->idx1 = i1;
                }
                /* W219: THE EASED ENV-TRANSITION ROWS — the case bodies'
                 * WorldEnv_TransitionStart(idx0, idx1, PrimitiveType_S32,
                 * &var, start, end) (world/effects.c:335) + the carrier's
                 * per-tick advance rows. Same embed-first law as every
                 * family: the GLB's own rows serve, the compiled
                 * k_semCEnvTransitions twin is the no-embed fallback. */
                const JValue *wtJ = jarr(drv, "worldEnvTransitions");
                for (int i = 0; i < jcount(wtJ); i++) {
                    const JValue *rv = jat(wtJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semEnvTransitionsN >= SH1_DMS_SEM_ENVTRANS)
                        break;
                    Sh1DmsSemEnvTransition *r =
                        &p->semEnvTransitions[p->semEnvTransitionsN++];
                    r->step = jint(rv, "step", 0);
                    r->fnGroup = jint(rv, "fnGroup", 0);
                    r->idx0 = jint(rv, "idx0", 0);
                    r->idx1 = jint(rv, "idx1", 0);
                    r->varId = jint(rv, "varId", 0);
                    r->startQ12 = jint(rv, "startQ12", 0);
                    r->endQ12 = jint(rv, "endQ12", 409600);
                    r->seedQ12 = jint(rv, "seedQ12", -1);
                }
                const JValue *wrJ = jarr(drv, "worldEnvTransitionRates");
                for (int i = 0; i < jcount(wrJ); i++) {
                    const JValue *rv = jat(wrJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semEnvTransRatesN >= SH1_DMS_SEM_ENVTRANSRATES)
                        break;
                    Sh1DmsSemEnvTransRate *r =
                        &p->semEnvTransRates[p->semEnvTransRatesN++];
                    r->step = jint(rv, "step", 0);
                    r->fnGroup = jint(rv, "fnGroup", 0);
                    r->varId = jint(rv, "varId", 0);
                    r->rateQ12 = jint(rv, "rateQ12", 0);
                    r->clampMaxQ12 = jint(rv, "clampMaxQ12", -1);
                }
                /* W179 (chara-transparency audit): THE WHOLE-MODEL
                 * SEMI-TRANSPARENCY ROWS — the embed's twin of the
                 * compiled k_semCTransparents/k_semCMaterialSets (the
                 * same rows, one fire body; a pre-W179 embed carries
                 * neither key and the compiled tables keep serving). */
                const JValue *ctJ = jarr(drv, "charaTransparents");
                for (int i = 0; i < jcount(ctJ); i++) {
                    const JValue *rv = jat(ctJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semTranspsN >= SH1_DMS_SEM_TRANSP) break;
                    int step = jint(rv, "step", 0);
                    int fg = jint(rv, "fnGroup", 0);
                    const char *ch = jstr(rv, "chara", "");
                    int set = jint(rv, "set", 0) ? 1 : 0;
                    int dup = 0;
                    for (int e = 0; e < p->semTranspsN && !dup; e++)
                        if (p->semTransps[e].fnGroup == fg &&
                            p->semTransps[e].step == step &&
                            p->semTransps[e].set == set &&
                            !strcmp(p->semTransps[e].chara, ch)) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemTransp *r = &p->semTransps[p->semTranspsN++];
                    r->step = step;
                    r->fnGroup = fg;
                    r->set = set;
                    snprintf(r->chara, sizeof(r->chara), "%s", ch);
                }
                const JValue *msJ = jarr(drv, "charaMaterialSets");
                for (int i = 0; i < jcount(msJ); i++) {
                    const JValue *rv = jat(msJ, i);
                    if (!rv || rv->type != JV_OBJ) continue;
                    if (p->semMatSetsN >= SH1_DMS_SEM_MATSETS) break;
                    int step = jint(rv, "step", 0);
                    int fg = jint(rv, "fnGroup", 0);
                    const char *ch = jstr(rv, "chara", "");
                    int abr = jint(rv, "blendMode", 0);
                    int dup = 0;
                    for (int e = 0; e < p->semMatSetsN && !dup; e++)
                        if (p->semMatSets[e].fnGroup == fg &&
                            p->semMatSets[e].step == step &&
                            p->semMatSets[e].blendMode == abr &&
                            !strcmp(p->semMatSets[e].chara, ch)) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemMatSet *r = &p->semMatSets[p->semMatSetsN++];
                    r->step = step;
                    r->fnGroup = fg;
                    r->blendMode = abr;
                    snprintf(r->chara, sizeof(r->chara), "%s", ch);
                }
                /* W179 (AQRM fire audit): THE CUTSCENE FIRE LIT/KILL ROWS —
                 * the case body's own fire-config write + the emitter
                 * start and the all-slot clear. Same embed-first law as
                 * every other family: the GLB's own rows serve, the
                 * compiled k_semCFireStarts/k_semCFireKills twins are
                 * the no-embed fallback. The embed carries the cfg as
                 * the extractor's table NAME — mapped here to the fire
                 * overlay index the compiled twin carries. */
                {
                    const JValue *fsJ = jarr(drv, "fireStarts");
                    for (int i = 0; i < jcount(fsJ); i++) {
                        const JValue *rv = jat(fsJ, i);
                        if (!rv || rv->type != JV_OBJ) continue;
                        if (p->semFireStartsN >= SH1_DMS_SEM_FIRESTARTS)
                            break;
                        int step = jint(rv, "step", 0);
                        int fg = jint(rv, "fnGroup", 0);
                        int mode = jint(rv, "mode", 0);
                        const char *cfgS = jstr(rv, "cfg", "");
                        int cfg = !strcmp(cfgS, "Map1S05") ? 0 :
                                  !strcmp(cfgS, "Map3S05") ? 1 :
                                  !strcmp(cfgS, "Map4S01") ? 2 : -1;
                        int dup = 0;
                        for (int e = 0; e < p->semFireStartsN && !dup; e++)
                            if (p->semFireStarts[e].fnGroup == fg &&
                                p->semFireStarts[e].step == step &&
                                p->semFireStarts[e].mode == mode &&
                                p->semFireStarts[e].cfg == cfg) dup = 1;
                        if (dup) continue;
                        Sh1DmsSemFireStart *r =
                            &p->semFireStarts[p->semFireStartsN++];
                        r->step = step;
                        r->fnGroup = fg;
                        r->mode = mode;
                        r->cfg = cfg;
                    }
                    const JValue *fkJ = jarr(drv, "fireKills");
                    for (int i = 0; i < jcount(fkJ); i++) {
                        const JValue *rv = jat(fkJ, i);
                        if (!rv || rv->type != JV_OBJ) continue;
                        if (p->semFireKillsN >= SH1_DMS_SEM_FIREKILLS) break;
                        int step = jint(rv, "step", 0);
                        int fg = jint(rv, "fnGroup", 0);
                        int dup = 0;
                        for (int e = 0; e < p->semFireKillsN && !dup; e++)
                            if (p->semFireKills[e].fnGroup == fg &&
                                p->semFireKills[e].step == step) dup = 1;
                        if (dup) continue;
                        Sh1DmsSemFireKill *r =
                            &p->semFireKills[p->semFireKillsN++];
                        r->step = step;
                        r->fnGroup = fg;
                    }
                    /* W215 (glassvis): the cutscene glass break rows —
                     * same embed-first law (the full-row-identity dedupe
                     * mirrors the generator's _rowkey: (fnGroup, step,
                     * overlay, breakIdx)). The overlay string maps to the
                     * module's family index here (the compiled twin's
                     * own coding). */
                    {
                        const JValue *gj = jarr(drv, "glassBreaks");
                        for (int i = 0; i < jcount(gj); i++) {
                            const JValue *rv = jat(gj, i);
                            if (!rv || rv->type != JV_OBJ) continue;
                            if (p->semGlassBreaksN >=
                                SH1_DMS_SEM_GLASSBREAKS) break;
                            int step = jint(rv, "step", 0);
                            int fg = jint(rv, "fnGroup", 0);
                            const char *ovs = jstr(rv, "overlay", "");
                            int ov = !strcmp(ovs, "MAP0_S01") ? 0 :
                                    !strcmp(ovs, "MAP7_S01") ? 1 : -1;
                            int bIdx = jint(rv, "breakIdx", 0);
                            int dup = 0;
                            for (int e = 0; e < p->semGlassBreaksN && !dup;
                                 e++)
                                if (p->semGlassBreaks[e].fnGroup == fg &&
                                    p->semGlassBreaks[e].step == step &&
                                    p->semGlassBreaks[e].overlay == ov &&
                                    p->semGlassBreaks[e].breakIdx == bIdx)
                                    dup = 1;
                            if (dup) continue;
                            Sh1DmsSemGlassBreak *r =
                                &p->semGlassBreaks[p->semGlassBreaksN++];
                            r->step = step;
                            r->fnGroup = fg;
                            r->overlay = ov;
                            r->breakIdx = bIdx;
                            r->slot = jint(rv, "slot", 0);
                            r->oxQ12 = jint(rv, "oxQ12", 0);
                            r->oyQ12 = jint(rv, "oyQ12", 0);
                            r->ozQ12 = jint(rv, "ozQ12", 0);
                            r->nxQ12 = jint(rv, "nxQ12", 0);
                            r->nyQ12 = jint(rv, "nyQ12", 0);
                            r->nzQ12 = jint(rv, "nzQ12", 0);
                            r->forceQ12 = jint(rv, "forceQ12", 0);
                            r->sizeQ12 = jint(rv, "sizeQ12", 0);
                            r->halfWQ12 = jint(rv, "halfWQ12", 0);
                            r->halfHQ12 = jint(rv, "halfHQ12", 0);
                            r->gridQ12 = jint(rv, "gridQ12", 0);
                        }
                    }
                    /* W199 (the UFO spawn audit): the per-frame saucer
                     * rows — same embed-first law (the full-row-identity
                     * dedupe mirrors the generator's _rowkey: the twin
                     * sites at one step differ on the args, (fnGroup,
                     * step) alone is WRONG — the W189 hazard at the
                     * blood loader). */
                    {
                        const JValue *uj = jarr(drv, "ufoSpawns");
                        for (int i = 0; i < jcount(uj); i++) {
                            const JValue *rv = jat(uj, i);
                            if (!rv || rv->type != JV_OBJ) continue;
                            if (p->semUfoSpawnsN >=
                                SH1_DMS_SEM_UFOSPAWNS) break;
                            int step = jint(rv, "step", 0);
                            int fg = jint(rv, "fnGroup", 0);
                            int sizeQ12 = jint(rv, "sizeQ12", 0);
                            int jitterQ12 = jint(rv, "jitterQ12", 0);
                            int flags = jint(rv, "flags", 0);
                            int emitters = jint(rv, "emitters", 1);
                            int tail = jint(rv, "tail", 0);
                            int dup = 0;
                            for (int e = 0; e < p->semUfoSpawnsN && !dup;
                                 e++)
                                if (p->semUfoSpawns[e].fnGroup == fg &&
                                    p->semUfoSpawns[e].step == step &&
                                    p->semUfoSpawns[e].sizeQ12 == sizeQ12 &&
                                    p->semUfoSpawns[e].jitterQ12 ==
                                        jitterQ12 &&
                                    p->semUfoSpawns[e].flags == flags &&
                                    p->semUfoSpawns[e].emitters ==
                                        emitters &&
                                    p->semUfoSpawns[e].tail == tail)
                                    dup = 1;
                            if (dup) continue;
                            Sh1DmsSemUfoSpawn *r =
                                &p->semUfoSpawns[p->semUfoSpawnsN++];
                            r->step = step;
                            r->fnGroup = fg;
                            r->sizeQ12 = sizeQ12;
                            r->jitterQ12 = jitterQ12;
                            r->flags = flags;
                            r->emitters = emitters;
                            r->tail = tail;
                        }
                    }
                    /* W201 (hum): the saucer-hum envelope rows — same
                     * embed-first law (ONE row per driver fn; the
                     * dedupe key mirrors the generator's: (fnGroup,
                     * sfxId)). The fadeForm/wobble strings are the
                     * extractor's own; the Q12 constants ride as ints. */
                    {
                        const JValue *hj = jarr(drv, "humLoops");
                        for (int i = 0; i < jcount(hj); i++) {
                            const JValue *rv = jat(hj, i);
                            if (!rv || rv->type != JV_OBJ) continue;
                            if (p->semHumLoopsN >=
                                SH1_DMS_SEM_HUMLOOPS) break;
                            int step = jint(rv, "step", 0);
                            int fg = jint(rv, "fnGroup", 0);
                            int sfxId = jint(rv, "sfxId", 1467);
                            int dup = 0;
                            for (int e = 0; e < p->semHumLoopsN && !dup; e++)
                                if (p->semHumLoops[e].fnGroup == fg &&
                                    p->semHumLoops[e].sfxId == sfxId)
                                    dup = 1;
                            if (dup) continue;
                            Sh1DmsSemHumLoop *r =
                                &p->semHumLoops[p->semHumLoopsN++];
                            memset(r, 0, sizeof(*r));
                            r->step = step;
                            r->fnGroup = fg;
                            r->sfxId = sfxId;
                            r->initAtt = jint(rv, "initAtt", 255);
                            r->rampUpRateQ12 =
                                jint(rv, "rampUpRateQ12", 1024);
                            r->rampUpCapQ12 =
                                jint(rv, "rampUpCapQ12", 4080);
                            r->rampDownRateQ12 =
                                jint(rv, "rampDownRateQ12", 2048);
                            r->fadeForm = strcmp(jstr(rv, "fadeForm",
                                                      "ge10"),
                                                 "eq11eq13") ? 0 : 1;
                            const char *wb = jstr(rv, "wobble", "ufo1");
                            r->wobble = !strcmp(wb, "ufo2") ? 1 :
                                        !strcmp(wb, "ufo3") ? 2 :
                                        !strcmp(wb, "ufo4") ? 3 :
                                        !strcmp(wb, "ufo5") ? 4 : 0;
                            r->timerPhase = jint(rv, "timerPhase", 0);
                            r->doubleDt = jint(rv, "doubleDt", 0);
                            r->keyOff = jint(rv, "keyOff", 0);
                        }
                    }
                    /* W231 (the sfx falloff-law audit): the per-tick
                     * Sfx_WithFalloffAndPitchPlay rows (sfx.c:250-296 —
                     * the Sd_SfxAttributesUpdate OVERWRITE stream; the
                     * dedupe key mirrors the generator's: the full site
                     * identity). The vol/falloff/pitch are the verbatim
                     * call literals; posSource rides the extractor's
                     * own string; the case-13 window is the Q12/op int
                     * pair. */
                    {
                        const JValue *fj = jarr(drv, "sfxFalloffLoops");
                        for (int i = 0; i < jcount(fj); i++) {
                            const JValue *rv = jat(fj, i);
                            if (!rv || rv->type != JV_OBJ) continue;
                            if (p->semFalloffLoopsN >=
                                SH1_DMS_SEM_FALLOFFS) break;
                            int step = jint(rv, "step", 0);
                            int fg = jint(rv, "fnGroup", 0);
                            int sfxId = jint(rv, "sfxId", 0);
                            int volQ8 = jint(rv, "volQ8", 0);
                            int falloffQ12 = jint(rv, "falloffQ12", 0);
                            int pitch = jint(rv, "pitch", 0);
                            int npcSlot = jint(rv, "npcSlot", 0);
                            int tgQ12 = jint(rv, "timerGuardQ12", 0);
                            int tgOp = jint(rv, "timerGuardOp", 0);
                            int dup = 0;
                            for (int e = 0; e < p->semFalloffLoopsN && !dup;
                                 e++)
                                if (p->semFalloffLoops[e].fnGroup == fg &&
                                    p->semFalloffLoops[e].step == step &&
                                    p->semFalloffLoops[e].sfxId == sfxId &&
                                    p->semFalloffLoops[e].volQ8 == volQ8 &&
                                    p->semFalloffLoops[e].falloffQ12 ==
                                        falloffQ12 &&
                                    p->semFalloffLoops[e].pitch == pitch &&
                                    p->semFalloffLoops[e].npcSlot ==
                                        npcSlot &&
                                    p->semFalloffLoops[e].timerGuardQ12 ==
                                        tgQ12 &&
                                    p->semFalloffLoops[e].timerGuardOp ==
                                        tgOp)
                                    dup = 1;
                            if (dup) continue;
                            Sh1DmsSemSfxFalloff *r =
                                &p->semFalloffLoops[
                                         p->semFalloffLoopsN++];
                            memset(r, 0, sizeof(*r));
                            r->step = step;
                            r->fnGroup = fg;
                            r->sfxId = sfxId;
                            r->volQ8 = volQ8;
                            r->falloffQ12 = falloffQ12;
                            r->pitch = pitch;
                            r->posSource = strcmp(jstr(rv, "posSource", ""),
                                                  "npcSlot") ? 0 : 1;
                            r->npcSlot = npcSlot;
                            r->timerGuardQ12 = tgQ12;
                            r->timerGuardOp = tgOp;
                        }
                    }
                }
                /* W181 (blood audit): THE CUTSCENE BLOOD FAMILY — the
                 * splash/pool/clear rows (func_8005F6B0/func_800625F4/
                 * func_8005E70C). Same embed-first law as every other
                 * family: the GLB's own rows serve, the compiled
                 * k_semCBlood* twins are the no-embed fallback. The
                 * embed's posMode/repeat are the extractor's own
                 * strings; the offsets/windows ride as Q12 ints. */
                {
                    const JValue *bsJ = jarr(drv, "bloodSplashes");
                    for (int i = 0; i < jcount(bsJ); i++) {
                        const JValue *rv = jat(bsJ, i);
                        if (!rv || rv->type != JV_OBJ) continue;
                        if (p->semBloodSplashN >= SH1_DMS_SEM_BLOODSPLASHES)
                            break;
                        int step = jint(rv, "step", 0);
                        int fg = jint(rv, "fnGroup", 0);
                        const char *pm = jstr(rv, "posMode", "npc0Offset");
                        const char *rp = jstr(rv, "repeat", "once");
                        Sh1DmsSemBloodSplash cand;
                        memset(&cand, 0, sizeof(cand));
                        cand.step = step;
                        cand.fnGroup = fg;
                        cand.size = jint(rv, "size", 0);
                        cand.type = jint(rv, "type", 0);
                        cand.posMode = strcmp(pm, "playerBone") ? 0 : 1;
                        cand.repeat = strcmp(rp, "window") ?
                                    (strcmp(rp, "interval") ? 0 : 2) : 1;
                        snprintf(cand.dmsChara, sizeof(cand.dmsChara), "%s",
                                 jstr(rv, "dmsChara", ""));
                        const JValue *of = jarr(rv, "offQ12");
                        /* W189-F: (int32_t)jat(of,k)->num was the JV_NUM-
                         * gated but range-UNguarded C11 6.3.1.4 cast
                         * class (hostile offQ12 1e999 -> inf); jd2i ==
                         * (int) wherever (int) is defined (int32_t is
                         * int on every build host) and maps every
                         * hostile one to INT_MIN — the x86-64
                         * cvttsd2si result. */
                        cand.offXQ12 = (jcount(of) > 0 &&
                                      jat(of, 0) &&
                                      jat(of, 0)->type == JV_NUM) ?
                                     jd2i(jat(of, 0)->num) : 0;
                        cand.offYQ12 = (jcount(of) > 1 &&
                                      jat(of, 1) &&
                                      jat(of, 1)->type == JV_NUM) ?
                                     jd2i(jat(of, 1)->num) : 0;
                        cand.offZQ12 = (jcount(of) > 2 &&
                                      jat(of, 2) &&
                                      jat(of, 2)->type == JV_NUM) ?
                                     jd2i(jat(of, 2)->num) : 0;
                        cand.winLoQ12 = jint(rv, "winLoQ12", 0);
                        cand.winHiQ12 = jint(rv, "winHiQ12", 0);
                        cand.intervalQ12 = jint(rv, "intervalQ12", 0);
                        /* the dup key = the GENERATOR's own row identity
                         * (the same fnGroup/step/size/type/posMode/repeat
                         * key tools/gen_cutscene_drivers.py dedupes on) —
                         * NOT (fnGroup, step) alone: HP1F03's three
                         * pools-class twin sites share step+fnGroup by
                         * design (the case body's three calls in a row,
                         * map3_s00_2.c:163-165), the splash sites differ
                         * in size/type/posMode even at one step */
                        int dup = 0;
                        for (int e = 0; e < p->semBloodSplashN && !dup; e++) {
                            const Sh1DmsSemBloodSplash *q =
                                &p->semBloodSplash[e];
                            if (q->step == cand.step &&
                                q->fnGroup == cand.fnGroup &&
                                q->size == cand.size &&
                                q->type == cand.type &&
                                q->posMode == cand.posMode &&
                                q->repeat == cand.repeat &&
                                !strcmp(q->dmsChara, cand.dmsChara) &&
                                q->offXQ12 == cand.offXQ12 &&
                                q->offYQ12 == cand.offYQ12 &&
                                q->offZQ12 == cand.offZQ12 &&
                                q->winLoQ12 == cand.winLoQ12 &&
                                q->winHiQ12 == cand.winHiQ12 &&
                                q->intervalQ12 == cand.intervalQ12)
                                dup = 1;
                        }
                        if (dup) continue;
                        p->semBloodSplash[p->semBloodSplashN++] = cand;
                    }
                    const JValue *bpJ = jarr(drv, "bloodPools");
                    for (int i = 0; i < jcount(bpJ); i++) {
                        const JValue *rv = jat(bpJ, i);
                        if (!rv || rv->type != JV_OBJ) continue;
                        if (p->semBloodPoolsN >= SH1_DMS_SEM_BLOODPOOLS)
                            break;
                        int step = jint(rv, "step", 0);
                        int fg = jint(rv, "fnGroup", 0);
                        Sh1DmsSemBloodPool cand;
                        memset(&cand, 0, sizeof(cand));
                        cand.step = step;
                        cand.fnGroup = fg;
                        double xd = jnum(rv, "x", 0.0);
                        double yd = jnum(rv, "y", 0.0);
                        double zd = jnum(rv, "z", 0.0);
                        /* W217-F1: the Q12 compile truncates toward zero
                         * (TO_FIXED, fixed_point.h:30-31) — the same law
                         * as the generator's q12(); the old round-half-
                         * away shifted every fractional pool coord +1. */
                        cand.xQ12 = (int32_t)(xd * 4096.0);
                        cand.yQ12 = (int32_t)(yd * 4096.0);
                        cand.zQ12 = (int32_t)(zd * 4096.0);
                        cand.radius = jint(rv, "radius", 0);
                        cand.colorArg = jint(rv, "colorArg", 0);
                        cand.growthArg = jint(rv, "growthArg", 0);
                        /* the dup key = the GENERATOR's own (fnGroup, step,
                         * x, z, radius, colorArg, growthArg) identity —
                         * HP1F03's THREE case-0 pools share step+fnGroup
                         * by design (map3_s00_2.c:163-165), a (step,
                         * fnGroup)-only key would drop two of them */
                        int dup = 0;
                        for (int e = 0; e < p->semBloodPoolsN && !dup; e++) {
                            const Sh1DmsSemBloodPool *q =
                                &p->semBloodPools[e];
                            if (q->step == cand.step &&
                                q->fnGroup == cand.fnGroup &&
                                q->xQ12 == cand.xQ12 &&
                                q->yQ12 == cand.yQ12 &&
                                q->zQ12 == cand.zQ12 &&
                                q->radius == cand.radius &&
                                q->colorArg == cand.colorArg &&
                                q->growthArg == cand.growthArg)
                                dup = 1;
                        }
                        if (dup) continue;
                        p->semBloodPools[p->semBloodPoolsN++] = cand;
                    }
                    const JValue *bcJ = jarr(drv, "bloodClears");
                    for (int i = 0; i < jcount(bcJ); i++) {
                        const JValue *rv = jat(bcJ, i);
                        if (!rv || rv->type != JV_OBJ) continue;
                        if (p->semBloodClearsN >= SH1_DMS_SEM_BLOODCLEARS)
                            break;
                        int step = jint(rv, "step", 0);
                        int fg = jint(rv, "fnGroup", 0);
                        int filt = jint(rv, "filtered", 0);
                        int dup = 0;
                        for (int e = 0; e < p->semBloodClearsN && !dup; e++)
                            if (p->semBloodClears[e].fnGroup == fg &&
                                p->semBloodClears[e].step == step)
                                dup = 1;
                        if (dup) continue;
                        Sh1DmsSemBloodClear *r =
                            &p->semBloodClears[p->semBloodClearsN++];
                        r->step = step;
                        r->fnGroup = fg;
                        r->filtered = filt;
                    }
                    /* W197 (vfxwire): THE CUTSCENE SMOKE STAGE ROWS —
                     * the func_800E7944 family (AMUSE1's parasite
                     * smoke). Same embed-first law as every family: the
                     * GLB's own rows serve, the compiled k_semCSmokeStages
                     * twins are the no-embed fallback. repeat is the
                     * extractor's own string ("entry"/"tick"); the
                     * offsets ride as Q12 ints. */
                    {
                        const JValue *smJ = jarr(drv, "smokeStages");
                        for (int i = 0; i < jcount(smJ); i++) {
                            const JValue *rv = jat(smJ, i);
                            if (!rv || rv->type != JV_OBJ) continue;
                            if (p->semSmokeStagesN >=
                                SH1_DMS_SEM_SMOKESTAGES)
                                break;
                            int step = jint(rv, "step", 0);
                            int fg = jint(rv, "fnGroup", 0);
                            Sh1DmsSemSmokeStage cand;
                            memset(&cand, 0, sizeof(cand));
                            cand.step = step;
                            cand.fnGroup = fg;
                            cand.stage = jint(rv, "stage", 0);
                            cand.repeat = strcmp(jstr(rv, "repeat",
                                                      "entry"),
                                                 "tick") ? 0 : 1;
                            snprintf(cand.dmsChara,
                                     sizeof(cand.dmsChara), "%s",
                                     jstr(rv, "dmsChara", ""));
                            const JValue *of = jarr(rv, "offQ12");
                            cand.offXQ12 = (jcount(of) > 0 &&
                                          jat(of, 0) &&
                                          jat(of, 0)->type == JV_NUM) ?
                                         jd2i(jat(of, 0)->num) : 0;
                            cand.offYQ12 = (jcount(of) > 1 &&
                                          jat(of, 1) &&
                                          jat(of, 1)->type == JV_NUM) ?
                                         jd2i(jat(of, 1)->num) : 0;
                            cand.offZQ12 = (jcount(of) > 2 &&
                                          jat(of, 2) &&
                                          jat(of, 2)->type == JV_NUM) ?
                                         jd2i(jat(of, 2)->num) : 0;
                            /* the dup key = the GENERATOR's own row
                             * identity (fnGroup/step/stage) */
                            int dup = 0;
                            for (int e = 0;
                                 e < p->semSmokeStagesN && !dup; e++) {
                                const Sh1DmsSemSmokeStage *q =
                                    &p->semSmokeStages[e];
                                if (q->step == cand.step &&
                                    q->fnGroup == cand.fnGroup &&
                                    q->stage == cand.stage)
                                    dup = 1;
                            }
                            if (dup) continue;
                            p->semSmokeStages[p->semSmokeStagesN++] =
                                cand;
                        }
                    }
                    /* W207 (ENDSNOW): THE CUTSCENE WEATHER ROWS — the
                     * END family's pre-switch pair + RSU's recipe
                     * switches. Same embed-first law as every family: the
                     * GLB's own rows serve, the compiled k_semCWeathers
                     * twins are the no-embed fallback. form is the
                     * extractor's own string; stepGe -1 = none (the entry
                     * forms); overlay = the family binding. */
                    {
                        const JValue *wJ = jarr(drv, "weathers");
                        for (int i = 0; i < jcount(wJ); i++) {
                            const JValue *rv = jat(wJ, i);
                            if (!rv || rv->type != JV_OBJ) continue;
                            if (p->semWeathersN >= SH1_DMS_SEM_WEATHERS)
                                break;
                            Sh1DmsSemWeather cand;
                            memset(&cand, 0, sizeof(cand));
                            cand.step = jint(rv, "step", 0);
                            cand.fnGroup = jint(rv, "fnGroup", 0);
                            const char *fm = jstr(rv, "form", "envSet");
                            cand.form = !strcmp(fm, "sysUpdate") ? 1 :
                                        (!strcmp(fm, "target") ? 2 : 0);
                            cand.arg0 = jint(rv, "arg0", 0);
                            cand.arg1 = jint(rv, "arg1", 0);
                            cand.stepGe = jint(rv, "stepGe", -1);
                            cand.repeat = strcmp(jstr(rv, "repeat",
                                                      "entry"),
                                                 "tick") ? 0 : 1;
                            snprintf(cand.overlay,
                                     sizeof(cand.overlay), "%s",
                                     jstr(rv, "overlay", ""));
                            /* the dup key = the GENERATOR's own row
                             * identity (fnGroup/step/form/args) */
                            int dup = 0;
                            for (int e = 0;
                                 e < p->semWeathersN && !dup; e++) {
                                const Sh1DmsSemWeather *q =
                                    &p->semWeathers[e];
                                if (q->step == cand.step &&
                                    q->fnGroup == cand.fnGroup &&
                                    q->form == cand.form &&
                                    q->arg0 == cand.arg0 &&
                                    q->arg1 == cand.arg1 &&
                                    q->stepGe == cand.stepGe)
                                    dup = 1;
                            }
                            if (dup) continue;
                            p->semWeathers[p->semWeathersN++] = cand;
                        }
                    }
                }
                /* W136-T4: THE A7 ROW FAMILIES — the ten the W127-era
                 * pinned schema did not carry (the stale-embed root
                 * cause; the emitter's a7_family_rows maps tools/
                 * driver_semantics.json with the gen_cutscene_drivers.py
                 * compilation law VERBATIM — the same rows k_semC*
                 * carry). Every family: count-bounded (the hostile-
                 * chunk discipline), malloc'd/fixed-array, jint reads,
                 * full-row dedupe (the twin overlays). cams kind 2/3 set
                 * semFeedFn[] — THE LOAD-TIME LAW the compiled loader
                 * runs (sh1_dms_sem_load_compiled: the fnGroup's own
                 * post-switch Dms_CameraTargetsGet feed tail, map0_s00_
                 * 2.c:226-233); jumps/agates fill the existing fixed
                 * arrays (the W135-F1 field order {step, target,
                 * fnGroup} for jumps VERBATIM — the compiled
                 * Sh1SemCJump's own order); machines/dmsIndex/dmsLoads
                 * their own arrays; spawns2 its own. A pre-W136 embed
                 * carries none of these keys — the parses no-op and the
                 * compiled tables keep serving (the backward-compat
                 * fallback law). */
                {
                    /* cams — the camSets rows (kind 0/1 = the pos/look
                     * CONSTANTS consumed per-step in sem_enter_step; kind
                     * 2/3 = the DMS-feed markers consumed HERE) */
                    const JValue *cmJ = jarr(drv, "cams");
                    int nCm = jcount(cmJ);
                    if (nCm > SH1_DMS_SEM_A7ROWS) nCm = SH1_DMS_SEM_A7ROWS;
                    Sh1DmsSemCam *cams = NULL;
                    if (nCm > 0)
                        cams = (Sh1DmsSemCam *)malloc(
                            sizeof(Sh1DmsSemCam) * (size_t)nCm);
                    int n = 0;
                    for (int i = 0; cams && i < nCm; i++) {
                        const JValue *cv = jat(cmJ, i);
                        if (!cv || cv->type != JV_OBJ) continue;
                        int step = jint(cv, "step", 0);
                        int fg = jint(cv, "fnGroup", 0);
                        int kind = jint(cv, "kind", 4);
                        int warp = (int)jint(cv, "warp", -1);
                        int32_t vx = (int32_t)jint(cv, "vxQ12", 0);
                        int32_t vy = (int32_t)jint(cv, "vyQ12", 0);
                        int32_t vz = (int32_t)jint(cv, "vzQ12", 0);
                        int dup = 0;
                        for (int e = 0; e < n && !dup; e++)
                            if (cams[e].fnGroup == fg &&
                                cams[e].step == step &&
                                cams[e].kind == kind &&
                                cams[e].warp == warp &&
                                cams[e].vxQ12 == vx &&
                                cams[e].vyQ12 == vy &&
                                cams[e].vzQ12 == vz) dup = 1;
                        if (dup) continue;
                        cams[n].step = step;
                        cams[n].fnGroup = fg;
                        cams[n].kind = kind;
                        cams[n].warp = warp;
                        cams[n].vxQ12 = vx; cams[n].vyQ12 = vy;
                        cams[n].vzQ12 = vz;
                        n++;
                        /* THE FEED LAW (the compiled loader's own,
                         * sh1_dms_sem_load_compiled's cams pass): kind
                         * 2/3 = the fnGroup carries the DMS-feed tail */
                        if ((kind == 2 || kind == 3) && FGOK(fg))
                            p->semFeedFn[fg] = 1;
                    }
                    p->semCams = cams;
                    p->semCamsN = cams ? n : 0;
                }
                {
                    /* boneCams — the Vc_SetLookAtMatFromBoneCoord shots */
                    const JValue *bcJ = jarr(drv, "boneCams");
                    int nBc = jcount(bcJ);
                    if (nBc > SH1_DMS_SEM_A7ROWS) nBc = SH1_DMS_SEM_A7ROWS;
                    Sh1DmsSemBoneCam *bcs = NULL;
                    if (nBc > 0)
                        bcs = (Sh1DmsSemBoneCam *)malloc(
                            sizeof(Sh1DmsSemBoneCam) * (size_t)nBc);
                    int n = 0;
                    for (int i = 0; bcs && i < nBc; i++) {
                        const JValue *bv = jat(bcJ, i);
                        if (!bv || bv->type != JV_OBJ) continue;
                        int step = jint(bv, "step", 0);
                        int fg = jint(bv, "fnGroup", 0);
                        int bone = jint(bv, "bone", 2);
                        int32_t vx = (int32_t)jint(bv, "vxQ12", 0);
                        int32_t vy = (int32_t)jint(bv, "vyQ12", 0);
                        int32_t vz = (int32_t)jint(bv, "vzQ12", 0);
                        int dup = 0;
                        for (int e = 0; e < n && !dup; e++)
                            if (bcs[e].fnGroup == fg &&
                                bcs[e].step == step &&
                                bcs[e].bone == bone &&
                                bcs[e].vxQ12 == vx &&
                                bcs[e].vyQ12 == vy &&
                                bcs[e].vzQ12 == vz) dup = 1;
                        if (dup) continue;
                        bcs[n].step = step; bcs[n].fnGroup = fg;
                        bcs[n].bone = bone;
                        bcs[n].vxQ12 = vx; bcs[n].vyQ12 = vy;
                        bcs[n].vzQ12 = vz;
                        n++;
                    }
                    p->semBoneCams = bcs;
                    p->semBoneCamsN = bcs ? n : 0;
                }
                {
                    /* camShifts — the ONE family row (the UFO3 world
                     * shift): the vx (axis 0) row latches the family
                     * delta — the compiled loader's own law (the axis!=0
                     * rows are the actor/look twins of the same family
                     * delta, never a second value) */
                    const JValue *shJ = jarr(drv, "camShifts");
                    for (int i = 0; i < jcount(shJ); i++) {
                        const JValue *sv = jat(shJ, i);
                        if (!sv || sv->type != JV_OBJ) continue;
                        if ((int)jint(sv, "axis", 0) != 0) continue;
                        p->semCamShiftXQ12 =
                            (int32_t)jint(sv, "deltaQ12", 0);
                    }
                    /* W167 (HALLWAY audit): heroRotYs -- the ONE
                     * pending offset row when present (the compiled
                     * twin latches the same value; the embed wins
                     * when carried, exactly the camShifts law) */
                    const JValue *hrJ = jarr(drv, "heroRotYs");
                    for (int i = 0; i < jcount(hrJ); i++) {
                        const JValue *hv = jat(hrJ, i);
                        if (!hv || hv->type != JV_OBJ) continue;
                        p->semHeroRotYQ12 =
                            (int32_t)jint(hv, "deltaQ12", 0);
                    }
                }
                {
                    /* jumps — the UNCONDITIONAL StateStepSet rows, the
                     * W135-F1 field order {step, target, fnGroup}
                     * VERBATIM; the old stepSet parse above already
                     * filled the same arrays — the (fnGroup, step,
                     * target) dedupe folds the twins */
                    const JValue *jpJ = jarr(drv, "jumps");
                    for (int i = 0; i < jcount(jpJ); i++) {
                        const JValue *jv = jat(jpJ, i);
                        if (!jv || jv->type != JV_OBJ) continue;
                        int step = jint(jv, "step", 0);
                        int target = jint(jv, "target", 0);
                        int fg = jint(jv, "fnGroup", 0);
                        if (step < 0) continue;  /* the pre-switch pads */
                        int dup = 0;
                        for (int e = 0; e < p->semJumpsN && !dup; e++)
                            if (p->semJumps[e].fnGroup == fg &&
                                p->semJumps[e].step == step &&
                                p->semJumps[e].target == target) dup = 1;
                        if (!dup && p->semJumpsN < SH1_DMS_SEM_JUMPS) {
                            p->semJumps[p->semJumpsN].step = step;
                            p->semJumps[p->semJumpsN].target = target;
                            p->semJumps[p->semJumpsN].fnGroup = fg;
                            p->semJumpsN++;
                        }
                    }
                }
                {
                    /* agates — the Sd_AudioStreamingCheck class pairs;
                     * the old audioGates parse above already filled the
                     * same arrays (cls by the class string) */
                    const JValue *agJ2 = jarr(drv, "agates");
                    for (int i = 0; i < jcount(agJ2); i++) {
                        const JValue *av = jat(agJ2, i);
                        if (!av || av->type != JV_OBJ) continue;
                        int step = jint(av, "step", 0);
                        int fg = jint(av, "fnGroup", 0);
                        int c = (int)jint(av, "cls", 0);
                        int dup = 0;
                        for (int e = 0; e < p->semAGatesN && !dup; e++)
                            if (p->semAGates[e].fnGroup == fg &&
                                p->semAGates[e].step == step &&
                                p->semAGates[e].cls == c) dup = 1;
                        if (!dup && p->semAGatesN < SH1_DMS_SEM_AGATES) {
                            p->semAGates[p->semAGatesN].step = step;
                            p->semAGates[p->semAGatesN].cls = c;
                            p->semAGates[p->semAGatesN].fnGroup = fg;
                            p->semAGatesN++;
                        }
                    }
                }
                {
                    /* skipGates — the pre-switch Pad blocks (previously
                     * the W135-A1 compiled-only patch; the embed's own
                     * rows serve FIRST now — the patch's semSkipGatesN
                     * guard stands down) */
                    const JValue *sgJ = jarr(drv, "skipGates");
                    for (int i = 0; i < jcount(sgJ); i++) {
                        const JValue *sv = jat(sgJ, i);
                        if (!sv || sv->type != JV_OBJ) continue;
                        if (p->semSkipGatesN >= SH1_DMS_SEM_SKIPGATES) break;
                        int fg = jint(sv, "fnGroup", 0);
                        int lo = jint(sv, "stepLo", 0);
                        int hi = jint(sv, "stepHi", 0);
                        int tgt = jint(sv, "target", -1);
                        int dup = 0;
                        for (int e = 0; e < p->semSkipGatesN && !dup; e++)
                            if (p->semSkipGates[e].fnGroup == fg &&
                                p->semSkipGates[e].stepLo == lo &&
                                p->semSkipGates[e].stepHi == hi &&
                                p->semSkipGates[e].target == tgt) dup = 1;
                        if (dup) continue;
                        Sh1DmsSemSkipGate *g =
                            &p->semSkipGates[p->semSkipGatesN++];
                        g->fnGroup = fg;
                        g->stepLo = lo;
                        g->stepHi = hi;
                        g->target = tgt;
                        g->loStrict = jint(sv, "loStrict", 0);
                        g->hiStrict = jint(sv, "hiStrict", 0);
                        g->kind = jint(sv, "kind", 0);
                        g->exclA = jint(sv, "exclA", -1);
                        g->exclB = jint(sv, "exclB", -1);
                        g->xaStop = jint(sv, "xaStop", 0);
                    }
                }
                {
                    /* dmsLoads — the mid-walk Fs_QueueStartRead container
                     * re-arms (file = the DMS STEM, the compiled
                     * Sh1SemCDmsLoad's own form) */
                    const JValue *dlJ = jarr(drv, "dmsLoads");
                    int nDl = jcount(dlJ);
                    if (nDl > SH1_DMS_SEM_A7ROWS) nDl = SH1_DMS_SEM_A7ROWS;
                    Sh1DmsSemDmsLoad *dls = NULL;
                    if (nDl > 0)
                        dls = (Sh1DmsSemDmsLoad *)malloc(
                            sizeof(Sh1DmsSemDmsLoad) * (size_t)nDl);
                    int n = 0;
                    for (int i = 0; dls && i < nDl; i++) {
                        const JValue *dv = jat(dlJ, i);
                        if (!dv || dv->type != JV_OBJ) continue;
                        int step = jint(dv, "step", 0);
                        int fg = jint(dv, "fnGroup", 0);
                        int guard = (int)jint(dv, "guard", 0);
                        const char *file = jstr(dv, "file", "");
                        /* W137: no buffer = an embed made before the
                         * column; the compiled rows serve instead */
                        int buf = (int)jint(dv, "buf", 0);
                        int dup = 0;
                        for (int e = 0; e < n && !dup; e++)
                            if (dls[e].fnGroup == fg && dls[e].step == step &&
                                dls[e].guard == guard &&
                                !strcmp(dls[e].file, file)) dup = 1;
                        if (dup || !file[0] || !buf) continue;
                        dls[n].step = step;
                        dls[n].fnGroup = fg;
                        dls[n].guard = guard;
                        dls[n].buf = buf;
                        snprintf(dls[n].file, sizeof(dls[n].file), "%s",
                                 file);
                        n++;
                    }
                    p->semDmsLoads = dls;
                    p->semDmsLoadsN = dls ? n : 0;
                }
                {
                    /* machines — the D_800F4805 writes (write = the
                     * wrval class, value its operand) */
                    const JValue *mcJ = jarr(drv, "machines");
                    int nMc = jcount(mcJ);
                    if (nMc > SH1_DMS_SEM_A7ROWS) nMc = SH1_DMS_SEM_A7ROWS;
                    Sh1DmsSemMachine *mcs = NULL;
                    if (nMc > 0)
                        mcs = (Sh1DmsSemMachine *)malloc(
                            sizeof(Sh1DmsSemMachine) * (size_t)nMc);
                    int n = 0;
                    for (int i = 0; mcs && i < nMc; i++) {
                        const JValue *mv = jat(mcJ, i);
                        if (!mv || mv->type != JV_OBJ) continue;
                        int step = jint(mv, "step", 0);
                        int fg = jint(mv, "fnGroup", 0);
                        int write = jint(mv, "write", 4);
                        int32_t value = (int32_t)jint(mv, "value", 0);
                        int dup = 0;
                        for (int e = 0; e < n && !dup; e++)
                            if (mcs[e].fnGroup == fg && mcs[e].step == step &&
                                mcs[e].write == write &&
                                mcs[e].value == value) dup = 1;
                        if (dup) continue;
                        mcs[n].step = step; mcs[n].fnGroup = fg;
                        mcs[n].write = write; mcs[n].value = value;
                        n++;
                    }
                    p->semMachines = mcs;
                    p->semMachinesN = mcs ? n : 0;
                }
                {
                    /* dmsIndex — the D_800F4806 live-DMS selector writes */
                    const JValue *diJ = jarr(drv, "dmsIndex");
                    int nDi = jcount(diJ);
                    if (nDi > SH1_DMS_SEM_A7ROWS) nDi = SH1_DMS_SEM_A7ROWS;
                    Sh1DmsSemDmsIndex *dis = NULL;
                    if (nDi > 0)
                        dis = (Sh1DmsSemDmsIndex *)malloc(
                            sizeof(Sh1DmsSemDmsIndex) * (size_t)nDi);
                    int n = 0;
                    for (int i = 0; dis && i < nDi; i++) {
                        const JValue *dv = jat(diJ, i);
                        if (!dv || dv->type != JV_OBJ) continue;
                        int step = jint(dv, "step", 0);
                        int fg = jint(dv, "fnGroup", 0);
                        int32_t value = (int32_t)jint(dv, "value", 0);
                        int dup = 0;
                        for (int e = 0; e < n && !dup; e++)
                            if (dis[e].fnGroup == fg && dis[e].step == step &&
                                dis[e].value == value) dup = 1;
                        if (dup) continue;
                        dis[n].step = step; dis[n].fnGroup = fg;
                        dis[n].value = value;
                        n++;
                    }
                    p->semDmsIndex = dis;
                    p->semDmsIndexN = dis ? n : 0;
                }
                {
                    /* spawns2 — the func_800E9260/9444/9490/94C0 family
                     * (kind 0/1/2/3; slot -1 = ALL, -2 = the bad form;
                     * swapStem = the anmSwapDuring LAST stem) */
                    const JValue *s2J = jarr(drv, "spawns2");
                    int nS2 = jcount(s2J);
                    if (nS2 > SH1_DMS_SEM_A7ROWS) nS2 = SH1_DMS_SEM_A7ROWS;
                    Sh1DmsSemSpawn2 *s2s = NULL;
                    if (nS2 > 0)
                        s2s = (Sh1DmsSemSpawn2 *)malloc(
                            sizeof(Sh1DmsSemSpawn2) * (size_t)nS2);
                    int n = 0;
                    for (int i = 0; s2s && i < nS2; i++) {
                        const JValue *sv = jat(s2J, i);
                        if (!sv || sv->type != JV_OBJ) continue;
                        int step = jint(sv, "step", 0);
                        int fg = jint(sv, "fnGroup", 0);
                        int kind = jint(sv, "kind", 4);
                        int slot = jint(sv, "slot", -2);
                        const char *chara = jstr(sv, "chara", "");
                        const char *stem = jstr(sv, "swapStem", NULL);
                        int dup = 0;
                        for (int e = 0; e < n && !dup; e++)
                            if (s2s[e].fnGroup == fg && s2s[e].step == step &&
                                s2s[e].kind == kind && s2s[e].slot == slot &&
                                !strcmp(s2s[e].chara, chara)) dup = 1;
                        if (dup) continue;
                        s2s[n].step = step; s2s[n].fnGroup = fg;
                        s2s[n].kind = kind; s2s[n].slot = slot;
                        /* W189: the branch law — the raw guard class
                         * (guard_class/guardcls in gen_cutscene_drivers;
                         * the embed carries the same 0-6 classes):
                         * LAST4's 449-TRUE rows suppress in the headless
                         * flags-FALSE default (the phantom-Cybil class),
                         * the negated !449 forms fire, 0 fires always */
                        s2s[n].guard = jint(sv, "guard", 0);
                        snprintf(s2s[n].chara, sizeof(s2s[n].chara), "%s",
                                 chara);
                        s2s[n].swapStem[0] = 0;
                        if (stem && stem[0])
                            snprintf(s2s[n].swapStem,
                                     sizeof(s2s[n].swapStem), "%s", stem);
                        n++;
                    }
                    p->semSpawn2s = s2s;
                    p->semSpawn2sN = s2s ? n : 0;
                }
                /* the walk's step bound: the MAX step over EVERY row kind
                 * (the msgs alone stop at the last message — the trailing
                 * steps 13..24 run past it; the stepReset list is the real
                 * END) — PER FN GROUP (the sequential sub-drivers' own
                 * graphs) */
                {
                    int *mx = p->semMaxStep;
                    for (int i = 0; i < p->semMsgsN; i++)
                        if (FGOK(p->semMsgs[i].fnGroup) && mx[p->semMsgs[i].fnGroup] < p->semMsgs[i].step)
                            mx[p->semMsgs[i].fnGroup] = p->semMsgs[i].step;
                    for (int i = 0; i < p->semStatesN; i++)
                        if (FGOK(p->semStates[i].fnGroup) && mx[p->semStates[i].fnGroup] < p->semStates[i].step)
                            mx[p->semStates[i].fnGroup] = p->semStates[i].step;
                    for (int i = 0; i < p->semSpawnsN; i++)
                        if (FGOK(p->semSpawns[i].fnGroup) && mx[p->semSpawns[i].fnGroup] < p->semSpawns[i].step)
                            mx[p->semSpawns[i].fnGroup] = p->semSpawns[i].step;
                    for (int i = 0; i < p->semWaitsN; i++)
                        if (FGOK(p->semWaits[i].fnGroup) && mx[p->semWaits[i].fnGroup] < p->semWaits[i].step)
                            mx[p->semWaits[i].fnGroup] = p->semWaits[i].step;
                    for (int i = 0; i < p->semSfxN; i++)
                        if (FGOK(p->semSfx[i].fnGroup) && mx[p->semSfx[i].fnGroup] < p->semSfx[i].step)
                            mx[p->semSfx[i].fnGroup] = p->semSfx[i].step;
                    for (int i = 0; i < p->semTimersN; i++)
                        if (FGOK(p->semTimers[i].fnGroup) && mx[p->semTimers[i].fnGroup] < p->semTimers[i].step)
                            mx[p->semTimers[i].fnGroup] = p->semTimers[i].step;
                    for (int i = 0; i < p->semFadesN; i++)
                        if (FGOK(p->semFades[i].fnGroup) && mx[p->semFades[i].fnGroup] < p->semFades[i].step)
                            mx[p->semFades[i].fnGroup] = p->semFades[i].step;
                    for (int i = 0; i < p->semStepIncN; i++)
                        if (FGOK(p->semStepInc[i].fnGroup) && mx[p->semStepInc[i].fnGroup] <
                            p->semStepInc[i].step)
                            mx[p->semStepInc[i].fnGroup] =
                                p->semStepInc[i].step;
                    for (int i = 0; i < p->semFallsN; i++)
                        if (FGOK(p->semFalls[i].fnGroup) &&
                            mx[p->semFalls[i].fnGroup] < p->semFalls[i].step)
                            mx[p->semFalls[i].fnGroup] = p->semFalls[i].step;
                    for (int i = 0; i < p->semJumpsN; i++) {
                        if (FGOK(p->semJumps[i].fnGroup) && mx[p->semJumps[i].fnGroup] < p->semJumps[i].step)
                            mx[p->semJumps[i].fnGroup] = p->semJumps[i].step;
                        if (FGOK(p->semJumps[i].fnGroup) && mx[p->semJumps[i].fnGroup] <
                            p->semJumps[i].target)
                            mx[p->semJumps[i].fnGroup] =
                                p->semJumps[i].target;
                    }
                    for (int i = 0; i < p->semAGatesN; i++)
                        if (FGOK(p->semAGates[i].fnGroup) && mx[p->semAGates[i].fnGroup] <
                            p->semAGates[i].step)
                            mx[p->semAGates[i].fnGroup] =
                                p->semAGates[i].step;
                    for (int i = 0; i < p->semAwaitsN; i++)
                        if (FGOK(p->semAwaits[i].fnGroup) && mx[p->semAwaits[i].fnGroup] <
                            p->semAwaits[i].step)
                            mx[p->semAwaits[i].fnGroup] =
                                p->semAwaits[i].step;
                    for (int i = 0; i < p->semTimerSetsN; i++)
                        if (FGOK(p->semTimerSets[i].fnGroup) && mx[p->semTimerSets[i].fnGroup] <
                            p->semTimerSets[i].step)
                            mx[p->semTimerSets[i].fnGroup] =
                                p->semTimerSets[i].step;
                    /* W187-BGM: the AUDIO ROW families bound the walk the
                     * same way — the crossfade/newSong rows (W135-A6), the
                     * sticky song-change rows (W181) and the rumble/vibPlay
                     * rows fire at the step ENTRY (sem_enter_step), so a
                     * row whose step exceeds the group's bound from every
                     * OTHER family is UNREACHABLE: the walk terminal-checks
                     * past the step before it ever enters it. The measured
                     * corpus case: UFO5's fn-group 2 (the aftermath fn
                     * func_800D32D0) carries ONLY the stepInc@0 + the
                     * crossfade row at case 1 (Bgm_CrossfadeToTrack(
                     * BgmCmd_Track5), map6_s02_2.c:1797) — the falls markers
                     * that bound the compiled loader (semMaxStep[2] = 2)
                     * are NOT part of the GLB embed, so the embed-loaded
                     * walk ended at step 0's advance (semMaxStep[2] = 0)
                     * and the NextFear menu music NEVER fired. The step
                     * == -1 sentinel rows (the default-clause class, the
                     * LAST3 law-2 chain-master row) never bound: mx >= 0
                     * is already >= -1. */
                    for (int i = 0; i < p->semCrossN; i++)
                        if (FGOK(p->semCross[i].fnGroup) &&
                            mx[p->semCross[i].fnGroup] <
                            p->semCross[i].step)
                            mx[p->semCross[i].fnGroup] =
                                p->semCross[i].step;
                    for (int i = 0; i < p->semSongChangeN; i++)
                        if (FGOK(p->semSongChange[i].fnGroup) &&
                            mx[p->semSongChange[i].fnGroup] <
                            p->semSongChange[i].step)
                            mx[p->semSongChange[i].fnGroup] =
                                p->semSongChange[i].step;
                    for (int i = 0; i < p->semRumbleN; i++)
                        if (FGOK(p->semRumble[i].fnGroup) &&
                            mx[p->semRumble[i].fnGroup] <
                            p->semRumble[i].lo)
                            mx[p->semRumble[i].fnGroup] =
                                p->semRumble[i].lo;
                    for (int i = 0; i < p->semVibPlayN; i++)
                        if (FGOK(p->semVibPlays[i].fnGroup) &&
                            mx[p->semVibPlays[i].fnGroup] <
                            p->semVibPlays[i].step)
                            mx[p->semVibPlays[i].fnGroup] =
                                p->semVibPlays[i].step;
                    /* W170: the world-light rows bound the walk the same
                     * way (their step IS a case number) */
                    for (int i = 0; i < p->semLightIntsN; i++)
                        if (FGOK(p->semLightInts[i].fnGroup) &&
                            mx[p->semLightInts[i].fnGroup] <
                            p->semLightInts[i].step)
                            mx[p->semLightInts[i].fnGroup] =
                                p->semLightInts[i].step;
                    /* W179: the fire rows bound the walk the same way */
                    for (int i = 0; i < p->semFireStartsN; i++)
                        if (FGOK(p->semFireStarts[i].fnGroup) &&
                            mx[p->semFireStarts[i].fnGroup] <
                            p->semFireStarts[i].step)
                            mx[p->semFireStarts[i].fnGroup] =
                                p->semFireStarts[i].step;
                    for (int i = 0; i < p->semFireKillsN; i++)
                        if (FGOK(p->semFireKills[i].fnGroup) &&
                            mx[p->semFireKills[i].fnGroup] <
                            p->semFireKills[i].step)
                            mx[p->semFireKills[i].fnGroup] =
                                p->semFireKills[i].step;

                    /* W215 (glassvis): the glass break rows bound the walk
                     * the same way (CAFE2's steps 15/17) */
                    for (int i = 0; i < p->semGlassBreaksN; i++)
                        if (FGOK(p->semGlassBreaks[i].fnGroup) &&
                            mx[p->semGlassBreaks[i].fnGroup] <
                            p->semGlassBreaks[i].step)
                            mx[p->semGlassBreaks[i].fnGroup] =
                                p->semGlassBreaks[i].step;

                    /* W197: the smoke rows bound the walk the same way */
                    for (int i = 0; i < p->semSmokeStagesN; i++)
                        if (FGOK(p->semSmokeStages[i].fnGroup) &&
                            mx[p->semSmokeStages[i].fnGroup] <
                            p->semSmokeStages[i].step)
                            mx[p->semSmokeStages[i].fnGroup] =
                                p->semSmokeStages[i].step;

                    /* W207 (ENDSNOW): the weather rows bound the walk the
                     * same way (the ENDAA/ENDBA window rows at 31/8) */
                    for (int i = 0; i < p->semWeathersN; i++)
                        if (FGOK(p->semWeathers[i].fnGroup) &&
                            mx[p->semWeathers[i].fnGroup] <
                            p->semWeathers[i].step)
                            mx[p->semWeathers[i].fnGroup] =
                                p->semWeathers[i].step;

                    /* W199: the saucer rows bound the walk the same way
                     * (the UFO5 tail rows at steps 10/12/13 — under
                     * flags-false only 10 is walked, but the bound keeps
                     * the whole tail domain in the walk's max) */
                    for (int i = 0; i < p->semUfoSpawnsN; i++)
                        if (FGOK(p->semUfoSpawns[i].fnGroup) &&
                            mx[p->semUfoSpawns[i].fnGroup] <
                            p->semUfoSpawns[i].step)
                            mx[p->semUfoSpawns[i].fnGroup] =
                                p->semUfoSpawns[i].step;

                    for (int i = 0; i < p->semStepResetN; i++)
                        if (FGOK(p->semStepReset[i].fnGroup) && mx[p->semStepReset[i].fnGroup] <
                            p->semStepReset[i].step)
                            mx[p->semStepReset[i].fnGroup] =
                                p->semStepReset[i].step;
                    /* W136-T4: the embed's OWN skip-gate targets extend
                     * the bound the same way the compiled loader's does
                     * (the gate's target is the engine's own case number
                     * — the walk must dispatch it, never terminal-check
                     * past it) */
                    for (int i = 0; i < p->semSkipGatesN; i++)
                        if (FGOK(p->semSkipGates[i].fnGroup) &&
                            p->semSkipGates[i].target >
                                mx[p->semSkipGates[i].fnGroup])
                            mx[p->semSkipGates[i].fnGroup] =
                                p->semSkipGates[i].target;
                    if (p->semStepResetN == 0) {
                        /* no END marker: the walk's bound = the last
                         * group's own max (the honest END) */
                        for (int g = 0; g < SH1_DMS_SEM_FNS; g++)
                            if (g + 1 < SH1_DMS_SEM_FNS)
                                mx[g + 1] = mx[g + 1] ? mx[g + 1] : mx[g];
                    }
                }
                /* W127/F5: THE SLOT TABLE SEED — the dmsReads
                 * attribution: slot n <- the chara of the FIRST read
                 * for that slot whose chara is NOT among the driver's
                 * own spawn rows (the ambient/pre-spawned class:
                 * AMUSE2's slot0 <- ARSIA (Alessa — spawned by the
                 * PRECEDING LOOKAR driver, not by AMUSE2; the engine
                 * reads the ARSIA track INTO NPC_CHARA(0) every tick,
                 * map6_s04_2.c:3221). The driver's own spawns ride the
                 * timeline (the first-free allocation at the walk's
                 * step entries). The shared map7_s03 table carries slot
                 * 0 twice (SIBYL then LITL) — the FIRST read wins. */
                /* W170: the spawn-filled slot range. Chara_Spawn
                 * (spawn.c:35-101) allocates the FIRST free slot
                 * (model.charaId == Chara_None) — the driver's own
                 * kind-0 spawns fill slots 0..N-1 in order. The
                 * dmsReads (Dms_CharacterTransformGet, map7_s02_2.c:
                 * 2241-2242) only read a TRANSFORM track into a slot
                 * (position/rotation) and NEVER occupy it — the track
                 * name (e.g. "ALESSA") is NOT the slot's physical
                 * chara. So a dmsRead targeting a slot the spawns will
                 * fill must NOT seed it: the seed would pre-occupy the
                 * slot, pushing the spawn to a LATER slot and
                 * mis-attributing every SetState on that slot (HALLWAY
                 * case 1: NPC0 seeded "Alessa" -> GhostChildAlessa's
                 * spawn lands in NPC1 -> SetState 25 hits
                 * GhostChildAlessa (no controller row) instead of
                 * Dahlia (control 25 -> status 22)). The seed stands
                 * for the AMBIENT class only (slots >= N — the END
                 * and LAST zero-spawn drivers). */
                int nSpawnFree = 0;
                for (int e = 0; e < p->semSpawnsN; e++)
                    if (p->semSpawns[e].kind == 0) nSpawnFree++;
                for (int i = 0; i < p->semDmsReadsN; i++) {
                    const Sh1DmsSemDmsRead *r = &p->semDmsReads[i];
                    if (r->npc < 0 || r->npc >= SH1_DMS_SEM_SLOTS) continue;
                    if (r->npc < nSpawnFree) continue;  /* the spawn fills it */
                    if (p->semSlotSeeded[r->npc]) continue;   /* first wins */
                    const char *chara =
                        sh1_anm_dms_chara_name(r->name);
                    if (!chara) continue;     /* an unmapped track name */
                    int driverSpawned = 0;
                    for (int e = 0; e < p->semSpawnsN && !driverSpawned; e++)
                        if (p->semSpawns[e].kind == 0) {
                            const char *sc = p->semSpawns[e].chara;
                            /* "Chara_X" -> the chara name "X" */
                            if (!strncmp(sc, "Chara_", 6) &&
                                !strcmp(sc + 6, chara))
                                driverSpawned = 1;
                        }
                    if (driverSpawned) continue;
                    snprintf(p->semSlots[r->npc],
                             sizeof(p->semSlots[0]), "%s", chara);
                    p->semSlotSeeded[r->npc] = 1;
                }
                if (p->semMsgsN > 0 || p->semTimersN > 0 ||
                    p->semStatesN > 0)
                    LOG_INFO("[cutscene] driver SEMANTICS armed (W122 walk: "
                           "%d msgs, %d charaStates, %d timer steps, %d "
                           "stepInc, %d waits, %d fades, %d spawns, %d "
                           "sfxCalls, %d END markers; W127: %d fn group(s), "
                           "%d jump(s), %d audio gate(s), %d dmsReads, "
                           "%d awaitAnim(s), %d timerSet(s))\n",
                           p->semMsgsN, p->semStatesN, p->semTimersN,
                           p->semStepIncN, p->semWaitsN, p->semFadesN,
                           p->semSpawnsN, p->semSfxN, p->semStepResetN,
                           p->semFnGroups, p->semJumpsN, p->semAGatesN,
                           p->semDmsReadsN, p->semAwaitsN,
                           p->semTimerSetsN);
                /* W136-T4: the A7 family census — the embed's own rows
                 * (the loader-side twin of the emitter's per-file census;
                 * the feed-fn count is the armed DMS-feed fnGroups) */
                if (p->semCamsN > 0 || p->semBoneCamsN > 0 ||
                    p->semDmsLoadsN > 0 || p->semMachinesN > 0 ||
                    p->semDmsIndexN > 0 || p->semSpawn2sN > 0 ||
                    p->semSkipGatesN > 0 || p->semCamShiftXQ12 != 0) {
                    int feeds = 0;
                    for (int f = 0; f < SH1_DMS_SEM_FNS; f++)
                        feeds += p->semFeedFn[f] ? 1 : 0;
                    LOG_INFO("[cutscene] driver A7 families (W136-T4 embed: "
                           "%d cam(s), %d feed fnGroup(s), %d boneCam(s), "
                           "%d camShift (deltaQ12 %d), %d dmsLoad(s), "
                           "%d machine(s), %d dmsIndex, %d spawns2, "
                           "%d skipGate(s)) — the room GLB alone serves "
                           "the walk\n",
                           p->semCamsN, feeds, p->semBoneCamsN,
                           p->semCamShiftXQ12 != 0 ? 1 : 0,
                           (int)p->semCamShiftXQ12, p->semDmsLoadsN,
                           p->semMachinesN, p->semDmsIndexN,
                           p->semSpawn2sN, p->semSkipGatesN);
                }
            } else {
                free(rows);
                free(anims);
            }
        }
    }
    glb_close(&g);
    return ok;
}

/* ==================================================================== */
/* W134-W2a: THE COMPILED SEMANTICS + THE CHAIN (the walk-A integration)  */
/* The generated tables (sh1_dms_dr_tab.h <- tools/gen_cutscene_drivers  */
/* .py <- tools/driver_semantics.json) carry the SAME walk data the GLB  */
/* embeds carry for the W127 fields — plus the A7 fields the embeds do    */
/* NOT carry: the fnGroups' dispatch classes (A1 §6 D-2a), the master    */
/* chain (A6 root cause 1), spawns2 (the func_800E9260/9444/94C0/94F4    */
/* model-load/slot-spawn family — E10/E11/E12), the dmsLoads (the mid-   */
/* walk DMS container re-arm — D-1: AMUSE2->AMUSE2B + the finale's       */
/* LAST12->LAST5 hand-off + ENDC), the machineSets/dmsIndexWrites (the   */
/* master's own D_800F4805/D_800F4806 state) and the raw-NO_VALUE        */
/* timerSets (D-10: the DMS-off sentinel). Two roles: (a) the loose-     */
/* file fallback — a boot with no GLB embed arms the semantics walk      */
/* straight from the compiled tables; (b) THE source for the A7 fields   */
/* in every boot (the embed path keeps its own W127 copies — the same    */
/* data, so the two sources never disagree).                             */
/* ==================================================================== */

/* the ACTIVE compiled entry — under the chain, the ACTIVE segment's own
 * driver entry (the segment's fn group keys its rows); else the armed
 * driver's (the spawn/load rows + the dispatch classes) */
static const Sh1SemCDriver *sem_cdrv(const Sh1DmsPlayer *p) {
    return p->semSegDrv ? p->semSegDrv : p->semC;
}

/* the compiled entry for a DMS base name (NULL = none — OPEN is the only
 * file the generator skips: its compiled FULL driver + the W99 sub-
 * machine own it) */
static const Sh1SemCDriver *sh1_dms_semc_find(const char *base);
static void sh1_dms_sem_load_compiled(Sh1DmsPlayer *p,
                                      const Sh1SemCDriver *d);
/* W181-S7: the arm-time freeze fire (the driver's case-0
 * Player_ControlFreeze rows) — defined at the sem_player_* seam */
static void sem_player_freeze_arm_fire(Sh1DmsPlayer *p, const char *base);
static const Sh1SemCDriver *sh1_dms_semc_find(const char *base) {
    if (!base || !base[0]) return NULL;
    for (int i = 0; k_semCDrivers[i].name; i++)
        if (!strcmp(k_semCDrivers[i].name, base))
            return &k_semCDrivers[i];
    return NULL;
}

/* W234 (BUG 1, the persist-song disarm): THE END STOP-ROW CENSUS — does
 * this cutscene's own compiled walk carry a BGM stop row (an SD_Call
 * form-0 sfxId 18/22/23 — the stop/Speed1/Speed2 family, sd_call.c:216-
 * 240) anywhere in its rows? The engine's cutscene-END law splits on
 * exactly this census: a driver whose own rows stop the song (CAFE's
 * default-clause SD_Call(23), map0_s01_events.c:459) stops it at the
 * END; every other driver's song PERSISTS past the cutscene end (the
 * unconditional Bgm_Update(false), game_sys_states.c:143, keeps it
 * sounding — the stop is the NEXT room's Sd_BgmControl pass,
 * song_control.c:46-89, or the map-event fn at the SysState_Gameplay
 * return, e.g. OPEN's func_800DBE00 SD_Call(22), map0_s00_2.c:1179 —
 * the port models that map-event class at the disarm itself). A name
 * with NO compiled entry (OPEN — the generator's one skip) returns 0:
 * NOT the persist family — the caller keeps the disarm stop for it. */
int sh1_dms_sem_bgm_stop_rows(const char *base) {
    const Sh1SemCDriver *d = sh1_dms_semc_find(base);
    if (!d) return 0;
    for (int i = 0; i < d->nSfx; i++) {
        const Sh1SemCSfx *s = &d->sfx[i];
        if (s->form == 0 &&
            (s->sfxId == 18 || s->sfxId == 22 || s->sfxId == 23))
            return 1;
    }
    return 0;
}

/* W135-A4: the compiled entry's FIRST row step — the min step over the
 * copied row kinds (the same kinds the walk's step-bound loop counts).
 * The AMUSE2B split's own first row is its case-45 stepInc (the engine's
 * ONE fn func_800E3EF4 walks 43 -> 44 -> 45 -> ... 66 across the swapped
 * FS_BUFFER_14; the extractor split the schedule at the case-43 swap,
 * room_cutscene_table.json's "TWO DMS IN ONE DRIVER" note).
 * W137: numbered cases only. The negative steps are the extractor's
 * markers for code outside them (-1 the default clause, -2 before/after
 * the switch), and both halves of a split carry those: AMUSE2B's default-
 * clause SD_Call(19) made its "first step" -1, so the AMUSE2 hand-off
 * never qualified and the second half never played.
 * W197 (the RC-1 audit): the W159 roster-sharing copies ONE driver fn's
 * spawn rows into EVERY DMS that fn drives (the NPC slot array is one
 * global — the parse-time slot seeding needs them all; gen_driver_
 * semantics.py's W159 block). Those copies are ROSTER rows, not
 * schedule rows: the case they belong to sits in the OTHER half of the
 * split. AMUSE2B carries the roster-shared AMUSE2 case-25 Flauros
 * spawn (map6_s04_2.c:2914 — a pre-swap case), which made its min step
 * 25 <= the swap row's step 43, so sh1_dms_swap_handoff's continuation
 * test (`succStep <= rstep`) rejected the AMUSE2 -> AMUSE2B hand-off
 * and the walk ENDED at the fn's last step without ever playing the
 * AMUSE2B-phase rows (its msgs 54..75 never started; the 22 census-
 * missing voicelines of the RC-1 family's largest member). The engine's
 * own law: ONE fn walks 0..66 over the swapped FS_BUFFER_14 — the
 * successor's own schedule starts at its case-45 stepInc. The skip
 * mirrors the W164-A rosterShared skip the spawn FIRING already carries
 * (the row is the other window's own row). */
static int sh1_dms_sem_min_step(const Sh1SemCDriver *d) {
    int mn = SH1_DMS_SEM_STEPS;
    #define SEM_MIN(arr, n) do { \
        for (int i = 0; i < (n); i++) \
            if ((arr)[i].step >= 0 && mn > (arr)[i].step) \
                mn = (arr)[i].step; \
    } while (0)
    SEM_MIN(d->msgs, d->nMsgs);
    SEM_MIN(d->states, d->nStates);
    /* W197: the spawns skip the W159 roster-shared rows (the OTHER
     * half's cases — the compiled Sh1SemCSpawn carries the flag
     * gen_cutscene_drivers.py:1479 emits from rosterSharedFrom). */
    for (int i = 0; i < d->nSpawns; i++)
        if (!d->spawns[i].rosterShared &&
            d->spawns[i].step >= 0 && mn > d->spawns[i].step)
            mn = d->spawns[i].step;
    SEM_MIN(d->waits, d->nWaits);
    SEM_MIN(d->sfx, d->nSfx);
    SEM_MIN(d->timers, d->nTimers);
    SEM_MIN(d->fades, d->nFades);
    SEM_MIN(d->stepInc, d->nStepInc);
    SEM_MIN(d->falls, d->nFalls);
    SEM_MIN(d->agates, d->nAGates);
    SEM_MIN(d->awaits, d->nAwaits);
    SEM_MIN(d->timerSets, d->nTimerSets);
    #undef SEM_MIN
    if (mn == SH1_DMS_SEM_STEPS) mn = 0;
    return mn;
}

/* W137: does the compiled entry carry a row at `step`? (the same row kinds
 * as sh1_dms_sem_min_step) */
static int sh1_dms_sem_has_step(const Sh1SemCDriver *d, int step) {
    #define SEM_HAS(arr, n) do { \
        for (int i = 0; i < (n); i++) \
            if ((arr)[i].step == step) return 1; \
    } while (0)
    SEM_HAS(d->msgs, d->nMsgs);
    SEM_HAS(d->states, d->nStates);
    /* W197: the spawns skip the W159 roster-shared rows (the OTHER
     * half's cases — the same skip sh1_dms_sem_min_step carries; a
     * roster row is inert walk data, never a routing row). */
    for (int i = 0; i < d->nSpawns; i++)
        if (!d->spawns[i].rosterShared &&
            d->spawns[i].step == step) return 1;
    SEM_HAS(d->waits, d->nWaits);
    SEM_HAS(d->sfx, d->nSfx);
    SEM_HAS(d->timers, d->nTimers);
    SEM_HAS(d->fades, d->nFades);
    SEM_HAS(d->stepInc, d->nStepInc);
    SEM_HAS(d->falls, d->nFalls);
    SEM_HAS(d->agates, d->nAGates);
    SEM_HAS(d->awaits, d->nAwaits);
    SEM_HAS(d->timerSets, d->nTimerSets);
    #undef SEM_HAS
    return 0;
}

/* ==================================================================== */
/* W197-1: THE SPLIT-SECOND-HALF AUDIO-CURSOR SEED                        */
/* ==================================================================== */
/* The standalone boot of a container-swap successor (AMUSE2B.DMS — the
 * corpus's ONE member: the engine's func_800E3EF4 (map6_s04_2.c:2719) is
 * ONE state machine over FS_BUFFER_14 and the extractor splits its
 * schedule at the case-43 swap (:3018), so the second half's own
 * compiled entry starts at its case-45 stepInc — the walk boots
 * mid-machine and fast-forwards to it). THE ENGINE LAW: the ONE
 * driver's audioIdx D_800ED5AC resets ONLY at case 0 (`D_800ED5AC = 0`,
 * map6_s04_2.c:2752 — the AMUSE2 half's boot case; NOTHING resets it at
 * the swap: case 43 (:3011-3024) only re-points the container), so at
 * the AMUSE2B half's first message row (case 47, :3051) the cursor has
 * already consumed the AMUSE2 half's 13 fires (idx 0-12: msg42@4's 5
 * pages + the six 1-page rows + msg52@42's 2) — the first AMUSE2B-phase
 * fire is audioCmds[13] = 4656, NOT [0] = 4633. The CONTINUATION walk
 * already carries this (sh1_dms_split_enter preserves semAudioIdx — the
 * hand-off's own law); the STANDALONE boot armed at cursor 0 and fired
 * the WRONG 22 lines (idx 0-21, values 4633..4632 — the W188 census's
 * "AMUSE2B 22/34 fired, 12 missing (idx 22-33)" row: the array values
 * past idx 21 never played in that walk).
 *
 * THE SEED (the walk's first tick, once per boot): if the armed entry
 * is a continuation-split successor (its own first step PAST the
 * predecessor's dmsLoads row — sh1_dms_swap_handoff's own rule) whose
 * message rows stage the SAME audioCmds array as the predecessor's
 * (the ONE machine's own &D_800EBA64 at every site, map6_s04_2.c:2795/
 * :3051 — the OTHER swap families' per-fn cursors never qualify: the
 * finale's LAST12 rows pass g_Cutscene_MapMsgAudioIdx + D_800ED768
 * while LAST5's own pass D_800ED88C/D_800ED898, different variables, a
 * fresh 0 each), seed the cursor with the predecessor's fire count:
 * per message row nPages minus the ~J2 (VoiceStream) successors whose
 * chain advance returns Idle BEFORE the fire (map_msg.c:271-275 — the
 * mapmsg_j2_scan test the walk's own advance carries, sh1_mapmsg.c).
 * The AMUSE2 half: 5+1+1+1+1+1+1+2 = 13 (BOTH msg47 rows are FRESH
 * instances — the 1-page ~J0(1.0) message finishes ~1.7 s in, before
 * the case-7 timer's 1.0->39.0 at 10 DMS-frames/s auto-advance at
 * 3.8 s (Event_CutsceneTimerAdvance.h:28-42), so case 9's call
 * re-INITs and fires again — the activeMapMsgIdx equal + isMsgStringSet
 * false path, map_msg.c:74-77/:79-120).
 *
 * DOCUMENTED BOUND (the honest limit): the static seed counts every
 * predecessor row as a fresh INIT. A predecessor whose LATER
 * same-msgIdx row is a live-instance CONTINUATION (the AMUSE2B half's
 * own msg54@49/msg71@57 class — a row whose case runs while the prior
 * instance is still mid-page: the case-47 timer's 0->10 at 10/s = 1 s
 * beats the 2-page message's ~5.5 s, map_msg.c:74-77 leaves the
 * instance live, NO re-INIT fire) would overcount. No such pair exists
 * in any predecessor half of the corpus (AMUSE2B is the ONLY
 * continuation-split successor), and the gate
 * (tools/tests/w197_amuse2_chain_test.py) pins the derived sequence
 * against BOTH the decomp law and the continuation walk's own measured
 * fires. */
static int sem_split_same_audio(const Sh1SemCDriver *a,
                                const Sh1SemCDriver *b) {
    /* the same audioCmds array: the same u16 values over the same
     * count (the compiled pool spans differ per entry — the VALUES are
     * the machine's own &D_800EBA64 both halves stage) */
    if (a->nMsgs <= 0 || b->nMsgs <= 0) return 0;
    const Sh1SemCMsg *ma = &a->msgs[0], *mb = &b->msgs[0];
    if (ma->nAudio <= 0 || ma->nAudio != mb->nAudio) return 0;
    for (int c = 0; c < ma->nAudio; c++)
        if (k_semCmdPool[ma->cmdsFirst + c] !=
            k_semCmdPool[mb->cmdsFirst + c])
            return 0;
    return 1;
}

/* the entry's own audioCmd fire count: one INIT fire per message row
 * (events_util.c:575-579 + map_msg.c:118-120) + one fire per chain
 * advance into a NON-~J2 successor (map_msg.c:277-283; the ~J2
 * successor's advance returns Idle BEFORE the stop and the fire,
 * map_msg.c:271-275) = nPages minus the ~J2 successors */
static int sem_entry_msg_fires(const Sh1SemCDriver *d) {
    int fires = 0;
    for (int i = 0; i < d->nMsgs; i++) {
        const Sh1SemCMsg *m = &d->msgs[i];
        fires += m->nPages;
        for (int g = 1; g < m->nPages; g++)
            if (mapmsg_j2_scan(k_semPagePool[m->pagesFirst + g]))
                fires--;   /* map_msg.c:271-275 — the Idle-class advance */
    }
    return fires;
}

/* the boot seed itself — the walk's first tick, once per player init */
static void sem_boot_audio_seed(Sh1DmsPlayer *p) {
    const Sh1SemCDriver *succ = sem_cdrv(p);
    if (!succ || p->semChain) return;
    /* W233: THE FN-GROUP BOOT KNOB — FOGPOC_CUTFNGROUP=<n> (the
     * FOGPOC_EVENT_SUBJECT/BUTTON harness-seam class): the E2E/census
     * stand-in for the MAP-EVENT ARM of an event-dispatched fn group.
     * THE ENGINE LAW: the follow-up fn group of an event-dispatched
     * driver arms ONLY through its map-event row — AQRM's machine 2
     * (func_800D3420, eventParam 5) arms when row [17]
     * (map_events.c:153-162: TouchObbFacing + Button, mapPointIdx 4,
     * completeFlag EventFlag_306) fires on the scanner walk
     * (events_main.c:14-213 -> SysState_EventCallback ->
     * g_MapEventFuncs[5], game_sys_states.c:805-813) — the port's own
     * E-SPLIT surface (sh1_dms_esplit_arm via sh1_worldobj.c:559). The
     * headless --input boot carries NO map data for the driver's own
     * room (the default room GLB is another map), so the scanner can
     * never fire there; the knob arms the fn group DIRECTLY at the
     * walk's first tick — the sh1_dms_esplit_arm re-arm law's own
     * template (the fn-group switch + the fresh walk state, which the
     * boot already carries). With the room GLB staged the REAL surface
     * stays the path (tools/tests/w183_esplit_walk_test.py chain A:
     * the subject seam at mapPoint 4 + the button latch); the knob is
     * the no-map-data boot's documented stand-in (DISCLOSED). */
    {
        static int s_knobParsed = -1;
        static int s_knobGroup = -1;
        if (s_knobParsed < 0) {
            s_knobParsed = 1;
            const char *e = getenv("FOGPOC_CUTFNGROUP");
            if (e && e[0]) {
                int g = atoi(e);
                if (g >= 0) s_knobGroup = g;
            }
            if (s_knobGroup >= 0)
                LOG_INFO("[cutscene] the FN-GROUP BOOT KNOB armed: "
                       "FOGPOC_CUTFNGROUP=%d (the map-event arm's "
                       "harness stand-in — the event-dispatched fn "
                       "group arms directly; the engine's own arm is "
                       "the map-event row fire, events_main.c:14-213 "
                       "+ game_sys_states.c:805-813)\n", s_knobGroup);
        }
        if (s_knobGroup > 0 && s_knobGroup < p->semFnGroups &&
            p->semFnIdx == 0) {
            p->semFnIdx = s_knobGroup;
            if (getenv("FOGPOC_CUTTRACE"))
                fprintf(stderr, "[cuttrace] the FN-GROUP BOOT KNOB: "
                        "the walk arms at fn group %d (the E-SPLIT "
                        "re-arm law's boot twin)\n", s_knobGroup);
        }
    }
    if (sh1_dms_sem_min_step(succ) <= 0) return;   /* not a split 2nd half */
    for (int k = 0; k_semCDrivers[k].name; k++) {
        const Sh1SemCDriver *pre = &k_semCDrivers[k];
        if (pre == succ) continue;
        for (int i = 0; i < pre->nDmsLoads; i++) {
            const Sh1SemCDmsLoad *r = &pre->dmsLoads[i];
            if (r->step <= 0) continue;
            if (sh1_dms_semc_find(r->file) != succ) continue;
            /* sh1_dms_swap_handoff's own continuation rule: the
             * successor's own schedule starts PAST the swap row */
            if (sh1_dms_sem_min_step(succ) <= r->step) continue;
            /* the ONE machine's own array (the per-fn cursor families
             * never qualify — see the block banner) */
            if (!sem_split_same_audio(pre, succ)) continue;
            int seed = sem_entry_msg_fires(pre);
            p->semAudioIdx = seed;
            LOG_INFO("[cutscene] the split-second-half boot: the "
                   "audioCmds cursor seeded at %d (the %s half's %d "
                   "fires carry — the engine's ONE D_800ED5AC never "
                   "resets at the swap, map6_s04_2.c:2752; the first "
                   "fire is audioCmds[%d])\n",
                   seed, pre->name, seed, seed);
            return;
        }
    }
}

/* the state the ONE machine carries from one half of a split schedule into
 * the other: the timer (with its NO_VALUE sentinel — AMUSE2's case-43
 * write), the NPC slot table + its seeded latch, the audioIdx cursor (the
 * engine's ONE &D_800ED5AC runs both of AMUSE2's halves' msgs,
 * map6_s04_2.c:2751/:3002/:3051), the segment base name */
static void sh1_dms_split_enter(Sh1DmsPlayer *p, const Sh1SemCDriver *to,
                                int step) {
    int32_t timerQ12 = p->timerQ12;
    int dmsOff = p->semDmsOff;
    int audioIdx = p->semAudioIdx, msgIdx = p->semMsgIdx;
    char slots[SH1_DMS_SEM_SLOTS][24];
    int seeded[SH1_DMS_SEM_SLOTS];
    memcpy(slots, p->semSlots, sizeof(slots));
    memcpy(seeded, p->semSlotSeeded, sizeof(seeded));
    sh1_dms_sem_load_compiled(p, to);
    p->timerQ12 = timerQ12;
    p->semDmsOff = dmsOff;
    p->semAudioIdx = audioIdx;
    p->semMsgIdx = msgIdx;
    memcpy(p->semSlots, slots, sizeof(slots));
    memcpy(p->semSlotSeeded, seeded, sizeof(seeded));
    snprintf(p->semSegDms, sizeof(p->semSegDms), "%s", to->name);
    p->semStep = step;
    memset(p->semEntered, 0, sizeof(p->semEntered));
    memset(p->semS2AGateFired, 0, sizeof(p->semS2AGateFired));
    p->semWaitAcc = p->semFadeAcc = p->semCrossAcc = 0.0;
    p->semHoldAcc = 0.0;
    p->semSwapDone = 1;
}

/* W135-A4: THE CONTAINER-SWAP HAND-OFF (A1 §6 D-1) — the walk's terminal
 * form for the ONE engine fn that plays TWO DMS files. The engine's
 * func_800E3EF4 (map6_s04_2.c:2719) is ONE state machine over
 * FS_BUFFER_14: case 0 queues AMUSE2.DMS (:2754), case 43 — inside the
 * `if (Sd_AudioStreamingCheck() == AudioStreamingState_None)` block, after
 * `g_Cutscene_Timer = NO_VALUE` (:3014) — queues AMUSE2B.DMS into the SAME
 * buffer (:3018), case 44 waits the chunks (:3027), case 45 fixes the
 * header + spawns Dahlia (:3034-3042), and the machine walks ON through
 * cases 46-66 sampling the SWAPPED file (the timer restarting at 0 via the
 * Event_CutsceneTimerAdvance clamp-up law — NO_VALUE < startTime, so
 * case 47's (10.0, 0.0, 10.0, false, true) row floors it to 0). The
 * extractor splits the schedule at the swap (AMUSE2 rows 0-43, AMUSE2B
 * rows 45-66 — the room table's own note); this hand-off stitches the
 * split back into the engine's ONE walk: the ACTIVE entry's dmsLoads row
 * (step 43, file AMUSE2B) names a compiled entry whose own rows start
 * PAST the swap step — the walk continues into that entry's rows at its
 * first step, carrying the machine's own state over (the timer + the
 * NO_VALUE sentinel, the NPC slot table, the audioIdx cursor — the
 * engine's ONE machine's globals; the ending family's flag-branch loads
 * never qualify: their successor entries start at step 0, not past the
 * row). Returns 1 = the walk re-pointed (the caller continues). */
static int sh1_dms_swap_handoff(Sh1DmsPlayer *p, int step) {
    if (p->semSwapDone) return 0;
    const Sh1SemCDriver *cd = sem_cdrv(p);
    /* W136-T4: the embed's OWN dmsLoads rows serve FIRST (the owner's
     * GLB-alone law); the compiled entry's rows are the no-embed
     * fallback — the two sources carry the same rows. */
    for (int i = 0; ; i++) {
        int rstep;
        const char *rfile;
        if (p->semDmsLoadsN > 0) {
            if (i >= p->semDmsLoadsN) break;
            const Sh1DmsSemDmsLoad *r = &p->semDmsLoads[i];
            rstep = r->step;
            rfile = r->file;
        } else {
            if (!cd || i >= cd->nDmsLoads) break;
            const Sh1SemCDmsLoad *r = &cd->dmsLoads[i];
            rstep = r->step;
            rfile = r->file;
        }
        if (rstep <= 0 || rstep > step) continue;  /* mid-walk rows */
        const Sh1SemCDriver *succ = sh1_dms_semc_find(rfile);
        if (!succ || succ == cd) continue;
        int succStep = sh1_dms_sem_min_step(succ);
        if (succStep <= rstep) continue;   /* not a continuation split */
        int dmsOff = p->semDmsOff;
        sh1_dms_split_enter(p, succ, succStep);
        LOG_INFO("[cutscene] the container-swap hand-off: %s -> %s rows at "
               "step %d (the dmsLoads row @%d — the engine's ONE fn "
               "func_800E3EF4 walking on into the swapped FS_BUFFER_14, "
               "map6_s04_2.c:3018/:3034; the timer %s, the slot table + "
               "the audioIdx carry over)\n",
               cd->name, succ->name, succStep, rstep,
               dmsOff ? "= NO_VALUE (the off-window)" :
                        "carries");
        return 1;
    }
    return 0;
}

/* W137: THE INTERLEAVED SPLIT — the endings are one state machine over two
 * resident DMS files too, but they switch back and forth instead of once:
 *   func_800E787C (map7_s03_3.c:7253): ENDAA 1-16, ENDAB 17-19, ENDAA
 *     20-22, ENDAB 23-30, ENDAA 31-35 (the D_800F4806 writes :7283, :7396,
 *     :7438, :7483, :7538);
 *   func_800E86BC (:7660): ENDBA 1-3, ENDBB 4-7, ENDBA 8-11 (:7692, :7721,
 *     :7760).
 * The extractor files each case's rows under the DMS it samples, so a step
 * without rows in the active half may have them in the other: continue
 * there at that step. "The other half" is the hand-off's own split rule
 * above; the way back is open only once the walk has crossed over. */
static int sh1_dms_split_follow(Sh1DmsPlayer *p, int step) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd || step <= 0 || sh1_dms_sem_has_step(cd, step)) return 0;
    for (int k = 0; k_semCDrivers[k].name; k++) {
        const Sh1SemCDriver *a = &k_semCDrivers[k];
        if (a != cd && !p->semSwapDone) continue;
        for (int i = 0; i < a->nDmsLoads; i++) {
            const Sh1SemCDmsLoad *r = &a->dmsLoads[i];
            const Sh1SemCDriver *b = sh1_dms_semc_find(r->file);
            if (r->step <= 0 || !b || b == a ||
                sh1_dms_sem_min_step(b) <= r->step)
                continue;
            const Sh1SemCDriver *to = a == cd ? b : b == cd ? a : NULL;
            if (!to || !sh1_dms_sem_has_step(to, step)) continue;
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: one state machine, two DMS files — "
                   "%s -> %s rows (map7_s03_3.c:7253/:7660)\n", step,
                   cd->name, to->name);
            sh1_dms_split_enter(p, to, step);
            return 1;
        }
    }
    return 0;
}

/* the walk-data reset (the counts + the fn-group state + the chain state
 * + the NO_VALUE sentinel) — every arm/loader pass starts from zero */
static void sh1_dms_sem_reset(Sh1DmsPlayer *p) {
    for (int i = 0; i < p->semMsgsN; i++) {
        free(p->semMsgs[i].pages);
        p->semMsgs[i].pages = NULL;
        p->semMsgs[i].nPages = 0;
    }
    p->semMsgsN = p->semStatesN = p->semSpawnsN = 0;
    p->semWaitsN = p->semSfxN = p->semTimersN = p->semFadesN = 0;
    p->semAnimTimersN = 0;
    /* W207 (ENDSNOW): drop any queued weather call at the re-arm (a
     * stale queue would fire a dead driver's row into the fresh walk) */
    sh1_weather_cutscene_reset();
    /* W187: the arm re-arms the spawn-pending pass (the walk's top
     * consumes it once the boot's instances exist) */
    p->semSpawnPending = 1;
    p->semStepIncN = p->semStepResetN = p->semCrossN = 0;
    p->semSongChangeN = 0;   /* W181: the sticky song rows */
    p->semRumbleN = 0;
    p->semVibPlayN = 0;
    p->semJumpsN = p->semAGatesN = 0;
    p->semDmsReadsN = p->semClearsN = 0;
    p->semAwaitsN = p->semTimerSetsN = 0;
    p->semTimerMaxesN = 0;   /* W217-F2 */
    /* W148: the timer_C6 ramp state (the per-slot fade zeros with the
     * driver's own boot — the SubCharacter's own fresh state) */
    p->semTimerC6N = 0;
    memset(p->semNpcC6, 0, sizeof(p->semNpcC6));
    /* W219 (the LAST5 render-freeze #2 root cause): the falls rows are
     * APPEND-loaded by BOTH loaders (the compiled hand appends at
     * `&p->semFalls[p->semFallsN++]` :5244; the embed twin :2974) and
     * the bound block takes the max step over the WHOLE row array
     * (:5611) — so a count that survives the re-arm leaks the prior
     * chain segment's rows into the next segment's bound. The leaked
     * LAST12 falls rows (fn0 -1..17, fn1 -1..30) pinned semMaxStep to
     * {17, 30} for the LAST5 segments (whose own falls bound {7, 12}),
     * holding the fn1 walk 18 rowless seconds (steps 13-30 on the
     * 1.0 s/step fallback ladder) past the engine's own END — every
     * fn's switch case space is the driver's OWN data, fresh per
     * dispatch (func_800E7380 carries cases 0-12 ONLY: the default at
     * map7_s03_3.c:7189-7193 — steps[0] = 0; D_800F4805++; the END
     * fade — is the walk's terminal at step 13; fn0's func_800E70F0
     * the same at step 8, :7062-7069). With the count zeroed here the
     * fn0 walk ENDs at step 8, the fn1 walk at step 13, the whole
     * LAST5 chain ends at t 188.7 s (was 217.7 s) — and the E7380
     * tail feed no longer passes out-of-range steps (>= 13, dropped
     * by ln_dolly_walk's guard, sh1_lightning.c:2152) that drained
     * the epilogue static pool dead and froze the frames. */
    p->semFallsN = 0;
    /* the same append law for the lens-flare inhibit rows (:5343) —
     * latent today (LAST12/LAST5/the END* drivers all carry 0 rows),
     * but a stale count would ride the next segment's walk the same
     * way (the inhibit consumers iterate the live count, :8071) */
    p->semLensFlaresN = 0;
    /* W224: the same append law for the W179 chara-transparent /
     * material-set rows — the embed loader APPENDS both
     * (`&p->semTransps[p->semTranspsN++]` :3431,
     * `&p->semMatSets[p->semMatSetsN++]` :3453) and the consumer
     * serves the embed rows whenever EITHER count is live
     * (sem_charatransp_fire_group :8450 — shadowing the compiled twin
     * below it), so a count that survives the re-arm leaks the PRIOR
     * driver's rows into the next walk: two embed-armed finale drivers
     * in one process fire the first driver's
     * WorldGfx_CharaModelTransparentSet writes at matching (fnGroup,
     * step) (the corpus carriers: LAST3 map7_s03_3.c:6296/:6447, LAST4
     * :6657/:6686/:6714/:6761, ENDAB :7413, ENDBA :7706) AND shadow
     * the fresh walk's own compiled rows. The PR #1169 class (the
     * falls/lensflare completion) — the two W179 families were missed. */
    p->semTranspsN = 0;
    p->semMatSetsN = 0;
    p->semEpiStep = -1;
    p->semSkipGatesN = 0;
    p->semAtStep = -1;
    memset(p->semMaxStep, 0, sizeof(p->semMaxStep));
    memset(p->semSlots, 0, sizeof(p->semSlots));
    memset(p->semSlotSeeded, 0, sizeof(p->semSlotSeeded));
    p->semFnGroups = p->semFnIdx = 0;
    memset(p->semFnDisp, 0, sizeof(p->semFnDisp));   /* W195R */
    p->semC = NULL;
    p->semChain = NULL;
    p->semSegDrv = NULL;
    p->semSegDms[0] = 0;
    p->semSeg = 0;
    p->semDmsOff = 1;   /* W214: the NO_VALUE boot — see the timerQ12 init
                         * above; the first timerSet >= 0 write clears it */
    p->semSwapDone = 0;
    /* W135-A2: the scripted-camera state */
    memset(p->semCamPosQ12, 0, sizeof(p->semCamPosQ12));
    memset(p->semCamWatchQ12, 0, sizeof(p->semCamWatchQ12));
    p->semCamArmed = 0;
    p->semCamWarp = 0;
    memset(p->semFeedFn, 0, sizeof(p->semFeedFn));
    p->semCamShiftXQ12 = 0;
    p->semHeroRotYQ12 = 0;
    /* W170: the world-light rows + the boot snapshot */
    p->semLightIntsN = 0;
    p->semEnvPairsN = 0;   /* W172: same reset law as the light rows —
                            * the walk's re-arm starts from zero rows */
    p->semEnvTransitionsN = 0;   /* W219: same reset law (the env-side
                                  * var slots themselves carry — the
                                  * engine's own map statics) */
    p->semEnvTransRatesN = 0;
    p->semFireStartsN = 0;   /* W179: same reset law — the fire rows
                              * re-arm from zero */
    p->semFireKillsN = 0;
    p->semGlassBreaksN = 0;   /* W215 (glassvis): same reset law — the
                              * glass rows re-arm from zero */
    p->semGlassHoldArmed = 0; /* the walk-top hold arm re-arms */
    sh1_glass_cutscene_reset(); /* W215: the module's stale PENDING row +
                              * dump binding clear (the HOLD itself never
                              * clears in-process — the engine's
                              * EventFlag_46/47 law: the windows stay
                              * broken; a stand-in firing during ANY walk
                              * (CAFE's own driver never calls the glass
                              * family, map0_s01_events.c:140/:174) is
                              * the engine violation — the gate's D3) */
    p->semUfoSpawnsN = 0;   /* W199: same reset law — the saucer rows
                            * re-arm from zero */
    p->semUfoOverlay = -1;
    p->semUfoStepDataQ12 = 0;
    p->semUfoTailAccQ12 = 0;
    p->semUfoBobDir = 0;
    p->semUfoLastStep = -99;
    p->semHumLoopsN = 0;   /* W201: same reset law — the hum rows */
    p->semHumVolQ12 = 0;
    p->semHumTQ12 = 0;
    p->semHumKeyed = 0;
    p->semHumLastStep = -99;
    p->semFalloffLoopsN = 0;   /* W231: same reset law — the
                                * falloff rows re-arm from zero */
    p->semLightSetsN = 0;  /* W206: same reset law — the lightset rows */
    p->semLightOrbitParamsN = 0;
    p->semLightOrbitsN = 0;
    p->semLightOrbitAngleQ12 = 0;
    p->semLightOrbitBaseQ12 = 0;
    p->semLightOrbitExtraQ12 = 0;
    p->semBloodSplashN = 0;   /* W181: same reset law — the blood rows
                              * re-arm from zero */
    p->semBloodPoolsN = 0;
    p->semBloodClearsN = 0;
    p->semBloodAccQ12 = 0;
    p->semBloodRng = 1u;
    p->semSfxPosAccQ12 = 0;   /* W208: the DRIVR cooldown field re-arms
                               * on the compiled route too (the WIP
                               * missed this one — the accumulate-on-
                               * reload class the smoke rows' comment
                               * documents above) */
    p->semSfxPosAccArmed = 0;
    p->semSfxPosOffStep = -1; /* W220: same reset law — the offset
                              * latch re-arms on the compiled route
                              * (the same accumulate-on-reload class) */
    p->semSfxPosOffAccQ12 = 0;
    p->semSfxPosOffFired = 0;
    p->semSmokeStagesN = 0;  /* W197: same reset law — the smoke rows
                              * re-arm from zero (the omission was latent:
                              * AMUSE1 loads once; the W207 ENDAA/ENDBA
                              * drivers RE-LOAD per container swap and
                              * exposed the accumulate-on-reload class) */
    p->semWeathersN = 0;     /* W207: same reset law — the weather rows
                              * re-arm from zero (ENDAA's three compiled
                              * loads would else triple-fire the step-31
                              * one-shot) */
    p->semLightIntBootQ12 = sh1_scene_light_intensity_q12_get();
    /* W207 (the spawnmap/twin salvage): the twin ROWS re-arm from zero
     * (the sem_ctrltwin_fire_group reads them per segment load — the
     * accumulate-on-reload class the smokeStages reset documents); the
     * twin BIT (semCtrlTwinMonster) is deliberately NOT touched here:
     * it is the ENGINE's dispatch-table write, which survives every
     * sub-driver hand-off until the next func_800E9498/94AC fire
     * (map7_s03_3.c:8092-8100) — only the boot reset (player_init)
     * re-writes the default. */
    p->semCtrlTwinSwapsN = 0;
    /* W136-T4: the embed's malloc'd A7 rows — the compiled loader's
     * reset frees them so the compiled route serves under the chain (a
     * fresh copy would be a second owner of the same rows) */
    free(p->semCams);   free(p->semBoneCams);  free(p->semDmsLoads);
    free(p->semMachines); free(p->semDmsIndex); free(p->semSpawn2s);
    p->semCams = NULL;      p->semCamsN = 0;
    p->semBoneCams = NULL;  p->semBoneCamsN = 0;
    p->semDmsLoads = NULL;  p->semDmsLoadsN = 0;
    p->semMachines = NULL;  p->semMachinesN = 0;
    p->semDmsIndex = NULL;  p->semDmsIndexN = 0;
    p->semSpawn2s = NULL;   p->semSpawn2sN = 0;
}

/* W135-A2 (A5 D5): the camera rows' LOAD-TIME derivations — the
 * targetSet/watchSet rows (kind 2/3) mark the fnGroups carrying the
 * DMS-feed tail (the fn's own per-tick camera source: the feed's
 * `if (g_Cutscene_Timer >= Q12(0.0f)) { Dms_CameraTargetsGet...;
 * vcUserCamTarget/vcUserWatchTarget }` post-switch block —
 * map0_s00_2.c:226-233); the camShift rows (the UFO3 world shift,
 * map5_s01.c:1044-1049) latch the family delta. The posSet/lookSet
 * CONSTANTS are consumed at their step in sem_enter_step (the
 * case-body one-shots), NOT here.
 * W137: shared by BOTH boot routes. A room GLB embedded before W136-T4
 * carries no camera rows, so its boot must take them from the compiled entry
 * too — without it the feed never runs and the cutscene camera never moves. */
static void sh1_dms_sem_load_cams(Sh1DmsPlayer *p, const Sh1SemCDriver *d) {
    for (int i = 0; i < d->nCams; i++) {
        const Sh1SemCCam *c = &d->cams[i];
        if (c->fnGroup < 0 || c->fnGroup >= SH1_DMS_SEM_FNS) continue;
        if (c->kind == 2 || c->kind == 3)
            p->semFeedFn[c->fnGroup] = 1;
    }
    for (int i = 0; i < d->nCamShifts; i++) {
        const Sh1SemCCamShift *s = &d->camShifts[i];
        if (s->axis != 0) continue;   /* the vx family (the only form) */
        p->semCamShiftXQ12 = s->deltaQ12;
    }
    /* W167 (HALLWAY audit): the compiled hero-rotation offset (the
     * one pending row; 0 rows for 42 drivers) */
    for (int i = 0; i < d->nHeroRotYs; i++) {
        p->semHeroRotYQ12 = d->heroRotYs[i].deltaQ12;
    }
}

/* W175: THE PLAYBACK-GATE PATCH — an old-vintage room-GLB embed carries
 * charaStates rows WITHOUT the playbackGate field (the embed schema
 * predates it), so the gate flag is patched onto the loaded rows from
 * the armed driver's OWN compiled rows (the skipgates/cams patch class:
 * the same (fnGroup, step, state, target) key the embed parser dedupes
 * on). The compiled-sourced loads (the chain segment loads,
 * sh1_dms_sem_load_compiled) already carry the field — the patch is
 * idempotent for them. */
static void sh1_dms_sem_gate_patch(Sh1DmsPlayer *p,
                                   const Sh1SemCDriver *d) {
    if (!d) return;
    for (int i = 0; i < d->nStates; i++) {
        if (!d->states[i].playbackGate) continue;
        for (int e = 0; e < p->semStatesN; e++) {
            Sh1DmsSemState *s = &p->semStates[e];
            if (s->fnGroup == d->states[i].fnGroup &&
                s->step == d->states[i].step &&
                s->state == d->states[i].state &&
                !strcmp(s->target, d->states[i].target))
                s->playbackGate = 1;
        }
    }
}

/* the copy: the compiled entry's rows into the player's walk arrays (the
 * same bounded copies the GLB embed loader runs — a hostile row count is
 * the LOUD reject, the arrays fill to their caps and the walk stands down
 * on what did not fit; reject-not-crash). The slot seeding (the dmsReads
 * first-read law) + the step bound (the max step over every row kind)
 * mirror the embed loader verbatim. */
static void sh1_dms_sem_load_compiled(Sh1DmsPlayer *p,
                                      const Sh1SemCDriver *d) {
    if (!d) return;
    sh1_dms_sem_reset(p);
    /* W203-B: the ACTIVE-DMS name arms at EVERY compiled load — the
     * standalone walks previously left semSegDms EMPTY (only the chain
     * hand-off, the fn-group switch and the container swap re-pointed
     * it AFTER a load had cleared it), so the per-driver hooks gated
     * on it (the W183 ln hooks for a standalone LAST5 boot, the W203-B
     * hum) never matched. The chain/container paths re-point it per
     * segment after their own loads. */
    snprintf(p->semSegDms, sizeof(p->semSegDms), "%s", d->name);
    p->semC = d;
    p->semFnGroups = d->nGroups < SH1_DMS_SEM_FNS ?
                     d->nGroups : SH1_DMS_SEM_FNS;
    /* W195R: the per-group dispatch classes (the fn-group terminal
     * hand-off's own law — see the semFnDisp field note; 2 = the
     * event-chain class, the flag-gated Tick hand-off that never fires
     * under the headless flags-FALSE law) */
    for (int i = 0; i < p->semFnGroups; i++)
        p->semFnDisp[i] = d->disp[i];
    for (int i = 0; i < d->nMsgs && p->semMsgsN < SH1_DMS_SEM_MSGS; i++) {
        const Sh1SemCMsg *sm = &d->msgs[i];
        Sh1DmsSemMsg *m = &p->semMsgs[p->semMsgsN++];
        memset(m, 0, sizeof(*m));
        m->step = sm->step; m->fnGroup = sm->fnGroup;
        m->msgIdx = sm->msgIdx; m->plain = sm->plain;
        m->hasTimerGe = sm->hasTimerGe; m->timerGeQ12 = sm->timerGeQ12;
        /* W236: the row's driver fn — the W183-F4 same-fn branch-pair
         * law (sem_msg_at) needs it on THIS compiled-fallback surface
         * too (the census's vintage walk arms the fallback): the fn-less
         * first-row pick fired GARAGE1 case-28's if-side msg 38 where
         * the flags-FALSE engine shows the ELSE row 44
         * (map5_s03_2.c:510-522) */
        snprintf(m->fn, sizeof(m->fn), "%s", sm->fn);
        m->nAudio = sm->nAudio < SH1_DMS_SEM_CMDS ? sm->nAudio
                                                  : SH1_DMS_SEM_CMDS;
        for (int c = 0; c < m->nAudio; c++)
            m->audioCmds[c] = k_semCmdPool[sm->cmdsFirst + c];
        m->nAdj = sm->nAdj < SH1_DMS_SEM_ADJ ? sm->nAdj : SH1_DMS_SEM_ADJ;
        for (int c = 0; c < m->nAdj; c++)
            m->adjacent[c] = k_semAdjPool[sm->adjFirst + c];
        m->nPages = sm->nPages < SH1_DMS_SEM_PAGES ? sm->nPages
                                                    : SH1_DMS_SEM_PAGES;
        if (m->nPages > 0) {
            m->pages = (char (*)[SH1_DMS_SEM_PAGECH])malloc(
                sizeof(*m->pages) * (size_t)m->nPages);
            if (!m->pages) m->nPages = 0;   /* the loud degradation: the
                                              * msg holds without pages */
        }
        for (int g = 0; g < m->nPages; g++)
            snprintf(m->pages[g], SH1_DMS_SEM_PAGECH, "%s",
                     k_semPagePool[sm->pagesFirst + g]);
    }
    for (int i = 0; i < d->nStates && p->semStatesN < SH1_DMS_SEM_STATES;
         i++) {
        Sh1DmsSemState *s = &p->semStates[p->semStatesN++];
        s->step = d->states[i].step; s->fnGroup = d->states[i].fnGroup;
        s->state = d->states[i].state;
        s->playbackGate = d->states[i].playbackGate;   /* W175 */
        snprintf(s->target, sizeof(s->target), "%s", d->states[i].target);
    }
    for (int i = 0; i < d->nSpawns && p->semSpawnsN < SH1_DMS_SEM_SPAWNS;
         i++) {
        Sh1DmsSemSpawn *s = &p->semSpawns[p->semSpawnsN++];
        s->step = d->spawns[i].step; s->fnGroup = d->spawns[i].fnGroup;
        s->kind = d->spawns[i].kind;
        snprintf(s->chara, sizeof(s->chara), "%s", d->spawns[i].chara);
        s->rosterShared = d->spawns[i].rosterShared;  /* W164-A */
        /* W188+W187 (the union): the compiled table's position trio
         * + hasPos (spawn.c:111-115) and the payload's stateStep/
         * spawnFlags (spawn.c:96) — the same fields the embed parse
         * reads. */
        s->xQ12 = d->spawns[i].xQ12; s->zQ12 = d->spawns[i].zQ12;
        s->rotYQ312 = d->spawns[i].rotYQ312;
        s->stateStep = d->spawns[i].stateStep;
        s->spawnFlags = d->spawns[i].spawnFlags;
        s->hasPos = d->spawns[i].hasPos;
    }
    for (int i = 0; i < d->nWaits && p->semWaitsN < SH1_DMS_SEM_WAITS; i++) {
        Sh1DmsSemWait *w = &p->semWaits[p->semWaitsN++];
        w->step = d->waits[i].step; w->fnGroup = d->waits[i].fnGroup;
        w->seconds = d->waits[i].seconds;
    }
    for (int i = 0; i < d->nSfx && p->semSfxN < SH1_DMS_SEM_SFX; i++) {
        Sh1DmsSemSfx *s = &p->semSfx[p->semSfxN++];
        s->step = d->sfx[i].step; s->fnGroup = d->sfx[i].fnGroup;
        s->sfxId = d->sfx[i].sfxId; s->form = d->sfx[i].form;
        s->tgQ12 = d->sfx[i].timerGuardQ12; s->tgOp = d->sfx[i].timerGuardOp;
        s->pend = 0;
    }
    for (int i = 0; i < d->nTimers && p->semTimersN < SH1_DMS_SEM_TIMERS;
         i++) {
        const Sh1SemCTimer *t = &d->timers[i];
        Sh1DmsSemTimer *tt = &p->semTimers[p->semTimersN++];
        tt->step = t->step; tt->fnGroup = t->fnGroup;
        tt->fromQ12 = t->fromQ12; tt->rateQ12 = t->rateQ12;
        tt->capQ12 = t->capQ12;
        tt->clamp = t->clamp; tt->autoAdv = t->autoAdv; tt->handMin = t->handMin;
        tt->floorQ12 = t->floorQ12;
    }
    /* W217-F2: the standalone MAX lifts */
    for (int i = 0; i < d->nTimerMaxes &&
             p->semTimerMaxesN < SH1_DMS_SEM_TIMER_MAXES; i++) {
        const Sh1SemCTimerMax *tm = &d->timerMaxes[i];
        Sh1DmsSemTimerMax *tt = &p->semTimerMaxes[p->semTimerMaxesN++];
        tt->step = tm->step; tt->fnGroup = tm->fnGroup;
        tt->floorQ12 = tm->floorQ12;
    }
    for (int i = 0; i < d->nAnimTimers && p->semAnimTimersN < SH1_DMS_SEM_STEPS;
         i++) {
        const Sh1SemCAnimTimer *t = &d->animTimers[i];
        Sh1DmsSemAnimTimer *tt = &p->semAnimTimers[p->semAnimTimersN++];
        tt->step = t->step; tt->fnGroup = t->fnGroup;
        tt->activeGate = t->activeGate; tt->capQ12 = t->capQ12;
        tt->clampToEnd = t->clampToEnd; tt->sfxId = t->sfxId;
    }
    for (int i = 0; i < d->nFades && p->semFadesN < SH1_DMS_SEM_FADES; i++) {
        const Sh1SemCFade *f = &d->fades[i];
        Sh1DmsSemFade *ff = &p->semFades[p->semFadesN++];
        ff->step = f->step; ff->fnGroup = f->fnGroup;
        ff->fadeOut = f->fadeOut; ff->timestepF = f->timestepF;
        ff->cmd = f->cmd; ff->fadeType = f->fadeType;
        ff->timestepQ12 = f->timestepQ12;
        ff->timerGuardQ12 = f->timerGuardQ12;
    }
    for (int i = 0; i < d->nStepInc && p->semStepIncN < SH1_DMS_SEM_STEPS;
         i++) {
        Sh1DmsSemStepRow *r = &p->semStepInc[p->semStepIncN++];
        r->step = d->stepInc[i].step; r->fnGroup = d->stepInc[i].fnGroup;
        r->gated = d->stepInc[i].gated;
    }
    for (int i = 0; i < d->nStepReset && p->semStepResetN < SH1_DMS_SEM_STEPS;
         i++) {
        Sh1DmsSemStepRow *r = &p->semStepReset[p->semStepResetN++];
        r->step = d->stepReset[i].step; r->fnGroup = d->stepReset[i].fnGroup;
        r->gated = d->stepReset[i].gated;
    }
    for (int i = 0; i < d->nFalls && p->semFallsN < SH1_DMS_SEM_STEPS;
         i++) {
        Sh1DmsSemFall *r = &p->semFalls[p->semFallsN++];
        r->step = d->falls[i].step; r->fnGroup = d->falls[i].fnGroup;
        r->falls = d->falls[i].falls;
    }
    for (int i = 0; i < d->nCross && p->semCrossN < SH1_DMS_SEM_STEPS; i++) {
        Sh1DmsSemCross *r = &p->semCross[p->semCrossN++];
        r->step = d->cross[i].step; r->fnGroup = d->cross[i].fnGroup;
        r->law = d->cross[i].law;
        snprintf(r->track, sizeof(r->track), "%s", d->cross[i].track);
    }
    /* W181 (S3/BGM): the sticky song-change rows (the compiled twin of
     * the embed's songChanges[] — the same (fnGroup, step) key) */
    for (int i = 0; i < d->nSongChange &&
             p->semSongChangeN < SH1_DMS_SEM_STEPS; i++) {
        Sh1DmsSemSongChange *r = &p->semSongChange[p->semSongChangeN++];
        r->step = d->songChange[i].step;
        r->fnGroup = d->songChange[i].fnGroup;
        snprintf(r->track, sizeof(r->track), "%s", d->songChange[i].track);
    }
    for (int i = 0; i < d->nRumble &&
             p->semRumbleN < SH1_DMS_SEM_STEPS; i++) {
        Sh1DmsSemRumble *r = &p->semRumble[p->semRumbleN++];
        r->fnGroup = d->rumble[i].fnGroup;
        r->lo = d->rumble[i].lo; r->hi = d->rumble[i].hi;
        r->fired = 0;
    }
    for (int i = 0; i < d->nVibPlays &&
             p->semVibPlayN < SH1_DMS_SEM_STEPS; i++) {
        Sh1DmsSemVibPlay *v = &p->semVibPlays[p->semVibPlayN++];
        v->step = d->vibPlays[i].step; v->fnGroup = d->vibPlays[i].fnGroup;
        v->scriptIdx = d->vibPlays[i].scriptIdx;
        v->strength = d->vibPlays[i].strength;
        v->fired = 0;
    }
    for (int i = 0; i < d->nJumps && p->semJumpsN < SH1_DMS_SEM_JUMPS; i++) {
        Sh1DmsSemJump *j = &p->semJumps[p->semJumpsN++];
        j->step = d->jumps[i].step; j->fnGroup = d->jumps[i].fnGroup;
        j->target = d->jumps[i].target;
        j->guard = d->jumps[i].guard;   /* W155: the compiled guard class */
        j->holdQ12 = d->jumps[i].holdQ12;   /* W156-D: the counter threshold */
    }
    /* W135-A1: THE SKIP GATES — the compiled pre-switch Pad blocks
     * (k_semCSkipGates <- tools/driver_semantics.json's skipGates[];
     * the twin rows deduped at the compile). OPEN's gate rides the
     * hand-written OPEN sub-machine below (the generator skips OPEN —
     * the fn is the W99 compiled driver's own). */
    for (int i = 0; i < d->nSkipGates &&
         p->semSkipGatesN < SH1_DMS_SEM_SKIPGATES; i++) {
        Sh1DmsSemSkipGate *g = &p->semSkipGates[p->semSkipGatesN++];
        g->fnGroup = d->skipGates[i].fnGroup;
        g->stepLo = d->skipGates[i].stepLo;
        g->stepHi = d->skipGates[i].stepHi;
        g->target = d->skipGates[i].target;
        g->loStrict = d->skipGates[i].loStrict;
        g->hiStrict = d->skipGates[i].hiStrict;
        g->kind = d->skipGates[i].kind;
        g->exclA = d->skipGates[i].exclA;
        g->exclB = d->skipGates[i].exclB;
        g->xaStop = d->skipGates[i].xaStop;
    }
    for (int i = 0; i < d->nAGates && p->semAGatesN < SH1_DMS_SEM_AGATES;
         i++) {
        Sh1DmsSemAudioGate *a = &p->semAGates[p->semAGatesN++];
        a->step = d->agates[i].step; a->fnGroup = d->agates[i].fnGroup;
        a->cls = d->agates[i].cls;
    }
    for (int i = 0; i < d->nDmsReads &&
         p->semDmsReadsN < SH1_DMS_SEM_SLOTS * 4; i++) {
        Sh1DmsSemDmsRead *r = &p->semDmsReads[p->semDmsReadsN++];
        r->step = d->dmsReads[i].step; r->fnGroup = d->dmsReads[i].fnGroup;
        r->npc = d->dmsReads[i].npc;
        snprintf(r->name, sizeof(r->name), "%s", d->dmsReads[i].name);
    }
    for (int i = 0; i < d->nClears && p->semClearsN < SH1_DMS_SEM_SLOTS * 4;
         i++) {
        Sh1DmsSemClear *c = &p->semClears[p->semClearsN++];
        c->step = d->clears[i].step; c->fnGroup = d->clears[i].fnGroup;
        c->npc = d->clears[i].npc;
        c->op = d->clears[i].op;
    }
    for (int i = 0; i < d->nAwaits && p->semAwaitsN < SH1_DMS_SEM_WAITS;
         i++) {
        const Sh1SemCAwait *a = &d->awaits[i];
        Sh1DmsSemAwait *aa = &p->semAwaits[p->semAwaitsN++];
        aa->step = a->step; aa->fnGroup = a->fnGroup;
        aa->state = a->state; aa->form = a->form;
        snprintf(aa->target, sizeof(aa->target), "%s", a->target);
    }
    for (int i = 0; i < d->nTimerSets &&
         p->semTimerSetsN < SH1_DMS_SEM_TIMERS; i++) {
        Sh1DmsSemTimerSet *t = &p->semTimerSets[p->semTimerSetsN++];
        t->step = d->timerSets[i].step; t->fnGroup = d->timerSets[i].fnGroup;
        t->valueQ12 = d->timerSets[i].valueQ12;
        t->guard = d->timerSets[i].guard;
    }
    /* W171: the lens-flare inhibit rows (k_semCLensFlares — the
     * compiled twin of the embed's lensFlares[]) */
    for (int i = 0; i < d->nLensFlares &&
         p->semLensFlaresN < SH1_DMS_SEM_LENSFLARES; i++) {
        Sh1DmsSemLensFlare *t = &p->semLensFlares[p->semLensFlaresN++];
        t->step = d->lensFlares[i].step;
        t->fnGroup = d->lensFlares[i].fnGroup;
        t->set = d->lensFlares[i].set;
    }
    /* W207 (the spawnmap/twin salvage): the controller twin swap rows
     * (k_semCCtrlTwins — the compiled twin of the JSON's
     * ctrlTwinSwaps[]; the walk fn's own func_800E9498/func_800E94AC
     * fires, map7_s03_3.c:8092-8100). The twin STATE
     * (semCtrlTwinMonster) is deliberately NOT reset here — see the
     * sem_ctrltwin_apply law below. */
    for (int i = 0; i < d->nCtrlTwinSwaps &&
         p->semCtrlTwinSwapsN < SH1_DMS_SEM_CTRLTWINS; i++) {
        Sh1DmsSemCtrlTwin *t = &p->semCtrlTwinSwaps[p->semCtrlTwinSwapsN++];
        t->step = d->ctrlTwinSwaps[i].step;
        t->fnGroup = d->ctrlTwinSwaps[i].fnGroup;
        t->to = d->ctrlTwinSwaps[i].to;
    }
    /* W170: the world-light multiplier rows (k_semCLightInts — the
     * compiled twin of the embed's lightIntensities[]) */
    for (int i = 0; i < d->nLightInts &&
         p->semLightIntsN < SH1_DMS_SEM_LIGHTINTS; i++) {
        Sh1DmsSemLightInt *t = &p->semLightInts[p->semLightIntsN++];
        t->step = d->lightInts[i].step;
        t->fnGroup = d->lightInts[i].fnGroup;
        t->valueQ12 = d->lightInts[i].valueQ12;
    }
    /* W172: the instant env-preset rows (k_semCEnvPairs — the compiled
     * twin of the embed's worldEnvPairs[]) */
    for (int i = 0; i < d->nEnvPairs &&
         p->semEnvPairsN < SH1_DMS_SEM_ENVPAIRS; i++) {
        Sh1DmsSemEnvPair *t = &p->semEnvPairs[p->semEnvPairsN++];
        t->step = d->envPairs[i].step;
        t->fnGroup = d->envPairs[i].fnGroup;
        t->idx0 = d->envPairs[i].idx0;
        t->idx1 = d->envPairs[i].idx1;
    }
    /* W219: the eased env-transition rows (k_semCEnvTransitions +
     * k_semCEnvTransRates — the compiled twins of the embed's
     * worldEnvTransitions[]/worldEnvTransitionRates[]) */
    for (int i = 0; i < d->nEnvTransitions &&
         p->semEnvTransitionsN < SH1_DMS_SEM_ENVTRANS; i++) {
        Sh1DmsSemEnvTransition *t =
            &p->semEnvTransitions[p->semEnvTransitionsN++];
        t->step = d->envTransitions[i].step;
        t->fnGroup = d->envTransitions[i].fnGroup;
        t->idx0 = d->envTransitions[i].idx0;
        t->idx1 = d->envTransitions[i].idx1;
        t->varId = d->envTransitions[i].varId;
        t->startQ12 = d->envTransitions[i].startQ12;
        t->endQ12 = d->envTransitions[i].endQ12;
        t->seedQ12 = d->envTransitions[i].seedQ12;
    }
    for (int i = 0; i < d->nEnvTransRates &&
         p->semEnvTransRatesN < SH1_DMS_SEM_ENVTRANSRATES; i++) {
        Sh1DmsSemEnvTransRate *t =
            &p->semEnvTransRates[p->semEnvTransRatesN++];
        t->step = d->envTransRates[i].step;
        t->fnGroup = d->envTransRates[i].fnGroup;
        t->varId = d->envTransRates[i].varId;
        t->rateQ12 = d->envTransRates[i].rateQ12;
        t->clampMaxQ12 = d->envTransRates[i].clampMaxQ12;
    }
    /* W179 (AQRM fire audit): the cutscene fire lit/kill rows
     * (k_semCFireStarts/k_semCFireKills — the compiled twins of the
     * embed's fireStarts[]/fireKills[]) */
    for (int i = 0; i < d->nFireStarts &&
         p->semFireStartsN < SH1_DMS_SEM_FIRESTARTS; i++) {
        Sh1DmsSemFireStart *t = &p->semFireStarts[p->semFireStartsN++];
        t->step = d->fireStarts[i].step;
        t->fnGroup = d->fireStarts[i].fnGroup;
        t->mode = d->fireStarts[i].mode;
        t->cfg = d->fireStarts[i].cfg;
    }
    for (int i = 0; i < d->nFireKills &&
         p->semFireKillsN < SH1_DMS_SEM_FIREKILLS; i++) {
        Sh1DmsSemFireKill *t = &p->semFireKills[p->semFireKillsN++];
        t->step = d->fireKills[i].step;
        t->fnGroup = d->fireKills[i].fnGroup;
    }
    /* W215 (glassvis): the cutscene glass break rows (k_semCGlassBreaks —
     * the compiled twin of the embed's glassBreaks[]) */
    for (int i = 0; i < d->nGlassBreaks &&
         p->semGlassBreaksN < SH1_DMS_SEM_GLASSBREAKS; i++) {
        Sh1DmsSemGlassBreak *t = &p->semGlassBreaks[p->semGlassBreaksN++];
        memset(t, 0, sizeof(*t));
        t->step = d->glassBreaks[i].step;
        t->fnGroup = d->glassBreaks[i].fnGroup;
        t->overlay = d->glassBreaks[i].overlay;
        t->breakIdx = d->glassBreaks[i].breakIdx;
        t->slot = d->glassBreaks[i].slot;
        t->oxQ12 = d->glassBreaks[i].oxQ12;
        t->oyQ12 = d->glassBreaks[i].oyQ12;
        t->ozQ12 = d->glassBreaks[i].ozQ12;
        t->nxQ12 = d->glassBreaks[i].nxQ12;
        t->nyQ12 = d->glassBreaks[i].nyQ12;
        t->nzQ12 = d->glassBreaks[i].nzQ12;
        t->forceQ12 = d->glassBreaks[i].forceQ12;
        t->sizeQ12 = d->glassBreaks[i].sizeQ12;
        t->halfWQ12 = d->glassBreaks[i].halfWQ12;
        t->halfHQ12 = d->glassBreaks[i].halfHQ12;
        t->gridQ12 = d->glassBreaks[i].gridQ12;
    }
    /* W199 (the UFO spawn audit): the per-frame saucer rows (the
     * compiled k_semCUfoSpawns twin of the embed's ufoSpawns[]) */
    for (int i = 0; i < d->nUfoSpawns &&
         p->semUfoSpawnsN < SH1_DMS_SEM_UFOSPAWNS; i++) {
        Sh1DmsSemUfoSpawn *t = &p->semUfoSpawns[p->semUfoSpawnsN++];
        t->step = d->ufoSpawns[i].step;
        t->fnGroup = d->ufoSpawns[i].fnGroup;
        t->sizeQ12 = d->ufoSpawns[i].sizeQ12;
        t->jitterQ12 = d->ufoSpawns[i].jitterQ12;
        t->flags = d->ufoSpawns[i].flags;
        t->emitters = d->ufoSpawns[i].emitters;
        t->tail = d->ufoSpawns[i].tail;
    }
    /* W201 (hum): the saucer-hum envelope rows (the compiled k_semCHumLoops
     * twin of the embed's humLoops[] — the embed-first fallback) */
    for (int i = 0; i < d->nHumLoops &&
         p->semHumLoopsN < SH1_DMS_SEM_HUMLOOPS; i++) {
        Sh1DmsSemHumLoop *t = &p->semHumLoops[p->semHumLoopsN++];
        t->step = d->humLoops[i].step;
        t->fnGroup = d->humLoops[i].fnGroup;
        t->sfxId = d->humLoops[i].sfxId;
        t->initAtt = d->humLoops[i].initAtt;
        t->rampUpRateQ12 = d->humLoops[i].rampUpRateQ12;
        t->rampUpCapQ12 = d->humLoops[i].rampUpCapQ12;
        t->rampDownRateQ12 = d->humLoops[i].rampDownRateQ12;
        t->fadeForm = d->humLoops[i].fadeForm;
        t->wobble = d->humLoops[i].wobble;
        t->timerPhase = d->humLoops[i].timerPhase;
        t->doubleDt = d->humLoops[i].doubleDt;
        t->keyOff = d->humLoops[i].keyOff;
    }
    /* W231 (the sfx falloff-law audit): the per-tick falloff rows (the
     * compiled k_semCSfxFalloffs twin of the embed's sfxFalloffLoops[]
     * — the embed-first fallback) */
    for (int i = 0; i < d->nSfxFalloffs &&
         p->semFalloffLoopsN < SH1_DMS_SEM_FALLOFFS; i++) {
        Sh1DmsSemSfxFalloff *t =
            &p->semFalloffLoops[p->semFalloffLoopsN++];
        t->step = d->sfxFalloffs[i].step;
        t->fnGroup = d->sfxFalloffs[i].fnGroup;
        t->sfxId = d->sfxFalloffs[i].sfxId;
        t->volQ8 = d->sfxFalloffs[i].volQ8;
        t->falloffQ12 = d->sfxFalloffs[i].falloffQ12;
        t->pitch = d->sfxFalloffs[i].pitch;
        t->posSource = d->sfxFalloffs[i].posSource;
        t->npcSlot = d->sfxFalloffs[i].npcSlot;
        t->timerGuardQ12 = d->sfxFalloffs[i].timerGuardQ12;
        t->timerGuardOp = d->sfxFalloffs[i].timerGuardOp;
    }
    /* W206 (lightcon): the lightsets pose rows (k_semCLightSets/
     * k_semCLightOrbitParams/k_semCLightOrbits — the compiled twins of
     * the embed's lightSets[]/lightOrbitParams[]/lightOrbits[]) */
    for (int i = 0; i < d->nLightSets &&
         p->semLightSetsN < SH1_DMS_SEM_LIGHTSETS; i++) {
        Sh1DmsSemLightSet *t = &p->semLightSets[p->semLightSetsN++];
        t->step = d->lightSets[i].step;
        t->fnGroup = d->lightSets[i].fnGroup;
        for (int e = 0; e < 3; e++) {
            t->posQ12[e] = d->lightSets[i].posQ12[e];
            t->rotQ12[e] = d->lightSets[i].rotQ12[e];
        }
        t->hasRot = d->lightSets[i].hasRot;
    }
    for (int i = 0; i < d->nLightOrbitParams &&
         p->semLightOrbitParamsN < SH1_DMS_SEM_LIGHTORBITPARAMS; i++) {
        Sh1DmsSemLightOrbitParam *t =
            &p->semLightOrbitParams[p->semLightOrbitParamsN++];
        t->step = d->lightOrbitParams[i].step;
        t->fnGroup = d->lightOrbitParams[i].fnGroup;
        t->var = d->lightOrbitParams[i].var;
        t->valueQ12 = d->lightOrbitParams[i].value;
    }
    for (int i = 0; i < d->nLightOrbits &&
         p->semLightOrbitsN < SH1_DMS_SEM_LIGHTORBITS; i++) {
        Sh1DmsSemLightOrbit *t =
            &p->semLightOrbits[p->semLightOrbitsN++];
        t->fnGroup = d->lightOrbits[i].fnGroup;
        t->stepLo = d->lightOrbits[i].stepLo;
        t->stepHi = d->lightOrbits[i].stepHi;
        t->phaseQ12 = d->lightOrbits[i].phaseQ12;
        t->radiusQ12 = d->lightOrbits[i].radiusQ12;
        t->cxQ12 = d->lightOrbits[i].cxQ12;
        t->cyQ12 = d->lightOrbits[i].cyQ12;
        t->czQ12 = d->lightOrbits[i].czQ12;
        t->rotXQ12 = d->lightOrbits[i].rotXQ12;
        t->rotYOffQ12 = d->lightOrbits[i].rotYOffQ12;
        t->rotZQ12 = d->lightOrbits[i].rotZQ12;
    }
    /* W181 (blood audit): the cutscene blood rows (k_semCBloodSplashes/
     * k_semCBloodPools/k_semCBloodClears — the compiled twins of the
     * embed's bloodSplashes[]/bloodPools[]/bloodClears[]) */
    for (int i = 0; i < d->nBloodSplashes &&
         p->semBloodSplashN < SH1_DMS_SEM_BLOODSPLASHES; i++) {
        Sh1DmsSemBloodSplash *t =
            &p->semBloodSplash[p->semBloodSplashN++];
        memset(t, 0, sizeof(*t));
        t->step = d->bloodSplashes[i].step;
        t->fnGroup = d->bloodSplashes[i].fnGroup;
        t->size = d->bloodSplashes[i].size;
        t->type = d->bloodSplashes[i].type;
        t->posMode = d->bloodSplashes[i].posMode;
        t->repeat = d->bloodSplashes[i].repeat;
        snprintf(t->dmsChara, sizeof(t->dmsChara), "%s",
                 d->bloodSplashes[i].dmsChara);
        t->offXQ12 = d->bloodSplashes[i].offXQ12;
        t->offYQ12 = d->bloodSplashes[i].offYQ12;
        t->offZQ12 = d->bloodSplashes[i].offZQ12;
        t->winLoQ12 = d->bloodSplashes[i].winLoQ12;
        t->winHiQ12 = d->bloodSplashes[i].winHiQ12;
        t->intervalQ12 = d->bloodSplashes[i].intervalQ12;
    }
    for (int i = 0; i < d->nBloodPools &&
         p->semBloodPoolsN < SH1_DMS_SEM_BLOODPOOLS; i++) {
        Sh1DmsSemBloodPool *t = &p->semBloodPools[p->semBloodPoolsN++];
        t->step = d->bloodPools[i].step;
        t->fnGroup = d->bloodPools[i].fnGroup;
        t->radius = d->bloodPools[i].radius;
        t->colorArg = d->bloodPools[i].colorArg;
        t->growthArg = d->bloodPools[i].growthArg;
        t->xQ12 = d->bloodPools[i].xQ12;
        t->yQ12 = d->bloodPools[i].yQ12;
        t->zQ12 = d->bloodPools[i].zQ12;
    }
    for (int i = 0; i < d->nBloodClears &&
         p->semBloodClearsN < SH1_DMS_SEM_BLOODCLEARS; i++) {
        Sh1DmsSemBloodClear *t =
            &p->semBloodClears[p->semBloodClearsN++];
        t->step = d->bloodClears[i].step;
        t->fnGroup = d->bloodClears[i].fnGroup;
        t->filtered = d->bloodClears[i].filtered;
    }
    /* W197 (vfxwire): the smoke stage rows (k_semCSmokeStages — the
     * compiled twins of the embed's smokeStages[]) */
    for (int i = 0; i < d->nSmokeStages &&
         p->semSmokeStagesN < SH1_DMS_SEM_SMOKESTAGES; i++) {
        Sh1DmsSemSmokeStage *t =
            &p->semSmokeStages[p->semSmokeStagesN++];
        memset(t, 0, sizeof(*t));
        t->step = d->smokeStages[i].step;
        t->fnGroup = d->smokeStages[i].fnGroup;
        t->stage = d->smokeStages[i].stage;
        t->repeat = d->smokeStages[i].repeat;
        snprintf(t->dmsChara, sizeof(t->dmsChara), "%s",
                 d->smokeStages[i].dmsChara);
        t->offXQ12 = d->smokeStages[i].offXQ12;
        t->offYQ12 = d->smokeStages[i].offYQ12;
        t->offZQ12 = d->smokeStages[i].offZQ12;
    }
    /* W207 (ENDSNOW): the cutscene weather rows (k_semCWeathers — the
     * compiled twins of the embed's weathers[]) */
    for (int i = 0; i < d->nWeathers &&
         p->semWeathersN < SH1_DMS_SEM_WEATHERS; i++) {
        Sh1DmsSemWeather *t = &p->semWeathers[p->semWeathersN++];
        memset(t, 0, sizeof(*t));
        t->step = d->weathers[i].step;
        t->fnGroup = d->weathers[i].fnGroup;
        t->form = d->weathers[i].form;
        t->arg0 = d->weathers[i].arg0;
        t->arg1 = d->weathers[i].arg1;
        t->stepGe = d->weathers[i].stepGe;
        t->repeat = d->weathers[i].repeat;
        snprintf(t->overlay, sizeof(t->overlay), "%s",
                 d->weathers[i].overlay);
    }
    /* W148: THE timer_C6 RAMP ROWS — the SubCharacter fade factor the
     * chara draw consumes (WorldGfx_CharaDraw's `timer` arg, draw.c:
     * 1250-1292; LAST5 fn1 case 6's NPC4 grow 0.25/s cap 1.0 = the
     * god's birth fade-to-black, map7_s03_3.c:7147-7150) */
    for (int i = 0; i < d->nTimerC6s &&
         p->semTimerC6N < SH1_DMS_SEM_TIMERS; i++) {
        Sh1DmsSemTimerC6 *t = &p->semTimerC6[p->semTimerC6N++];
        t->step = d->timerC6s[i].step;
        t->fnGroup = d->timerC6s[i].fnGroup;
        t->npc = d->timerC6s[i].npc;
        t->op = d->timerC6s[i].op;
        t->rateQ12 = d->timerC6s[i].rateQ12;
        t->valueQ12 = d->timerC6s[i].valueQ12;
        t->capQ12 = d->timerC6s[i].capQ12;
        t->floorQ12 = d->timerC6s[i].floorQ12;
        t->firesStepReset = d->timerC6s[i].firesStepReset;
    }
    sh1_dms_sem_load_cams(p, d);
    /* the step bound + the slot seeding — the embed loader's own laws */
    {
        int *mx = p->semMaxStep;
        for (int i = 0; i < p->semMsgsN; i++)
            if (FGOK(p->semMsgs[i].fnGroup) && mx[p->semMsgs[i].fnGroup] < p->semMsgs[i].step)
                mx[p->semMsgs[i].fnGroup] = p->semMsgs[i].step;
        for (int i = 0; i < p->semStatesN; i++)
            if (FGOK(p->semStates[i].fnGroup) && mx[p->semStates[i].fnGroup] < p->semStates[i].step)
                mx[p->semStates[i].fnGroup] = p->semStates[i].step;
        for (int i = 0; i < p->semSpawnsN; i++)
            if (FGOK(p->semSpawns[i].fnGroup) && mx[p->semSpawns[i].fnGroup] < p->semSpawns[i].step)
                mx[p->semSpawns[i].fnGroup] = p->semSpawns[i].step;
        for (int i = 0; i < p->semWaitsN; i++)
            if (FGOK(p->semWaits[i].fnGroup) && mx[p->semWaits[i].fnGroup] < p->semWaits[i].step)
                mx[p->semWaits[i].fnGroup] = p->semWaits[i].step;
        for (int i = 0; i < p->semSfxN; i++)
            if (FGOK(p->semSfx[i].fnGroup) && mx[p->semSfx[i].fnGroup] < p->semSfx[i].step)
                mx[p->semSfx[i].fnGroup] = p->semSfx[i].step;
        for (int i = 0; i < p->semTimersN; i++)
            if (FGOK(p->semTimers[i].fnGroup) && mx[p->semTimers[i].fnGroup] < p->semTimers[i].step)
                mx[p->semTimers[i].fnGroup] = p->semTimers[i].step;
        for (int i = 0; i < p->semFadesN; i++)
            if (FGOK(p->semFades[i].fnGroup) && mx[p->semFades[i].fnGroup] < p->semFades[i].step)
                mx[p->semFades[i].fnGroup] = p->semFades[i].step;
        for (int i = 0; i < p->semStepIncN; i++)
            if (FGOK(p->semStepInc[i].fnGroup) && mx[p->semStepInc[i].fnGroup] < p->semStepInc[i].step)
                mx[p->semStepInc[i].fnGroup] = p->semStepInc[i].step;
        for (int i = 0; i < p->semFallsN; i++)
            if (FGOK(p->semFalls[i].fnGroup) && mx[p->semFalls[i].fnGroup] < p->semFalls[i].step)
                mx[p->semFalls[i].fnGroup] = p->semFalls[i].step;
        for (int i = 0; i < p->semJumpsN; i++) {
            if (FGOK(p->semJumps[i].fnGroup) && mx[p->semJumps[i].fnGroup] < p->semJumps[i].step)
                mx[p->semJumps[i].fnGroup] = p->semJumps[i].step;
            if (FGOK(p->semJumps[i].fnGroup) && mx[p->semJumps[i].fnGroup] < p->semJumps[i].target)
                mx[p->semJumps[i].fnGroup] = p->semJumps[i].target;
        }
        /* W135-A1: the skip-gate targets extend the bound the same way
         * (the gate's target is the engine's own case number — the
         * walk must dispatch it, never terminal-check past it) */
        for (int i = 0; i < p->semSkipGatesN; i++)
            if (FGOK(p->semSkipGates[i].fnGroup) && p->semSkipGates[i].target > mx[p->semSkipGates[i].fnGroup])
                mx[p->semSkipGates[i].fnGroup] = p->semSkipGates[i].target;
        for (int i = 0; i < p->semAGatesN; i++)
            if (FGOK(p->semAGates[i].fnGroup) && mx[p->semAGates[i].fnGroup] < p->semAGates[i].step)
                mx[p->semAGates[i].fnGroup] = p->semAGates[i].step;
        for (int i = 0; i < p->semAwaitsN; i++)
            if (FGOK(p->semAwaits[i].fnGroup) && mx[p->semAwaits[i].fnGroup] < p->semAwaits[i].step)
                mx[p->semAwaits[i].fnGroup] = p->semAwaits[i].step;
        for (int i = 0; i < p->semTimerSetsN; i++)
            if (FGOK(p->semTimerSets[i].fnGroup) && mx[p->semTimerSets[i].fnGroup] < p->semTimerSets[i].step)
                mx[p->semTimerSets[i].fnGroup] = p->semTimerSets[i].step;
        /* W187-BGM: the AUDIO ROW families bound the walk here too (the
         * compiled loader's own copy of the embed loader's law — the
         * crossfade/newSong rows W135-A6, the sticky song-change rows
         * W181, the rumble/vibPlay windows). The compiled tables' falls
         * markers already bound UFO5's group 2 to 2, so the compiled
         * (loose-file) path never lost the row — but the bound must not
         * depend on the falls family alone: a future driver whose only
         * case-1 evidence is a Bgm_* call would walk straight past it.
         * The -1 sentinel never bounds (mx >= 0). */
        for (int i = 0; i < p->semCrossN; i++)
            if (FGOK(p->semCross[i].fnGroup) &&
                mx[p->semCross[i].fnGroup] < p->semCross[i].step)
                mx[p->semCross[i].fnGroup] = p->semCross[i].step;
        for (int i = 0; i < p->semSongChangeN; i++)
            if (FGOK(p->semSongChange[i].fnGroup) &&
                mx[p->semSongChange[i].fnGroup] < p->semSongChange[i].step)
                mx[p->semSongChange[i].fnGroup] = p->semSongChange[i].step;
        for (int i = 0; i < p->semRumbleN; i++)
            if (FGOK(p->semRumble[i].fnGroup) &&
                mx[p->semRumble[i].fnGroup] < p->semRumble[i].lo)
                mx[p->semRumble[i].fnGroup] = p->semRumble[i].lo;
        for (int i = 0; i < p->semVibPlayN; i++)
            if (FGOK(p->semVibPlays[i].fnGroup) &&
                mx[p->semVibPlays[i].fnGroup] < p->semVibPlays[i].step)
                mx[p->semVibPlays[i].fnGroup] = p->semVibPlays[i].step;
        /* W179: the fire rows bound the walk the same way */
        for (int i = 0; i < p->semFireStartsN; i++)
            if (FGOK(p->semFireStarts[i].fnGroup) &&
                mx[p->semFireStarts[i].fnGroup] < p->semFireStarts[i].step)
                mx[p->semFireStarts[i].fnGroup] = p->semFireStarts[i].step;
        for (int i = 0; i < p->semFireKillsN; i++)
            if (FGOK(p->semFireKills[i].fnGroup) &&
                mx[p->semFireKills[i].fnGroup] < p->semFireKills[i].step)
                mx[p->semFireKills[i].fnGroup] = p->semFireKills[i].step;

        /* W215 (glassvis): the glass break rows bound the walk the same
         * way (CAFE2's steps 15/17 — the driver's own case numbers) */
        for (int i = 0; i < p->semGlassBreaksN; i++)
            if (FGOK(p->semGlassBreaks[i].fnGroup) &&
                mx[p->semGlassBreaks[i].fnGroup] < p->semGlassBreaks[i].step)
                mx[p->semGlassBreaks[i].fnGroup] = p->semGlassBreaks[i].step;

        /* W197: the smoke rows bound the walk the same way */
        for (int i = 0; i < p->semSmokeStagesN; i++)
            if (FGOK(p->semSmokeStages[i].fnGroup) &&
                mx[p->semSmokeStages[i].fnGroup] < p->semSmokeStages[i].step)
                mx[p->semSmokeStages[i].fnGroup] = p->semSmokeStages[i].step;

        /* W207 (ENDSNOW): the weather rows bound the walk the same way
         * (the ENDAA/ENDBA window rows sit at steps 31/8 — a driver whose
         * ONLY high-step evidence is the weather pair must still walk
         * into the window, not END at the last timer cap) */
        for (int i = 0; i < p->semWeathersN; i++)
            if (FGOK(p->semWeathers[i].fnGroup) &&
                mx[p->semWeathers[i].fnGroup] < p->semWeathers[i].step)
                mx[p->semWeathers[i].fnGroup] = p->semWeathers[i].step;

        /* W199: the saucer rows bound the walk the same way */
        for (int i = 0; i < p->semUfoSpawnsN; i++)
            if (FGOK(p->semUfoSpawns[i].fnGroup) &&
                mx[p->semUfoSpawns[i].fnGroup] < p->semUfoSpawns[i].step)
                mx[p->semUfoSpawns[i].fnGroup] = p->semUfoSpawns[i].step;

        for (int i = 0; i < p->semStepResetN; i++)
            if (FGOK(p->semStepReset[i].fnGroup) && mx[p->semStepReset[i].fnGroup] < p->semStepReset[i].step)
                mx[p->semStepReset[i].fnGroup] = p->semStepReset[i].step;
        if (p->semStepResetN == 0) {
            for (int g = 0; g + 1 < SH1_DMS_SEM_FNS; g++)
                if (!mx[g + 1]) mx[g + 1] = mx[g];
        }
        /* W170: the spawn-filled slot range. Chara_Spawn (spawn.c:35-101)
         * allocates the FIRST free slot (model.charaId == Chara_None) —
         * the driver's own kind-0 spawns fill slots 0..N-1 in order.
         * The dmsReads (Dms_CharacterTransformGet, map7_s02_2.c:2241-
         * 2242) only read a TRANSFORM track into a slot and NEVER occupy
         * it — the track name is NOT the slot's physical chara. So a
         * dmsRead targeting a spawn-filled slot must not seed it (the
         * seed would pre-occupy the slot, mis-attributing every
         * SetState — see the JSON loader's W170 note). */
        int nSpawnFreeC = 0;
        for (int e = 0; e < p->semSpawnsN; e++)
            if (p->semSpawns[e].kind == 0) nSpawnFreeC++;
        for (int i = 0; i < p->semDmsReadsN; i++) {
            const Sh1DmsSemDmsRead *r = &p->semDmsReads[i];
            if (r->npc < 0 || r->npc >= SH1_DMS_SEM_SLOTS) continue;
            if (r->npc < nSpawnFreeC) continue;  /* the spawn fills it */
            if (p->semSlotSeeded[r->npc]) continue;
            const char *chara = sh1_anm_dms_chara_name(r->name);
            if (!chara) continue;
            int driverSpawned = 0;
            for (int e = 0; e < p->semSpawnsN && !driverSpawned; e++)
                if (p->semSpawns[e].kind == 0) {
                    const char *sc = p->semSpawns[e].chara;
                    if (!strncmp(sc, "Chara_", 6) && !strcmp(sc + 6, chara))
                        driverSpawned = 1;
                }
            if (driverSpawned) continue;
            snprintf(p->semSlots[r->npc], sizeof(p->semSlots[0]), "%s",
                     chara);
            p->semSlotSeeded[r->npc] = 1;
        }
    }
    if (p->semMsgsN > 0 || p->semTimersN > 0 || p->semStatesN > 0)
        LOG_INFO("[cutscene] driver SEMANTICS armed from the COMPILED tables "
               "(%s: %d msg, %d state, %d timer, %d END row(s), %d fn "
               "group(s), %d skip gate(s) — the W134-W2a source%s)\n",
               d->name, p->semMsgsN,
               p->semStatesN, p->semTimersN, p->semStepResetN,
               p->semFnGroups, p->semSkipGatesN,
               p->semChain ? "; the CHAIN walks below" :
               " (the no-embed fallback)");
}

/* W135-A1 (the W136-T4 retirement to the embed-less fallback): the
 * skip-gate patch — the W136-T4 embed now carries skipGates[] itself
 * (the GLB-alone law), so this serves ONLY the boots whose embed does
 * NOT carry them (an old/pre-W136 embed, an embed-less GLB, a loose
 * file). The guard: semSkipGatesN > 0 = the embed ALREADY armed its
 * own rows — no double load (the patch stands down). */
static void sh1_dms_sem_load_skipgates(Sh1DmsPlayer *p,
                                       const Sh1SemCDriver *d) {
    if (!d || p->semSkipGatesN > 0)
        return;   /* the embed's own rows own the gates — nothing to do */
    for (int i = 0; i < d->nSkipGates &&
         p->semSkipGatesN < SH1_DMS_SEM_SKIPGATES; i++) {
        Sh1DmsSemSkipGate *g = &p->semSkipGates[p->semSkipGatesN++];
        g->fnGroup = d->skipGates[i].fnGroup;
        g->stepLo = d->skipGates[i].stepLo;
        g->stepHi = d->skipGates[i].stepHi;
        g->target = d->skipGates[i].target;
        g->loStrict = d->skipGates[i].loStrict;
        g->hiStrict = d->skipGates[i].hiStrict;
        g->kind = d->skipGates[i].kind;
        g->exclA = d->skipGates[i].exclA;
        g->exclB = d->skipGates[i].exclB;
        g->xaStop = d->skipGates[i].xaStop;
    }
}

/* W180 (C1-F2): THE SPLIT-TIMER PATCH — an old-vintage room-GLB embed
 * carries timerSteps: 0 for CHRC/HP1F03 (the extractor's split-
 * statement family postdates the corpus build), so the compiled rows
 * patch the armed player (the skipgates/cams/gate patch class: the
 * embed-first law holds — only the families the OLD embed predates
 * patch in). The paired timerSets the stale embed still carries (the
 * gate form's trailing floor writes, CHRC case 19 = Q12(142) /
 * case 22 = Q12(166), map2_s01_2.c:353/:390) are NEUTRALIZED with the
 * row's load: the timer row's own clamp-up owns the floor, and leaving
 * the entry write would advance the timer on the clamp-up tick itself
 * — one tick ahead of the engine (Event_CutsceneTimerAdvance.h:21-24:
 * the clamp-up tick does NOT advance). */
static void sh1_dms_sem_load_timers(Sh1DmsPlayer *p,
                                    const Sh1SemCDriver *d) {
    if (!d) return;
    for (int i = 0; i < d->nTimers; i++) {
        const Sh1SemCTimer *t = &d->timers[i];
        int dup = 0;
        for (int e = 0; e < p->semTimersN && !dup; e++)
            if (p->semTimers[e].fnGroup == t->fnGroup &&
                p->semTimers[e].step == t->step &&
                p->semTimers[e].fromQ12 == t->fromQ12 &&
                p->semTimers[e].rateQ12 == t->rateQ12 &&
                p->semTimers[e].capQ12 == t->capQ12) dup = 1;
        if (dup || p->semTimersN >= SH1_DMS_SEM_TIMERS) continue;
        Sh1DmsSemTimer *tt = &p->semTimers[p->semTimersN++];
        tt->step = t->step; tt->fnGroup = t->fnGroup;
        tt->fromQ12 = t->fromQ12; tt->rateQ12 = t->rateQ12;
        tt->capQ12 = t->capQ12;
        tt->clamp = t->clamp; tt->autoAdv = t->autoAdv;
        tt->handMin = t->handMin;
        tt->floorQ12 = t->floorQ12;
        if (t->fromQ12 > 0) {
            for (int e = 0; e < p->semTimerSetsN; e++) {
                if (p->semTimerSets[e].fnGroup == t->fnGroup &&
                    p->semTimerSets[e].step == t->step &&
                    p->semTimerSets[e].valueQ12 == t->fromQ12) {
                    p->semTimerSets[e] = p->semTimerSets[--p->semTimerSetsN];
                    break;
                }
            }
        }
        /* the PAIRED stepInc: the guarded `SysWork_StateStepIncrement(0)`
         * inside the cap-if (CHRC case 25; HP1F03 cases 4/7/25/27) — the
         * new extractor folds it into the row's autoAdvance and drops
         * the marker; the stale embed still carries it, and the walk's
         * stepInc fire ignores guards — it would advance on the ENTRY
         * tick, hours ahead of the cap. Dropped iff the compiled table
         * itself carries no stepInc at the step (the extractor's own
         * verdict that the row's autoAdvance owns the advance). */
        if (t->autoAdv) {
            int own = 0;
            for (int k = 0; k < d->nStepInc; k++)
                if (d->stepInc[k].fnGroup == t->fnGroup &&
                    d->stepInc[k].step == t->step) own = 1;
            if (!own) {
                for (int e = 0; e < p->semStepIncN; e++) {
                    if (p->semStepInc[e].fnGroup == t->fnGroup &&
                        p->semStepInc[e].step == t->step) {
                        p->semStepInc[e] =
                            p->semStepInc[--p->semStepIncN];
                        break;
                    }
                }
            }
        }
    }
    /* W217-F2: the standalone MAX lifts */
    for (int i = 0; i < d->nTimerMaxes &&
             p->semTimerMaxesN < SH1_DMS_SEM_TIMER_MAXES; i++) {
        const Sh1SemCTimerMax *tm = &d->timerMaxes[i];
        Sh1DmsSemTimerMax *tt = &p->semTimerMaxes[p->semTimerMaxesN++];
        tt->step = tm->step; tt->fnGroup = tm->fnGroup;
        tt->floorQ12 = tm->floorQ12;
    }
}

/* W187: the same patch class for the ANIM-TIMER rows — every published
 * embed predates the family (KITCHEN1's own clock, map7_s02_2.c:1489),
 * so the compiled rows back-fill the boot or the hero's anim never
 * drives the cutscene clock. */
static void sh1_dms_sem_load_animtimers(Sh1DmsPlayer *p,
                                        const Sh1SemCDriver *d) {
    if (!d || p->semAnimTimersN > 0)
        return;   /* the embed's own rows own the clock — nothing to do */
    for (int i = 0; i < d->nAnimTimers &&
                    p->semAnimTimersN < SH1_DMS_SEM_STEPS; i++) {
        const Sh1SemCAnimTimer *t = &d->animTimers[i];
        Sh1DmsSemAnimTimer *tt = &p->semAnimTimers[p->semAnimTimersN++];
        tt->step = t->step; tt->fnGroup = t->fnGroup;
        tt->activeGate = t->activeGate; tt->capQ12 = t->capQ12;
        tt->clampToEnd = t->clampToEnd; tt->sfxId = t->sfxId;
    }
}

/* W207 (ENDSNOW): the same patch class for the WEATHER rows — every
 * embed made before W207 carries no weathers[] (the family is new:
 * the END family's pre-switch EnvironmentSet/SystemUpdate pair +
 * RSU's recipe switches), and the compiled rows must back-fill them
 * or the endings' weather never wires (the published corpus GLBs all
 * predate the family). The rows also re-bind the walk's step bound —
 * the patch runs AFTER the embed loader's own mx pass, and a driver
 * whose ONLY high-step evidence is the weather pair must still walk
 * into the window (the W199 saucer-row precedent). */
static void sh1_dms_sem_load_weathers(Sh1DmsPlayer *p,
                                      const Sh1SemCDriver *d) {
    if (!d || p->semWeathersN > 0)
        return;   /* the embed's own rows own the fire — nothing to do */
    for (int i = 0; i < d->nWeathers &&
                    p->semWeathersN < SH1_DMS_SEM_WEATHERS; i++) {
        Sh1DmsSemWeather *t = &p->semWeathers[p->semWeathersN++];
        memset(t, 0, sizeof(*t));
        t->step = d->weathers[i].step;
        t->fnGroup = d->weathers[i].fnGroup;
        t->form = d->weathers[i].form;
        t->arg0 = d->weathers[i].arg0;
        t->arg1 = d->weathers[i].arg1;
        t->stepGe = d->weathers[i].stepGe;
        t->repeat = d->weathers[i].repeat;
        snprintf(t->overlay, sizeof(t->overlay), "%s",
                 d->weathers[i].overlay);
        if (FGOK(t->fnGroup) && t->step > p->semMaxStep[t->fnGroup])
            p->semMaxStep[t->fnGroup] = t->step;
    }
}

/* W215 (glassvis): the same patch class for the GLASS BREAK rows —
 * every embed made before W215 carries no glassBreaks[] (the family is
 * new: CAFE2's two cafe windows), and the compiled rows must back-fill
 * them or the walk never fires the break (the published corpus GLBs
 * all predate the family; the W207 weathers precedent). The rows also
 * re-bind the walk's step bound — CAFE2's steps 15/17. */
static void sh1_dms_sem_load_glassbreaks(Sh1DmsPlayer *p,
                                         const Sh1SemCDriver *d) {
    if (!d || p->semGlassBreaksN > 0)
        return;   /* the embed's own rows own the breaks — nothing to do */
    for (int i = 0; i < d->nGlassBreaks &&
                    p->semGlassBreaksN < SH1_DMS_SEM_GLASSBREAKS; i++) {
        Sh1DmsSemGlassBreak *t = &p->semGlassBreaks[p->semGlassBreaksN++];
        memset(t, 0, sizeof(*t));
        t->step = d->glassBreaks[i].step;
        t->fnGroup = d->glassBreaks[i].fnGroup;
        t->overlay = d->glassBreaks[i].overlay;
        t->breakIdx = d->glassBreaks[i].breakIdx;
        t->slot = d->glassBreaks[i].slot;
        t->oxQ12 = d->glassBreaks[i].oxQ12;
        t->oyQ12 = d->glassBreaks[i].oyQ12;
        t->ozQ12 = d->glassBreaks[i].ozQ12;
        t->nxQ12 = d->glassBreaks[i].nxQ12;
        t->nyQ12 = d->glassBreaks[i].nyQ12;
        t->nzQ12 = d->glassBreaks[i].nzQ12;
        t->forceQ12 = d->glassBreaks[i].forceQ12;
        t->sizeQ12 = d->glassBreaks[i].sizeQ12;
        t->halfWQ12 = d->glassBreaks[i].halfWQ12;
        t->halfHQ12 = d->glassBreaks[i].halfHQ12;
        t->gridQ12 = d->glassBreaks[i].gridQ12;
        if (FGOK(t->fnGroup) && t->step > p->semMaxStep[t->fnGroup])
            p->semMaxStep[t->fnGroup] = t->step;
    }
}

/* W181 (S3/BGM): the same patch for the STICKY SONG-CHANGE rows — an
 * embed made before W181 carries no songChanges[] (the family is new:
 * NURSE1's two case-0 sites), and the compiled rows must back-fill it
 * or the post-cutscene map's keep-track law never arms. The fire is
 * behavioral (the cutscene END's room restore consults the latch),
 * hence the patch here and not the rumble/vib data-only classes. */
static void sh1_dms_sem_load_songchanges(Sh1DmsPlayer *p,
                                          const Sh1SemCDriver *d) {
    if (!d || p->semSongChangeN > 0)
        return;   /* the embed's own rows own the latch — nothing to do */
    for (int i = 0; i < d->nSongChange &&
         p->semSongChangeN < SH1_DMS_SEM_STEPS; i++) {
        Sh1DmsSemSongChange *r = &p->semSongChange[p->semSongChangeN++];
        r->step = d->songChange[i].step;
        r->fnGroup = d->songChange[i].fnGroup;
        snprintf(r->track, sizeof(r->track), "%s",
                 d->songChange[i].track);
    }
}

/* W134-W2a/1: THE DMS CONTAINER RE-ARM — the dmsLoads row's Fs_Queue-
 * StartRead(FILE_ANIM_*_DMS, buf). W137: the read fills `buf` only. When
 * that is the buffer being sampled the file is replaced in place
 * (map6_s04_2.c:3018/:3034 AMUSE2->AMUSE2B, both FS_BUFFER_14); otherwise
 * it is a preload and the current file keeps playing until a D_800F4806
 * write selects the other one (map7_s03_3.c:6084/:6089, :6533, :6899/
 * :6903, :7179, :7289, :7690). The file comes through the
 * SAME loader the boot uses (the room GLB's embed FIRST — the label
 * carries the room half of the W114-R2 law — then the loose file beside
 * the current container's own directory). The scratch-first form (the
 * B1-F1 law) keeps the CURRENT container on a refusal (the loud reject,
 * the walk continues on the old data). 1 = re-armed, 0 = refused. */
static int sh1_dms_container_rearm(Sh1DmsPlayer *p, const char *stem,
                                   int buf) {
    char base[64];
    dms_base_name(p->dms.path, base, sizeof(base));
    if (!strcmp(base, stem)) {
        p->semDmsBuf = buf;
        LOG_INFO("[cutscene] Fs_QueueStartRead(FILE_ANIM_%s_DMS) — the "
               "container already armed (%s) — no re-read\n", stem,
               p->dms.path);
        return 1;
    }
    Sh1Dms dtmp;
    memset(&dtmp, 0, sizeof(dtmp));
    if (!sh1_dms_load(&dtmp, stem)) {
        /* the loose-file fallback beside the CURRENT container's dir (the
         * armed path's own directory — the rip's ANIM folder layout) */
        char path[600], dir[512];
        snprintf(dir, sizeof(dir), "%s", p->dms.path);
        char *slash = strrchr(dir, '/');
#ifdef _WIN32
        { char *bs = strrchr(dir, '\\');
          if (bs && (!slash || bs > slash)) slash = bs; }
#endif
        if (slash) *slash = 0; else snprintf(dir, sizeof(dir), ".");
        snprintf(path, sizeof(path), "%s/%s.DMS", dir, stem);
        if (!sh1_dms_load(&dtmp, path)) {
            LOG_WARN("[cutscene] dmsLoads row: %s.DMS not loadable "
                    "(the room GLB embed, then %s) — the container keeps "
                    "%s (reject-not-crash)\n", stem, path, base);
            return 0;
        }
    }
    if (buf != p->semDmsBuf) {
        sh1_dms_free(&p->semDmsIdle);
        p->semDmsIdle = dtmp;
        p->semDmsIdleBuf = buf;
        LOG_INFO("[cutscene] Fs_QueueStartRead(FILE_ANIM_%s_DMS, FS_BUFFER_%d) "
               "— the other buffer; %s keeps playing\n", stem, buf, base);
        return 1;
    }
    sh1_dms_free(&p->dms);
    p->dms = dtmp;
    sh1_chara_bind_dms(&p->dms);   /* the new roster's pair re-bind (the
                                    * live instances re-pair to the new
                                    * file's chara records) */
    snprintf(p->semSegDms, sizeof(p->semSegDms), "%s", stem);
    LOG_INFO("[cutscene] DMS container re-armed: %s -> %s (the dmsLoads row "
           "— Fs_QueueStartRead + Dms_HeaderFixOffsets, the mid-walk "
           "container swap law)\n", base, stem);
    return 1;
}

/* W137: the D_800F4806 write — which buffer Map_CutsceneObjectsUpdate
 * samples from this tick on: 0 = FS_BUFFER_20, 1 = FS_BUFFER_18 (every
 * write sits next to that buffer's own Dms_HeaderFixOffsets, e.g.
 * map7_s03_3.c:5309/:5311 and :7281/:7283). */
static void sh1_dms_container_select(Sh1DmsPlayer *p, int idx) {
    int buf = idx ? 18 : 20;
    if (p->semDmsIdle.buf && p->semDmsIdleBuf == buf) {
        Sh1Dms t = p->dms;
        p->dms = p->semDmsIdle;
        p->semDmsIdle = t;
        p->semDmsIdleBuf = p->semDmsBuf;
        sh1_chara_bind_dms(&p->dms);
        dms_base_name(p->dms.path, p->semSegDms, sizeof(p->semSegDms));
        LOG_INFO("[cutscene] D_800F4806 = %d: FS_BUFFER_%d (%s) is sampled "
               "now\n", idx, buf, p->semSegDms);
    }
    p->semDmsBuf = buf;
}

/* the A7 guard classes: 0 none; 1 the savegame TRUE branch; 2 the FALSE
 * else-branch; 3 the Sd_AudioStreamingCheck hold; 4 another guarded form.
 * The headless default replays every savegame flag FALSE — class 2 fires,
 * class 1 is the loud reject (ENDC's 449-only load never fires in the
 * no-vial Bad ending — the engine's own law, map7_s03_3.c:7177-7180). */
/* W233 (W227's blueprint): THE BRANCH-SCOPE TEST SEAM — the
 * FOGPOC_CUTSKIP convention (:12132's harness-seam family), opt-in:
 * FOGPOC_FLAG449=1 flips the A7 savegame classes — class 1 (the TRUE
 * branch) PASSES, class 2 (the FALSE else) REJECTS — so the E2E can walk
 * the Cybil-alive leg of LAST4 (func_800E62CC case 33's TRUE increment
 * -> 34 -> ... -> the step-36 SD_Call(Sfx_XaAudio657) fire + the
 * func_800D7ED0 grid clear -> case 38's EventFlag_449 ENDAA loadBranch,
 * map7_s03_3.c:6838-6907). Default unset: IDENTICAL behavior (the
 * headless flags-FALSE law above). */
static int sem_flag449_seam(void) {
    static int cached = -1;
    if (cached < 0) {
        const char *e = getenv("FOGPOC_FLAG449");
        cached = (e && *e && strcmp(e, "0") != 0) ? 1 : 0;
    }
    return cached;
}

static int sem_guard_pass(int guard) {
    switch (guard) {
    case 0: return 1;              /* unconditional */
    case 1: return sem_flag449_seam();  /* W233: the TRUE branch — the
                                         * seam flips it (default reject) */
    case 2: return !sem_flag449_seam(); /* W233: the FALSE else — the seam
                                         * rejects it (default fires) */
    case 3: return !sh1_audio_dialogue_xa_active();   /* no stream = pass */
    case 5: return 1;              /* W156-D: the counter form's
                                    * flags-FALSE default branch — the
                                    * threshold lives in the walk's
                                    * counter stage, not here */
    case 6: return 0;              /* W156-D: the counter form's flag-TRUE
                                    * branch — the headless flags-FALSE
                                    * default never fires it */
    default: return 0;             /* another guard — the loud reject */
    }
}

/* W136-T4: THE A7 ROW-FIRE HELPERS — ONE body per family, shared by the
 * embed's own rows (the owner's GLB-alone law: the room GLB is the only
 * file the player needs) and the compiled-tables fallback (the same law
 * the msgs/states fires follow — the two sources carry the same rows). */
static void sem_dmsload_fire(Sh1DmsPlayer *p, int step, const char *file,
                             int guard, int buf) {
    if (!sem_guard_pass(guard)) {
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: Fs_QueueStartRead(FILE_ANIM_%s_DMS) — "
               "the guard branch not taken (class %d, the headless "
               "flags-FALSE default) — skipped\n", step, file, guard);
        return;
    }
    sh1_dms_container_rearm(p, file, buf);
}

static void sem_spawn2_fire(Sh1DmsPlayer *p, int step, int kind, int slot,
                            const char *charaRow, const char *swapStem) {
    const char *chara = (!strncmp(charaRow, "Chara_", 6) &&
                         charaRow[6]) ? charaRow + 6 : charaRow;
    switch (kind) {
    case 0:   /* the modelLoad — func_800E9260's registration */
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: func_800E9260(%s, %d) — the "
               "modelLoad (the Chara_Load registration, "
               "spawn.c:13-19; the PoC stages the GLB at boot)\n",
               step, charaRow, slot);
        if (swapStem && swapStem[0]) {
            /* the anmSwapDuring window — the row's OWN chara's
             * *_LAST file (the four-row rewrite func_800E94C0
             * reads through, map7_s03_3.c:8055-8068): the ONE-row
             * swap exactly as the row says; the engine's 94F4
             * restore returns the TABLE but the LOADED slot
             * KEEPS the LAST bytes — the PoC's row-cell IS the
             * slot, so the row stays swapped (the slot-
             * persistence law, sh1_anm.h's own documented
             * note). */
            sh1_anm_chara_anim_file_swap(chara, swapStem);
        }
        break;
    case 1: { /* the slotSpawn — func_800E9444: the slot seeds */
        if (slot < 0 || slot >= SH1_DMS_SEM_SLOTS) {
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: func_800E9444(%s) — the "
                   "slotSpawn at a bad slot (%d) — the loud reject\n",
                   step, charaRow, slot);
            break;
        }
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: func_800E9444(%s, &NPC_CHARA(%d))"
               " — the slot spawn (bzero + model.charaId + "
               "AnimFlag_Visible, map7_s03_3.c:8078-8085)\n",
               step, charaRow, slot);
        snprintf(p->semSlots[slot], sizeof(p->semSlots[0]), "%s", chara);
        /* W135-A5: THE LIVE-INSTANCE STAGING — the engine's
         * renderer draws the slot's charaId through the REGISTERED
         * model (npc_main.c:364 WorldGfx_CharaDraw(curNpc->model.
         * charaId, ...)); the PoC's renderer walks the instance
         * list, so the spawn ALSO stages the row's live instance
         * (the incubator.c controller form: the god-birth's
         * func_800E9444(Chara_Incubator, &NPC_CHARA(4)),
         * map7_s03_3.c:6007 -> the SetState rows :6055/:6071 ->
         * the controller's INCUBATOR_ANIM_INFOS walk).  Without
         * it the slot is a NAME only: the SetState writes and
         * the *_LAST swap rebind 0 instances (the W134 tail). */
        sh1_anm_chara_slot_spawn(chara);
        /* W205: the 9444 CONTROLLER SEED — the engine's first tick after
         * the zeroed spawn dispatches the chara's OWN controller
         * (Game_NpcUpdate -> charaUpdateFuncs[charaId], npc_main.c:356),
         * whose Init writes the anim seed (incubus.c:115,
         * little_incubus.c:16 — the finale trio; incubator.c:66-69 and
         * bloody_incubator.c:127-130 write NOTHING at controlState None —
         * the no-row honest print). The walk/embed class carries the
         * chara's DEFAULT controller (header.c:149-153 — the twin never
         * swaps on a walk row: the func_800E9498 sites are only the chain
         * case-8/default no-vial bodies, map7_s03_3.c:5454/:5504). The
         * bzeroed stateStep 0 rides the -1 (stateStep-agnostic) rows. */
        sh1_anm_chara_spawn_seed(chara, chara, 0);
        break;
    }
    case 2:   /* the slotDespawn — func_800E9490 */
        if (slot < 0 || slot >= SH1_DMS_SEM_SLOTS) break;
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: func_800E9490(&NPC_CHARA(%d)) — "
               "the slot despawn (model.charaId = Chara_None)\n",
               step, slot);
        /* W159: func_800E9490 is `chara->model.charaId = Chara_None;`
         * and nothing else (map7_s03_3.c:8087-8090) — the SAME despawn
         * law as Chara_ModelCharaIdClear (spawn.c:139). The port freed
         * the name only, so the instance kept drawing. */
        if (p->semSlots[slot][0]) sh1_anm_chara_slot_despawn(p->semSlots[slot]);
        p->semSlots[slot][0] = 0;
        break;
    case 3:   /* the anmRestore — func_800E94F4 */
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: func_800E94F4 — the animFileIdx "
               "restore (the four rows back to their static files)\n",
               step);
        sh1_anm_chara_anim_file_restore();
        break;
    default:
        break;
    }
}

static void sem_dmsidx_fire(Sh1DmsPlayer *p, int step, int value) {
    if (sh1_dms_step_trace()) printf("[cutscene] step %d: D_800F4806 = %d (the live-DMS "
           "sampler selector — the shared Map_CutsceneObjectsUpdate "
           "read, map7_s03_3.c:5193-5244)\n", step, value);
    sh1_dms_container_select(p, value);
}

static void sem_machine_fire(int step, int write) {
    if (sh1_dms_step_trace()) printf("[cutscene] step %d: D_800F4805 %s (the machine's own write "
           "at the step — the guard class %d prints verbatim)\n", step,
           write == 0 ? "++" : (write == 1 ? "= 0" :
           (write == 2 ? "= NO_VALUE" : "= N")), write);
}

/* the scripted-camera rows (the case body's own
 * Event_CameraPositionSet/LookAtSet one-shots, events_util.c:582-713:
 * pos+off -> vcUserCamTarget(warp), lookAt+off -> vcUserWatchTarget(warp)
 * + the VC_VISIBLE_CHARA_F clear). The engine's case body re-runs the
 * setter every tick the case is current; for a CONSTANT row the write
 * is idempotent — the entry-tick latch IS the engine's state (the
 * target latches in vcWork.cam_tgt_pos/watch_tgt_pos and holds, §A5:4). */
static void sem_cam_fire(Sh1DmsPlayer *p, int step, int kind, int warp,
                         int32_t vxQ12, int32_t vyQ12, int32_t vzQ12) {
    if (kind == 0) {
        p->semCamPosQ12[0] = vxQ12;
        p->semCamPosQ12[1] = vyQ12;
        p->semCamPosQ12[2] = vzQ12;
        p->semCamArmed |= 1;
        p->semCamWarp = (warp >= 0) ? warp : 1;
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: Event_CameraPositionSet(NULL, "
               "Q12(%.2f), Q12(%.2f), Q12(%.2f), ..., %s) — the "
               "scripted camera (warp; the target HOLDS until the "
               "DMS feed's own ticks overwrite it, "
               "events_util.c:582-646)\n", step,
               vxQ12 / 4096.0, vyQ12 / 4096.0, vzQ12 / 4096.0,
               warp == 1 ? "true" : (warp == 0 ? "false" : "variable"));
    } else if (kind == 1) {
        p->semCamWatchQ12[0] = vxQ12;
        p->semCamWatchQ12[1] = vyQ12;
        p->semCamWatchQ12[2] = vzQ12;
        p->semCamArmed |= 2;
        p->semCamWarp = (warp >= 0) ? warp : 1;
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: Event_CameraLookAtSet(NULL, "
               "Q12(%.2f), Q12(%.2f), Q12(%.2f), ..., %s) — the "
               "scripted watch target (events_util.c:648-713)\n", step,
               vxQ12 / 4096.0, vyQ12 / 4096.0, vzQ12 / 4096.0,
               warp == 1 ? "true" : (warp == 0 ? "false" : "variable"));
    }
    /* kinds 2/3 (the DMS-feed markers) are consumed at the LOAD
     * (semFeedFn) — nothing to fire per-step */
}

/* W207 (the spawnmap/twin salvage): the twin-swap fire helper (defined
 * with the lens-flare family below; the chain row fire and the walk
 * step entry both consume it). */
static void sem_ctrltwin_apply(Sh1DmsPlayer *p, int to, int step,
                               const char *src);
/* W219: the env-pair family's apply (defined with the family below;
 * the chain row fire consumes it — the master's case-0 boot pair). */
static void sem_envpair_apply(int idx0, int idx1, int step,
                              const char *src);
/* W219: the lens-flare family's apply (defined with the family below;
 * the chain row fire consumes it — the master's case-0 boot Disable). */
static void sem_lensflare_apply(int set, int step, const char *src);

/* W134-W2a/1: THE CHAIN ROW FIRE — one of the master's own one-shots
 * (Sh1SemCChainRow): 0 dmsLoad, 1 timerSet, 2 dmsIndexWrite, 3 machineSet,
 * 4 modelLoad, 5 slotSpawn, 6 slotDespawn, 7 anmRestore (the kinds the
 * generator compiles; the guard classes the same sem_guard_pass law). */
static void sem_chain_row_fire(Sh1DmsPlayer *p, const Sh1SemCChainRow *r) {
    if (!sem_guard_pass(r->guard)) {
        if (sh1_dms_step_trace()) printf("[cutscene] chain row (kind %d @ state %d): the guard branch "
               "not taken (class %d — the headless flags-FALSE default) — "
               "skipped\n", r->kind, r->step, r->guard);
        return;
    }
    switch (r->kind) {
    case 0:   /* the dmsLoad — the container re-arm */
        sh1_dms_container_rearm(p, r->s, r->a);
        break;
    case 1:   /* the timerSet — g_Cutscene_Timer = Q12(x) / NO_VALUE */
        if (r->a < 0) {
            p->semDmsOff = 1;
            p->timerQ12 = -1;
            if (sh1_dms_step_trace()) printf("[cutscene] master state %d: g_Cutscene_Timer = "
                   "NO_VALUE (the DMS-off sentinel — the samplers freeze, "
                   "map0_s00_2.c:227)\n", r->step);
        } else {
            p->semDmsOff = 0;
            p->timerQ12 = r->a;
            if (sh1_dms_step_trace()) printf("[cutscene] master state %d: g_Cutscene_Timer = %.3f\n",
                   r->step, (double)r->a / 4096.0);
        }
        break;
    case 2:   /* the dmsIndexWrite — D_800F4806 = the live-DMS selector */
        if (sh1_dms_step_trace()) printf("[cutscene] master state %d: D_800F4806 = %d (the live-DMS "
               "sampler selector — D_800ED230[%d], the shared "
               "Map_CutsceneObjectsUpdate read, map7_s03_3.c:5193-5244)\n",
               r->step, r->a, r->a);
        sh1_dms_container_select(p, r->a);
        break;
    case 12: case 13: case 14: case 15: case 16: {
        /* the machineSet — the master's own D_800F4805 write. The kinds:
         * 12 "++" (the sub-driver's default bump), 13 "= 0" (the master's
         * default reset), 14 "= NO_VALUE" (the skip-path case-8 end),
         * 15 "= N" (a numbered re-point), 16 another write form. */
        char buf[32];
        if (r->kind == 15)
            snprintf(buf, sizeof(buf), "= %d", r->a);
        else {
            static const char *const MSET[] = {
                "++", "= 0", "= NO_VALUE", "", "other write"
            };
            snprintf(buf, sizeof(buf), "%s", MSET[r->kind - 12]);
        }
        if (sh1_dms_step_trace()) printf("[cutscene] master state %d: D_800F4805 %s (the dispatch "
               "machine's own write)\n", r->step, buf);
        break;
    }
    case 4:   /* the modelLoad (the skip-path master rows) */
        if (sh1_dms_step_trace()) printf("[cutscene] master state %d: func_800E9260(%s) — the "
               "modelLoad (the Chara_Load registration)\n", r->step,
               r->s ? r->s : "?");
        break;
    case 5: { /* the slotSpawn */
        const char *spawnChara = r->s ? r->s : "?";
        if (!strncmp(spawnChara, "Chara_", 6) && spawnChara[6])
            spawnChara += 6;
        if (sh1_dms_step_trace()) printf("[cutscene] master state %d: func_800E9444(%s, &NPC_CHARA(%d)) "
               "— the slot spawn\n", r->step, r->s ? r->s : "?", r->a);
        /* W135-A5: the LIVE-INSTANCE staging on the master's chain rows
         * too (the incubator.c controller form — the same law the walk's
         * spawns2 case-1 row carries above; a master row that names a
         * slot must stage the row's live instance or the SetState rows
         * that follow write into a NAME only) */
        sh1_anm_chara_slot_spawn(spawnChara);
        if (r->a >= 0 && r->a < SH1_DMS_SEM_SLOTS)
            snprintf(p->semSlots[r->a], sizeof(p->semSlots[0]), "%s",
                     spawnChara);
        /* W205: the 9444 CONTROLLER SEED with the func_800E9498 TWIN —
         * the chain's case-8 rows are the ending handoff's own bodies
         * (func_800E3390, map7_s03_3.c:5380-5522): the vial branch spawns
         * Chara_Incubus into NPC2 + arms DD9B0 (:5415-5416 — the Incubus
         * Init consumes the armed stateStep, the seed unconditional,
         * incubus.c:103-115); the ELSE branch spawns Chara_Incubator into
         * NPC4 AND swaps its controller in the same case body
         * (func_800E9498() at :5454 — charaUpdateFuncs[Chara_Incubator]
         * = MonsterIncubator_Update, map7_s03_3.c:8092-8095), so the
         * god's first tick runs MonsterIncubator_Init and the seed is the
         * MonsterIncubator row's (Anim_2@115, monster_incubator.c:468)
         * — while the WRITE TARGET stays the spawn row's own "Incubator"
         * alias-row instances the slot_spawn rebind took (the wrong-twin
         * SetState resolution is that front's own). The walk/embed fires
         * (LAST12 :6007 / LAST3 :6271 — the vial-path embryo, no swap)
         * consult the "Incubator" name: no row, the honest print —
         * incubator.c:66-69 writes no anim at controlState None. */
        {
            const char *seedCtl = spawnChara;
            if (strcmp(spawnChara, "Incubator") == 0)
                seedCtl = "MonsterIncubator";
            sh1_anm_chara_spawn_seed(spawnChara, seedCtl, 0);
        }
        break;
    }
    case 6:   /* the slotDespawn (slot -1 = ALL — func_800E9490's loop) */
        if (r->a < 0) {
            if (sh1_dms_step_trace()) printf("[cutscene] master state %d: func_800E9490(&NPC_CHARA(i)) "
                   "— despawn ALL NPCs\n", r->step);
            for (int n = 0; n < SH1_DMS_SEM_SLOTS; n++)
                p->semSlots[n][0] = 0;
        } else if (r->a < SH1_DMS_SEM_SLOTS) {
            if (sh1_dms_step_trace()) printf("[cutscene] master state %d: func_800E9490(&NPC_CHARA(%d))"
                   " — the slot despawn\n", r->step, r->a);
            p->semSlots[r->a][0] = 0;
        }
        break;
    case 7:   /* the anmRestore — func_800E94F4 (the four-row return) */
        sh1_anm_chara_anim_file_restore();
        break;
    case 17:  /* the controller twin swap — func_800E9498 (the monster
               * twin; map7_s03_3.c:8092-8095). a = 1 the monster twin /
               * 0 the incubator twin (the Sh1SemCCtrlTwin encoding; the
               * guard class already rode the fire gate at the top). */
        sem_ctrltwin_apply(p, (int)r->a, r->step, r->cite ? r->cite :
                           "the chain row");
        break;
    case 18:  /* the controller twin restore — func_800E94AC (the
               * incubator twin, the table default; map7_s03_3.c:8097-
               * 8100) */
        sem_ctrltwin_apply(p, (int)r->a, r->step, r->cite ? r->cite :
                           "the chain row");
        break;
    case 20:  /* the chain machine's own WorldEnv_PresetsSet(idx0, idx1)
               * (W219 — func_800E3390's case-0 boot pair (18,18),
               * map7_s03_3.c:5274, the same chain-boot pass — the
               * engine runs it one line BEFORE the LensFlareDisable at
               * :5275; a packs idx0<<8 | idx1, world/effects.c:301-305,
               * drained by the live env sync sh1_billboard.c:835) */
        sem_envpair_apply((int)r->a >> 8, (int)r->a & 0xFF, r->step,
                          r->cite ? r->cite : "the chain row");
        break;
    case 19:  /* the chain machine's own LensFlare_LensFlareDisable/
               * Enable (W219 — func_800E3390's case-0 boot Disable,
               * map7_s03_3.c:5275, fired at the chain attach before
               * the LAST12 re-arm — the engine's own case-0 source
               * order; a = set, the Sh1SemCLensFlare encoding. No
               * Enable exists anywhere in the chain (the epilogue
               * :5513-5522 carries none), so the END law never forces
               * one — flare_inhibit_f stays until the next map load,
               * the engine's own law) */
        sem_lensflare_apply((int)r->a, r->step, r->cite ? r->cite :
                            "the chain row");
        break;
    default:
        if (sh1_dms_step_trace()) printf("[cutscene] chain row kind %d @ state %d — no consumer "
               "(the honest print)\n", r->kind, r->step);
        break;
    }
}

/* W134-W2a/1: THE CHAIN ARM, phase 1 — the master's BOOT (its own case
 * 0: the LAST12.DMS read + D_800F4806=0 + timer=0 + the 94F4 anmRestore
 * + the state ++). Fires ONCE per attach, BEFORE the GLB tab load (the
 * LAST12.DMS re-arm switches the container — the embed below then loads
 * for the chain's OWN boot file). The no-flags default branch (the
 * headless replay: every savegame flag FALSE — the Bad-ending path the
 * A6 §4.1 storyboard walks). */
static void sh1_dms_chain_boot_rows(Sh1DmsPlayer *p,
                                    const Sh1SemCChain *ch) {
    p->semChain = ch;
    p->semSeg = 0;
    /* W233: THE STAGED-FLAG KNOB — FOGPOC_EVENTFLAGS="N[,N..]" (the
     * FOGPOC_CUTSKIP env-seam class, sh1_dms.c's skip-gate parse):
     * parsed ONCE at the first chain arm, applied via
     * sh1x_event_flag_set BEFORE the segment selection and the walk's
     * first tick — both the chain's branch selector (sem_chain_segs
     * below) and the guarded rows (sem_guard_pass class 1/2) then see
     * the TRUE branches, exactly the engine's own savegame-flag state
     * (the E2E gate's staged flags). SCOPE (documented): the knob is
     * per-boot (the census sets it only for the forced-branch walk);
     * forcing a flag globally flips EVERY guarded row that reads it —
     * e.g. EventFlag_449 TRUE also takes LAST4 case 33's else OFF
     * (map7_s03_3.c:6838-6856, the sh1_dms.c:12803 guard block's own
     * cite) — which is the engine's own behavior under that
     * savegame state. */
    {
        static int s_efParsed = -1;
        if (s_efParsed < 0) {
            s_efParsed = 1;
            const char *e = getenv("FOGPOC_EVENTFLAGS");
            if (e && e[0]) {
                char buf[128];
                int n = 0;
                snprintf(buf, sizeof(buf), "%s", e);
                for (char *tok = strtok(buf, ","); tok;
                     tok = strtok(NULL, ",")) {
                    int f = atoi(tok);
                    if (f > 0) {
                        sh1x_event_flag_set(f);
                        n++;
                    }
                }
                if (n)
                    LOG_INFO("[cutscene] the STAGED-FLAG KNOB: "
                           "FOGPOC_EVENTFLAGS set %d flag(s) BEFORE the "
                           "chain arm (the savegame-flag stand-in — the "
                           "branch selector and the guarded rows read "
                           "the TRUE sides, the engine's own state under "
                           "that savegame)\n", n);
            }
        }
    }
    /* the master's case-0 one-shots (the unconditional rows only) */
    for (int i = 0; i < ch->nRows; i++) {
        const Sh1SemCChainRow *r = &ch->rows[i];
        if (r->step == 0 && r->guard == 0)
            sem_chain_row_fire(p, r);
    }
}

/* W233: THE FLAG-SCOPED SEGMENT LIST — the chain's branch selector.
 * THE ENGINE LAW (func_800E3390 case 1, map7_s03_3.c:5324-5334 — the
 * master's own dispatch, VERBATIM):
 *     case 1:
 *         if (Savegame_EventFlagGet(EventFlag_449)) { func_800E3F30(); }
 *         else { D_800F4805++; func_800E4714(); }
 *         break;
 *     case 2: func_800E4714(); break;      // :5336-5338, unconditional
 * The no-flags default (every savegame flag FALSE — the headless
 * replay's Bad-ending path) walks the FALSE side; a FORCED TRUE branch
 * walks the TRUE side's own callee (func_800E3F30, the LAST12 Good
 * path) THEN the unconditional case-2 callee — the compiled
 * k_semCChainSegs' segsAlt list (the generator's flag-scoped variant,
 * tools/gen_cutscene_drivers.py's chain-branch emission). The selector
 * applies the master's own test at EVERY read (the arm, the hand-off,
 * the fade concat, the vis-keep pass) so a mid-walk flag write (a
 * flagWrites row) re-routes the NEXT segment boundary exactly as the
 * engine's own per-tick case-1 test would. */
static const Sh1SemCChainSeg *sem_chain_segs(const Sh1SemCChain *ch,
                                             int *nSegsOut) {
    if (ch->branchFlagIdx > 0 && ch->nSegsAlt > 0 &&
        sh1x_event_flag_get(ch->branchFlagIdx)) {
        *nSegsOut = ch->nSegsAlt;
        return ch->segsAlt;
    }
    *nSegsOut = ch->nSegs;
    return ch->segs;
}

/* W134-W2a/1: THE CHAIN ARM, phase 2 — the FIRST segment's compiled
 * rows replace whatever the embed loader filled (the same data — the
 * compiled tables are the walk's uniform source under the chain; the
 * segment order is the compiled chain's own: LAST12 fg1 -> LAST5 fg0 ->
 * LAST5 fg1, the master's case-29 LAST5.DMS re-arm riding INSIDE the
 * LAST12 walk at its own dmsLoads row). */
static void sh1_dms_chain_segment0(Sh1DmsPlayer *p,
                                   const Sh1SemCChain *ch) {
    int nSegs = 0;
    const Sh1SemCChainSeg *segs = sem_chain_segs(ch, &nSegs);
    const Sh1SemCChainSeg *seg = &segs[0];
    const Sh1SemCDriver *segd = sh1_dms_semc_find(seg->dms);
    if (!segd) {
        LOG_WARN("[cutscene] the chain's segment %s has no compiled "
                "entry — the chain walks standalone (the loud reject)\n",
                seg->dms);
        p->semChain = NULL;
        return;
    }
    sh1_dms_sem_load_compiled(p, segd);
    p->semChain = ch;   /* the loader's reset clears it — the chain stays */
    p->semSeg = 0;
    p->semSegDrv = segd;
    p->semFnIdx = seg->fnGroup;
    p->semStep = 0;
    p->semMsgIdx = -1;
    p->semAudioIdx = 0;
    memset(p->semEntered, 0, sizeof(p->semEntered));
    memset(p->semS2AGateFired, 0, sizeof(p->semS2AGateFired));
    snprintf(p->semSegDms, sizeof(p->semSegDms), "%s", seg->dms);
}

/* the driver-table attach: keyed by the file's upper-cased base name
 * ("OPEN.DMS" matches "input/anim/OPEN.DMS" and "open.dms") — PUBLIC:
 * the arm (cutscene_arm_loaded, sh1_main.c) calls it right after
 * sh1_dms_player_init, once the file is loaded into p->dms */
void sh1_dms_driver_attach(Sh1DmsPlayer *p) {
    p->driver = NULL;
    p->driverRow = 0;
    p->tabIdx = -1;
    p->tabRow = 0;
    /* W114-R2: every attach re-derives the GLB tab — free the prior
     * embed's rows first (the arrays are this attach's) */
    sh1_dms_glb_tab_free(p);
    /* W134-W2a: the compiled-semantics/chain state resets with them */
    sh1_dms_sem_reset(p);
    if (!p->dms.path[0]) return;
    char base[64];
    dms_base_name(p->dms.path, base, sizeof(base));
    /* W199 (the UFO spawn audit): THE FIVE CHANNELING-STONE DRIVERS' OWN
     * ARM — the DMS base IS the overlay identity (each driver's case 0
     * reads its own FILE_ANIM_UFOX_DMS: UFO1 map1_s03.c:1480, UFO2
     * map4_s05.c:361, UFO3 map5_s01.c:831, UFO4 map6_s01_2.c:725,
     * UFO5 map6_s02_2.c:424). The arm seeds the walk's own emitter
     * state exactly as the engine holds it at cutscene entry (the
     * .data initial values recovered from the disc BINs / UFO2's case-3
     * code init / UFO4's case-0 ring computation — sh1_ufo.c's W199
     * block) + engages the armed-cutscene hold. */
    {
        static const struct { const char *base; int ov; }
            kUfoDmsOverlay[] = {
                { "UFO1", 0 }, { "UFO2", 1 }, { "UFO3", 2 },
                { "UFO4", 3 }, { "UFO5", 4 },
            };
        p->semUfoOverlay = -1;
        for (int i = 0; i < 5; i++)
            if (!strcmp(kUfoDmsOverlay[i].base, base)) {
                p->semUfoOverlay = kUfoDmsOverlay[i].ov;
                sh1_ufo_cutscene_arm(kUfoDmsOverlay[i].ov);
                break;
            }
    }
    /* W181-S7: THE ARM-TIME FREEZE FIRE — the case-0 law for EVERY
     * driver, armed or not (fired before the OPEN branch: OPEN is the
     * port's one driver family with no compiled semantics entry, and
     * it freezes in the engine like every one of the 30+ kind-0-row
     * drivers — map0_s00_2.c:108). */
    sem_player_freeze_arm_fire(p, base);
    if (!strcmp(base, "OPEN")) {
        p->driver = &s_openDriver;
        /* W137: MapEvent_CutsceneOpening carries the post-switch DMS feed
         * like every other driver (map0_s00_2.c:226-233). It has no
         * compiled entry whose camera rows could mark it, so mark it here
         * — else sh1_dms_camera_targets never samples the OPEN camera. */
        p->semFeedFn[0] = 1;
        /* W192: OPEN's OWN ROWS — the hand-written driver's code-form
         * rows (the s_openDriver law: OPEN is the port's one driver
         * family with no compiled semantics entry, its walk is the
         * hand-written sub-machine, so its rows are hand-written beside
         * it — "the driver's own CODE, not table data"):
         *   the case-2 Chara_Load row (map0_s00_2.c:129 —
         *     Chara_Load(0, Chara_Cheryl, g_SysWork.npcBoneCoordBuffer,
         *     0, NULL, NULL): the engine loads Cheryl's model EARLY, the
         *     preload for the default clause's spawn);
         *   the default-clause Chara_Spawn row (:221-222 —
         *     Chara_ProcessLoads() + Chara_Spawn(Chara_Cheryl, 0,
         *     Q12(-29.5), Q12(128.7), Q12(-0.3125), 1), the -1 step
         *     sentinel): the post-cutscene actor.
         * The rows feed the boot's load-row staging (the "roster ∪
         * spawns" law — sh1_main.c's staging loop reads
         * sh1_dms_sem_spawn_charas: Cheryl's glbs_chara/SRL.glb stages
         * through the ANM_CHARA_STEMS map, closing the W97 DOCUMENTED
         * LIMITATION "the opening's own Cheryl ... stays reachable
         * through explicit --chara only") and the END fire below (the
         * sub-machine's two END paths call sem_default_spawn_rows —
         * the engine fires the spawn on BOTH the skip and the natural
         * default-clause paths, map0_s00_2.c:196-223). The spawn rows
         * alone do NOT switch the walk to the semantics machine (the
         * semWalk arm reads msgs/timers/animTimers/states — never the
         * spawns; the hand-written sub-machine keeps running). */
        if (p->semSpawnsN + 2 <= SH1_DMS_SEM_SPAWNS) {
            Sh1DmsSemSpawn *ls = &p->semSpawns[p->semSpawnsN++];
            memset(ls, 0, sizeof(*ls));
            ls->step = 2;                 /* case 2 (EventState_2) */
            ls->fnGroup = 0;
            ls->kind = 1;                 /* the LOAD (spawn.c:13-19) */
            ls->rosterShared = 0;
            snprintf(ls->chara, sizeof(ls->chara), "Chara_Cheryl");
            Sh1DmsSemSpawn *ss = &p->semSpawns[p->semSpawnsN++];
            memset(ss, 0, sizeof(*ss));
            ss->step = -1;                /* the default clause */
            ss->fnGroup = 0;
            ss->kind = 0;                 /* the SPAWN (spawn.c:79-121) */
            ss->rosterShared = 0;
            snprintf(ss->chara, sizeof(ss->chara), "Chara_Cheryl");
            /* the engine's own writes (map0_s00_2.c:222 — Q12(-29.5),
             * Q12(128.7), the q3_12 angle Q12(-0.3125); spawn.c:111-115
             * reads posX/posZ/rotY) */
            ss->xQ12 = -120832;
            ss->zQ12 = 527155;
            ss->rotYQ312 = -1280;
            ss->hasPos = 1;
        }
        return;
    }
    /* W134-W2a/1: THE CHAIN — the armed driver is one of the master's
     * default-path sub-drivers (LAST12/LAST5: the armed fn is among the
     * compiled chain's no-flags segments; the vial/449-branch entries
     * LAST3/LAST4/ENDAA/... carry the chain but walk standalone — armed
     * 0). Phase 1 fires the master's own case-0 one-shots BEFORE the GLB
     * tab load (the LAST12.DMS re-arm switches the container — the embed
     * below then loads for the chain's OWN boot file); phase 2 (after the
     * tab load) copies the FIRST segment's compiled rows over whatever
     * the embed loaded. */
    const Sh1SemCDriver *semc = sh1_dms_semc_find(base);
    const Sh1SemCChain *chain = NULL;
    if (semc) {
        for (int i = 0; k_semCChains[i].name; i++)
            if (!strcmp(k_semCChains[i].name, base)) {
                if (k_semCChains[i].armed)
                    chain = &k_semCChains[i];
                break;
            }
    }
    if (chain) {
        sh1_dms_chain_boot_rows(p, chain);
        /* the container may have re-armed — re-derive the base */
        dms_base_name(p->dms.path, base, sizeof(base));
    } else if (semc) {
        p->semC = semc;
    }
    /* W114-R2: the GLB-FIRST table — the room GLB's OWN embedded driver
     * rows (the owner's law: "The DMS cutscene driver tables as GLB
     * extras"). The GLB-first load labels the DMS
     * "<roomglbpath>/<NAME>"; that label routes here. OPEN keeps its
     * compiled FULL driver above (the W99 map-message sub-machine + the
     * terminal holds are the driver's own CODE, not table data — the
     * player's richer port; the GLB's OPEN rows serve a fresh consumer
     * with the same rate law). The compiled k_dmsTabFiles scan below is
     * the fallback (a loose-loaded file / an embed-less GLB). */
    {
        char glbPath[600];
        if (dms_glb_label_split(p->dms.path, glbPath, sizeof glbPath) &&
            sh1_dms_glb_tab_load(p, glbPath, base))
        {
            /* W134-W2a phase 2: the chain's first segment's compiled rows
             * REPLACE the embed copy (the same data — the compiled tables
             * are the walk's uniform source under the chain; the embed's
             * rows stand for the no-chain boots). The no-embed fallback
             * (a loose file / an embed-less GLB): the compiled tables arm
             * the semantics walk directly. */
            if (chain)
                sh1_dms_chain_segment0(p, chain);
            else if (semc &&
                     !(p->semMsgsN > 0 || p->semTimersN > 0 ||
                       p->semStatesN > 0))
                sh1_dms_sem_load_compiled(p, semc);
            else if (semc) {
                /* W135-A1, W136-T4-retired: the embed carried NO
                 * skipGates[] — the compiled rows patch the boot so the
                 * PRE-SWITCH gate law is armed (an embed WITH skipGates
                 * loaded its own rows at the glb_tab_load — no double
                 * load, the same data either way) */
                if (p->semSkipGatesN == 0)
                    sh1_dms_sem_load_skipgates(p, semc);
                /* W181 (S3/BGM): the same patch for the sticky song rows
                 * (an embed made before W181 carries no songChanges[]) */
                if (p->semSongChangeN == 0)
                    sh1_dms_sem_load_songchanges(p, semc);
                /* W137: the same patch for the camera rows — an embed made
                 * before W136-T4 has no cams[], and that is every published
                 * corpus up to glbc-b71eba4b022a */
                if (p->semCamsN == 0)
                    sh1_dms_sem_load_cams(p, semc);
                /* W175: the playbackGate patch — the embed's charaStates
                 * rows predate the field; the compiled rows carry it */
                sh1_dms_sem_gate_patch(p, semc);
                /* W180 (C1-F2): the same patch class for the timer rows —
                 * an embed made before the split-statement extraction
                 * carries timerSteps: 0 for CHRC/HP1F03 while its msgs
                 * keep the compiled fallback standing down; the compiled
                 * rows (and their paired timerSet neutralization — see
                 * sh1_dms_sem_load_timers) patch the boot */
                if (p->semTimersN == 0)
                    sh1_dms_sem_load_timers(p, semc);
                /* W187: the anim-clock rows — every published embed
                 * predates the family */
                sh1_dms_sem_load_animtimers(p, semc);
                /* W207 (ENDSNOW): the weather rows — every published
                 * embed predates the family (the END family's pre-switch
                 * pair + RSU's recipe switches) */
                sh1_dms_sem_load_weathers(p, semc);
                /* W215 (glassvis): the glass break rows — every published
                 * embed predates the family (CAFE2's two cafe windows;
                 * the weathers/skipgates patch class) */
                sh1_dms_sem_load_glassbreaks(p, semc);
            }
            return;
        }
    }
    /* W101: the generated table — the file's OWN decomp-proven rate
     * schedule drives the generic walk in sh1_dms_player_step (the
     * single-rate 1.0 fallback crawled every non-OPEN cutscene 4-12x
     * slower than the engine: the ANM legs walked at their own 30 kf/s
     * cadence while the DMS actor track crawled — the "disjointed
     * arms and movement" symptom). */
    for (int i = 0; k_dmsTabFiles[i].name; i++)
        if (!strcmp(base, k_dmsTabFiles[i].name)) {
            p->tabIdx = i;
            p->tabRow = 0;
            /* W134-W2a: the loose-file fallback — no GLB embed served, so
             * the compiled tables arm the semantics walk themselves (the
             * walk then owns the timer + the ended flag; the tabRow walk
             * stands down — the same law as the embed path) */
            if (chain)
                sh1_dms_chain_segment0(p, chain);
            else if (semc)
                sh1_dms_sem_load_compiled(p, semc);
            return;
        }
    /* no table entry at all: the single-rate fallback (the pre-W101 law) */
    if (chain)
        sh1_dms_chain_segment0(p, chain);
    else if (semc)
        sh1_dms_sem_load_compiled(p, semc);
}

/* the schedule's row at a given timer (monotone; the scrub-safe
 * re-derivation — a backward jump re-walks from row 0) */
static int sh1_dms_driver_row(const Sh1DmsPlayer *p, int32_t timerQ12) {
    if (!p->driver) return -1;
    int row = 0;
    while (row < p->driver->rateCount - 1 &&
           timerQ12 >= p->driver->rates[row + 1].fromQ12)
        row++;
    return row;
}

/* the anim row active at a timer (the LAST atQ12 <= timer; -1 = before
 * the first row — the pre-step-3 idle), for the tick's edge-triggered
 * SetState application. W102: the TABLE files (the 40 non-OPEN drivers)
 * consult their OWN k_dmsTabAnims span — the SAME last-row-wins law
 * (the rows are timer-sorted at generation), returning the row index
 * within the file's span. The UNRESOLVED rows (status -1 — the map's
 * g_MapHeaderTable_38 unreconstructed) NEVER become the active row: the
 * engine's own no-row-matching law writes NOTHING (func_8007FB94's loop
 * finds no row and returns), so the PREVIOUS status stands — a -1 row
 * between two resolved rows (RSU: Idle 52 @23 then Unk126's unresolved
 * write @23) does not displace the earlier row's standing status. */
int sh1_dms_driver_anim_state(const Sh1DmsPlayer *p, int32_t timerQ12) {
    if (!p->driver) {
        /* W114-R2: the GLB-EMBEDDED anim rows FIRST (the same last-row-
         * wins law; the -1 UNRESOLVED filter identical). */
        if (p->glbAnims && p->glbAnimCount > 0) {
            int state = -1;
            for (int i = 0; i < p->glbAnimCount; i++)
                if (timerQ12 >= p->glbAnims[i].atQ12 &&
                    p->glbAnims[i].status >= 0)
                    state = i;
            return state;
        }
        if (p->tabIdx >= 0 && k_dmsTabFiles[p->tabIdx].animCount > 0) {
            const Sh1DmsTabFile *tf = &k_dmsTabFiles[p->tabIdx];
            int state = -1;
            for (int i = 0; i < tf->animCount; i++)
                if (timerQ12 >= k_dmsTabAnims[tf->animFirst + i].atQ12 &&
                    k_dmsTabAnims[tf->animFirst + i].status >= 0)
                    state = i;
            return state;
        }
        return -1;
    }
    int state = -1;
    for (int i = 0; i < p->driver->animCount; i++)
        if (timerQ12 >= p->driver->anims[i].atQ12) state = i;
    return state;
}

/* the anim row's resolved packed status (4 / 104 for the opening);
 * W102: the TABLE row's status — -1 = UNRESOLVED (the write is skipped:
 * sh1_anm_player_set_status guards it; the engine's no-row-matching
 * write-nothing law). */
int sh1_dms_driver_anim_status(const Sh1DmsPlayer *p, int row) {
    if (!p->driver) {
        /* W114-R2: the GLB row's status FIRST (the same -1 = UNRESOLVED
         * skip law — sh1_anm_player_set_status guards it). */
        if (p->glbAnims && p->glbAnimCount > 0) {
            if (row < 0 || row >= p->glbAnimCount) return -1;
            return p->glbAnims[row].status;
        }
        if (p->tabIdx >= 0) {
            const Sh1DmsTabFile *tf = &k_dmsTabFiles[p->tabIdx];
            if (row < 0 || row >= tf->animCount) return -1;
            return k_dmsTabAnims[tf->animFirst + row].status;
        }
        return -1;
    }
    if (row < 0 || row >= p->driver->animCount) return -1;
    return p->driver->anims[row].status;
}

/* the driver's map-ANM needs (NULL/0 = none) — the tick loads it lazily
 * (the boot arms the cutscene BEFORE the --chara block creates the
 * player instance; sh1_main.c:3956 precedes the anmCharaCount loop).
 * W102: the TABLE file's own map-ANM name/base (the files whose resolved
 * statuses are >= the map range 76; NULL = base-only statuses). */
static const char *sem_player_map_anm(const Sh1DmsPlayer *p);
const char *sh1_dms_driver_map_anm(const Sh1DmsPlayer *p, int *baseKf) {
    if (!p->driver) {
        /* W114-R2: the GLB driver's own map-ANM name/base FIRST. */
        if (p->glbMapAnmName[0]) {
            if (baseKf) *baseKf = p->glbMapAnmBaseKf;
            return p->glbMapAnmName;
        }
        if (p->tabIdx >= 0 && k_dmsTabFiles[p->tabIdx].mapAnmName) {
            const Sh1DmsTabFile *tf = &k_dmsTabFiles[p->tabIdx];
            if (baseKf) *baseKf = tf->mapAnmBaseKf;
            return tf->mapAnmName;
        }
        /* W137: a cutscene without a timer row needs it for its states alone */
        const char *anm = sem_player_map_anm(p);
        if (baseKf) *baseKf = anm ? 676 : 0;
        return anm;
    }
    if (!p->driver->mapAnmName) { if (baseKf) *baseKf = 0; return NULL; }
    if (baseKf) *baseKf = p->driver->mapAnmBaseKf;
    return p->driver->mapAnmName;
}

int sh1_dms_driver_has(const Sh1DmsPlayer *p) { return p->driver != NULL; }

/* W97: the DMS's own actor roster — the parsed characterEntries' 4-char
 * names ("HERO", "MSB", "L_IN"...), for the boot's auto-chara-load (the
 * game's own Chara_Load in the cutscene drivers, map0_s00_2.c:121).
 * Returns the count; name[i] (NUL-terminated, 4 chars max). */
int sh1_dms_chara_roster(const Sh1DmsPlayer *p, char names[][5], int cap) {
    if (!p || !p->dms.buf) return 0;
    int n = p->dms.charaCount;
    if (n > cap) n = cap;
    if (n > DMS_MAX_CHARAS) n = DMS_MAX_CHARAS;
    for (int i = 0; i < n; i++) {
        names[i][0] = 0;
        strncat(names[i], p->dms.charas[i].name, 4);
    }
    return n;
}

/* W130: the driver's spawn/load-row CHARA NAMES — the "roster ∪ spawns"
 * law's spawn half (sh1_anm_npc_rebind's own documented requirement).
 * The engine's Chara_Load/Chara_Spawn rows name charas the DMS roster
 * never names (NURSE1's Chara_Load(1, Chara_BloodyLisa), map7_s01_2.c:344
 * — the roster is HERO+LISA only; CAFE's Chara_Load(0, Chara_AirScreamer)
 * at map0_s01_events.c:427) — the engine registers those models for their
 * LATER spawns, and the PoC stages the same GLBs (glbs_chara/<STEM>.glb
 * via sh1_anm_chara_glb_stem) so the runtime model re-bind has its TO
 * chara and the driver's own spawns render. Returns the DISTINCT names
 * (the "Chara_" prefix stripped), every spawn kind (spawn/load/fsimage —
 * all three are the same register class). */
int sh1_dms_sem_spawn_charas(const Sh1DmsPlayer *p, char out[][24], int cap) {
    int n = 0;
    for (int i = 0; i < p->semSpawnsN; i++) {
        const char *c = p->semSpawns[i].chara;
        if (!c || !c[0]) continue;
        if (!strncmp(c, "Chara_", 6) && c[6]) c += 6;
        int dup = 0;
        for (int k = 0; k < n && !dup; k++)
            if (!strcmp(out[k], c)) dup = 1;
        if (dup) continue;
        if (n >= cap) break;
        snprintf(out[n], 24, "%s", c);
        n++;
    }
    /* W134-W2a + W136-T4: the spawns2 half — the embed's OWN rows serve
     * FIRST (the GLB-alone law), the compiled A7 rows the fallback. The
     * A7 modelLoad/slotSpawn rows name the same register class
     * (func_800E9260's Chara_Load + func_800E9444's slot spawn —
     * E10/E11: the finale's Incubator/EndingCybil loads the DMS roster
     * never names); the boot stages the same GLBs so the walk's own
     * rows render + sh1_anm_chara_anim_file_swap's row resolves. */
    if (p->semSpawn2sN > 0) {
        for (int i = 0; i < p->semSpawn2sN && n < cap; i++) {
            const Sh1DmsSemSpawn2 *s = &p->semSpawn2s[i];
            if (s->kind != 0 && s->kind != 1) continue;  /* the register
                                                           * kinds */
            const char *c = s->chara;
            if (!c || !c[0]) continue;
            if (!strncmp(c, "Chara_", 6) && c[6]) c += 6;
            int dup = 0;
            for (int k = 0; k < n && !dup; k++)
                if (!strcmp(out[k], c)) dup = 1;
            if (dup) continue;
            snprintf(out[n], 24, "%s", c);
            n++;
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nSpawns2 && n < cap; i++) {
            const Sh1SemCSpawn2 *s = &cd->spawns2[i];
            if (s->kind != 0 && s->kind != 1) continue;  /* the register
                                                           * kinds */
            const char *c = s->chara;
            if (!c || !c[0]) continue;
            if (!strncmp(c, "Chara_", 6) && c[6]) c += 6;
            int dup = 0;
            for (int k = 0; k < n && !dup; k++)
                if (!strcmp(out[k], c)) dup = 1;
            if (dup) continue;
            snprintf(out[n], 24, "%s", c);
            n++;
        }
    }
    return n;
}

/* W179 (chara-transparency audit): THE 2 MAP7_S02 CHARA-INIT SITES —
 * dahlia.c:458-460 and kaufmann.c:438-440's `#ifdef MAP7_S02
 * WorldGfx_CharaModelTransparentSet(Chara_Dahlia / Chara_Kaufmann,
 * true);`. The engine fires them on the chara's FIRST update tick
 * after Chara_Spawn (the one-shot Dahlia_Init/Kaufmann_Init at
 * controlState == None — dahlia.c:37-40 / kaufmann.c:25-35; Chara_Spawn
 * seeds the state, spawn.c:107): spawn-time is frame-equivalent, and
 * NOTHING in the overlay ever passes false — Dahlia/Kaufmann stay
 * semi-transparent for the whole overlay. The port's proxy for "the
 * overlay is MAP7_S02": the armed DMS is one of the overlay's six
 * drivers (room_cutscene_table.json's overlay map — the engine compiles
 * the TransparentSet into the overlay's own Dahlia_Update/Kaufmann_
 * Update, not into any driver). The boot calls this once after the
 * chara staging (sh1_main.c): every live Dahlia/Kaufmann instance goes
 * semi-transparent ADDITIVE (their CHARA_FILE_INFOS materialBlendMode
 * rows, chara_file_infos.c:38/:46). */
void sh1_dms_chara_init_transparents(const Sh1DmsPlayer *p) {
    if (!p || !p->dms.path[0]) return;
    char base[64];
    dms_base_name(p->dms.path, base, sizeof(base));
    static const char *const k_map7s02[] = {
        "DRIVR", "HALLWAY", "HIDDEN1", "KITCHEN1", "NURSE1", "NURSE2",
        NULL
    };
    for (int i = 0; k_map7s02[i]; i++)
        if (!strcmp(base, k_map7s02[i])) {
            sh1_anm_chara_transparent_set("Dahlia", 1);
            sh1_anm_chara_transparent_set("Kaufmann", 1);
            if (sh1_dms_step_trace())
                printf("[cutscene] %s: Dahlia_Init/Kaufmann_Init's "
                       "WorldGfx_CharaModelTransparentSet(true) — the "
                       "MAP7_S02 chara-init class (dahlia.c:458-460 / "
                       "kaufmann.c:438-440, #ifdef MAP7_S02)\n", base);
            return;
        }
}

/* ---- W118-P0: the verbatim Event_CutsceneTimerAdvance row law ----------
 * The generated tables (k_dmsTabRows + the GLB embeds' identical rows)
 * carry each driver's (from, rate, cap) triples but the GENERATOR
 * (tools/gen_cutscene_drivers.py, "one row per distinct timer law")
 * collapsed the engine's per-call FLAGS — the audit's P0: the walk
 * ALWAYS clamped + ALWAYS advanced at the cap, so NURSE2's wait-gated
 * row 4 (101 -> 152) ran its full 5.1 s cap, entered row 5 (101 -> 142)
 * at 152 and CLAMPED THE TIMER BACKWARD to 142 — the camera and every
 * DMS actor re-playing the final ~10 frames (wall 15 s timer 151.469
 * -> wall 16 s 150.965, the visible stutter/rewind). The engine's law
 * (include/maps/common/shared/Event_CutsceneTimerAdvance.h:20-42,
 * VERBATIM):
 *   floor:   timer < startTime -> timer = startTime; RETURN (the
 *            clamp-up tick advances nothing)
 *   advance: timer += Q12_MULT_PRECISE(g_DeltaTime, rate)
 *   cap:     timer > endTime -> { if (clampToEnd) timer = endTime;
 *                                 if (autoAdvance) StateStepIncrement }
 * and the state exit for an autoAdvance=FALSE row is the CONCURRENT
 * Event_WaitTimer (src/bodyprog/events/events_util.c:88-95 — the delay
 * accumulates g_DeltaTimeRaw every tick in the state; delay < accum
 * increments the step): map7_s01_2.c:478-481 case 9 runs
 * (10, 101, 152, true, FALSE) + Event_WaitTimer(Q12(0.3f)) — the timer
 * walks 101 -> ~104 during the 0.3 s wait and the WAIT advances the
 * state; case 11 (map7_s01_2.c:488) runs (10, 101, 142, FALSE, true)
 * from ~104 — clampToEnd FALSE, never clamped; case 13 (:495)
 * (10, 101, 152, true, false) runs ~142 -> 152 and HOLDS. MONOTONE
 * 101 -> 104 -> 142 -> 152, never a backward jump.
 * The flags + the wait seconds per GENERATED row ride the W2a law
 * table (k_dmsTabRowLaws — the same generation as the rate rows them-
 * selves, from tools/driver_semantics.json's timerSteps VERBATIM bools;
 * keyed by the file's base name — the GLB rows and the compiled rows
 * are the same data, one law table serves both walks). A file/row WITHOUT
 * a table entry keeps the standing (clamp, advance) default: the
 * contiguous-row class's engine forms (true,true)/(false,true) differ
 * only sub-tick there, and the re-assignment class (AMUSE2's 455 -> 10
 * hard cut, the engine's own `g_Cutscene_Timer = NO_VALUE` + the 0-floor
 * between sub-drivers, map6_s04_2.c:3014 + :3052) reproduces through
 * the cap clamp exactly as it did before. W134-W2a/2: the hand-written
 * W118-P0 NURSE1/NURSE2 overlays are REPLACED by the generated table
 * (the generator derives every file's rows — the same values the two
 * hand-written tables carried, verified row-by-row at the generation
 * pass: NURSE2 {1,1}/{1,1}/{1,1}/{1,1}/{1,0,0.3}/{0,1}/{1,0} and
 * NURSE1 {1,1}/{0,1}/{1,1}/{1,1}). */

/* the row's law (NULL = the (clamp, advance, no-wait) default) */
static const Sh1DmsTabLaw *sh1_dms_tab_law(const char *base, int row) {
    if (!base || !base[0]) return NULL;
    for (int i = 0; k_dmsTabLawFiles[i].name; i++) {
        if (strcmp(k_dmsTabLawFiles[i].name, base) != 0) continue;
        if (row < 0 || row >= k_dmsTabLawFiles[i].count) return NULL;
        return &k_dmsTabRowLaws[k_dmsTabLawFiles[i].first + row];
    }
    return NULL;
}

/* one row's verbatim walk tick — the cursor is the caller's (&p->tabRow
 * or &p->glbRow); the law keys on the file's base name. */
static void sh1_dms_tab_row_step(Sh1DmsPlayer *p, const Sh1DmsTabRow *rows,
                                 int rowCount, int *cursor, const char *base,
                                 double dt, int32_t dtQ12) {
    if (*cursor >= rowCount) *cursor = rowCount - 1;
    const Sh1DmsTabRow *r = &rows[*cursor];
    const Sh1DmsTabLaw *law = sh1_dms_tab_law(base, *cursor);
    int clampToEnd = law ? law->clampToEnd : 1;
    int autoAdvance = law ? law->autoAdvance : 1;
    double waitS = law ? (double)law->waitSeconds : 0.0;
    /* the concurrent WaitTimer's accumulator (sysStateStepData[1]) is the
     * STATE's — any cursor change (the cap advance, a scrub
     * re-derivation, a re-arm) resets it */
    if (p->lawRow != *cursor) {
        p->lawRow = *cursor;
        p->tabWait = 0.0;
    }
    if (p->timerQ12 < r->fromQ12) {
        /* the floor clamp-up — Event_CutsceneTimerAdvance.h:21-24: the
         * clamp-up tick advances nothing (the RETURN) */
        p->timerQ12 = r->fromQ12;
    } else {
        int32_t trate = DMS_Q12_MULT_PRECISE(r->rateQ12, p->rateScaleQ12);
        p->timerQ12 += DMS_Q12_MULT_PRECISE(dtQ12, trate);
        if (p->timerQ12 > r->capQ12) {
            if (clampToEnd) p->timerQ12 = r->capQ12;   /* :33-36 */
            if (autoAdvance && *cursor + 1 < rowCount) {
                (*cursor)++;   /* :38-41 — the next row's floor clamp runs
                               * on its OWN next tick (the W112-C law) */
            }
        }
    }
    if (waitS > 0.0) {
        /* the concurrent Event_WaitTimer (events_util.c:88-95): the
         * autoAdvance=FALSE state's real exit — the wait accumulates
         * EVERY tick in the row (the floor tick included: the case body
         * runs BOTH calls, map7_s01_2.c:479-480), and the expiry
         * (delay < accum) increments the state step */
        p->tabWait += dt;
        if (p->tabWait > waitS && *cursor + 1 < rowCount)
            (*cursor)++;
    }
}

/* ---- W118-P1a: the driver's NPC SetState rows ---------------------------
 * The engine drives the cutscene NPCs through the SAME SetState command
 * the player gets: Event_CharaAnimCmdExecute(CharaAnimCmd_SetState,
 * &NPC_CHARA(n), state, false) (events_util.c:97-113 — the NPC branch
 * routes to g_MapOverlayHdr.charaAnimStateSet -> Chara_AnimStateSet
 * writes properties.npc.controlState, src/maps/common/chara_util.c:
 * 58-65), and the chara's OWN controller maps the controlState to the
 * anim: bloody_lisa.c:93-101 `case BloodyLisaControl_6:
 * Model_AnimStatusSet(&model, BloodyLisaAnim_Walk, false)` — the packed
 * ANIM_STATUS(Walk=1, false) = 2, BLOODY_LISA_ANIM_INFOS' blend-in
 * entry (the table the census tools/chara_anim_infos.json carries from
 * bloody_lisa.h:23-28 — sh1_anm.c resolves it). The PoC row rides to
 * sh1_anm_npc_set_status: the same Model_AnimStatusSet write (model.h:
 * 144-151 — the status ONLY, the blend rows read the live pose) applied
 * to the chara's instances. The rows are timer-sorted (the LAST atQ12
 * <= timer wins — the same edge-triggered law the PLAYER anim rows
 * use, sh1_playback_selfview.c:409-465).
 * W134-W2a/5: THE TABLE IS GENERATED — the hand-written two-driver
 * form (NURSE1+NURSE2 only) is replaced by the npcSetState block's
 * compiled rows (tools/gen_cutscene_drivers.py <- tools/driver_
 * semantics.json: the per-driver NPC-only SetState summary, 161 rows/
 * 30 drivers — the twins deduped at the compile). The generated rows
 * carry the RAW control state (LisaControl 5/17/18 — the engine's own
 * write), NOT the packed status: the consumer resolves the slot's
 * chara through the DMS roster's own n-th non-player entry (the
 * pre-W127 law — the legacy walk holds no slot table) and maps the
 * control state through the controller tables (k_npcStateMap + the
 * W130 supplement — the same resolution sem_setstate_apply runs). */

/* W127/F8: the playback-End queries — Player_AnimPlaybackStateGet /
 * Chara_AnimPlaybackStateGet's PoC twins (player.c:651-673 /
 * chara_util.c:87-192: PlayOnce => End iff keyframeIdx == the row's
 * endKeyframeIdx; BlendLinear => Blend; no table => Invalid). */
extern int  sh1_anm_player_playback_end(void);
/* W187: the hero's OWN anim clock — PLAYER_CHARA().model.anim.time -
 * Q12(Player_AnimGetSomething()) (map7_s02_2.c:1489; Player_AnimGetSomething
 * = HARRY_BASE_ANIM_INFOS[status].startKeyframeIdx, player_control.c:
 * 8561-8564). 1 = a player instance is staged (the Q12 clock + the
 * LIVE status's ACTIVE bit); 0 = none (the viewer's no-chara boot). */
extern int  sh1_anm_player_anim_clock_q12(int32_t *outClockQ12,
                                          int *outStatusActiveBit);
extern int  sh1_anm_npc_playback_end(const char *charaName);
/* W127/F10: the runtime model re-bind — Chara_Load's PoC twin (the
 * chara instance's GLB re-bind: the FROM chara's instances render the
 * TO chara's model; NURSE1 case 19's Lisa -> BloodyLisa swap). */
extern int  sh1_anm_npc_rebind(const char *from, const char *to);
/* W122-A4: the dialogue XA stop (sh1_audio.c — the unity order puts
 * sh1_audio.c before sh1_dms.c, so the externs resolve). W158: the XA
 * FIRE enters sh1_audio.c through sh1_audio_sd_call now (the engine's
 * SD_Call task switch — sem_fire_next, below). */
/* W157: the driver SFX sinks (sh1_audio.c — the sh1_audio_sfx.h surface:
 * the SD_Call-rows' play + the Sd_SfxStop row's stop) */
extern int  sh1_audio_sfx_play(int sfxId, int sdVol, int balance);
extern void sh1_audio_sfx_stop(int sfxId);
extern void sh1_audio_dialogue_xa_stop(void);
/* W127: the streaming query — Sd_AudioStreamingCheck's PoC twin (the
 * engine's CD-XA drive state; the walk's audio-gate rows key on it) */
extern int  sh1_audio_dialogue_xa_active(void);
extern void sh1_audio_dialogue_xa_clock(double dt);   /* W137 */
/* W135-A6: the BGM crossfade / new-song row fire (sh1_audio.c — the
 * sh1_audio_sfx.h surface; the unity order resolves the extern) */
extern void sh1_audio_bgm_track_switch(const char *track, int law);
/* W181 (S3/BGM): the sticky map-header Bgm_SongChange fire (the
 * sem_enter_step site routes here) */
extern void sh1_audio_cutscene_song_change(const char *track);

/* ==================================================================== */
/* W122-A4: THE DRIVER-SEMANTICS WALK — the engine's switch replay.       */
/* One tick: the ENTRY one-shots (the charaStates/spawns/sfxCalls at the */
/* step — the engine's stateStep==0 gate, model.h:146-150), the         */
/* immediate fall-throughs (stepInc), then the per-tick gates in the     */
/* engine's own case-body order (msg -> timer -> awaitAnim -> wait ->    */
/* fade -> audioGate -> crossfade); whichever completes advances the      */
/* step (ONE advance per tick + the fall-through chain — the engine can  */
/* double-advance on exact-collision ticks; the single-advance form is   */
/* the deterministic observed law).                                     */
/* F13's honest note: the ONE-ADVANCE-PER-TICK form is the PoC's own     */
/* deterministic approximation of the engine's per-tick case dispatch:   */
/* the engine's `SysWork_StateStepIncrement(0)` at a case's end makes   */
/* the NEXT case run within the SAME tick (the fall-through law the      */
/* walk's `continue` models), and TWO gate completions in one tick      */
/* (e.g. a WaitTimer expiring the same tick a capped timer row's         */
/* autoAdvance fires) advance TWICE in the engine; the walk advances    */
/* once (each `continue` re-enters the loop and the next gate can fire   */
/* in the same tick — the practical difference is one tick at the        */
/* collision instants only, below the audio dump's cadence).             */
/* W127/F3: every lookup keys (fnGroup, step) — the sequential sub-      */
/* drivers' own graphs; the group END hands off to the next group's      */
/* step 0 (the SysWork_StateSetNext hand-off).                           */
/* ==================================================================== */
/* W161-F3: the timer value AFTER this tick's Event_CutsceneTimerAdvance
 * (block (b) below), without mutating p. The message's `timer >= Q12(x)`
 * guard is evaluated after the advance in the engine's case body
 * (map6_s04_2.c:2578-2581), so the message gate reads this preview. The
 * three branches mirror block (b) exactly: the hand-written MIN advance,
 * the from-clamp-up, and the rate advance with the optional cap clamp. */
static const Sh1DmsSemTimer *sem_timer_at(const Sh1DmsPlayer *p, int step);
static int32_t sem_timer_after_advance(const Sh1DmsPlayer *p, int step,
                                       double dt) {
    const Sh1DmsSemTimer *t = sem_timer_at(p, step);
    if (!t) return p->timerQ12;
    int32_t adv = DMS_Q12_MULT_PRECISE(DMS_DT_Q12(dt), t->rateQ12);
    if (t->handMin) {
        int32_t nt = p->timerQ12 + adv;
        return nt < t->capQ12 ? nt : t->capQ12;
    }
    if (p->timerQ12 < t->fromQ12) return t->fromQ12;
    int32_t nt = p->timerQ12 + adv;
    if (nt > t->capQ12 && t->clamp) return t->capQ12;
    return nt;
}

/* W183-F4: THE SAME-FN BRANCH PAIR — two msg rows at the same (fnGroup,
 * step) whose site lives in the SAME driver fn are the same case body's
 * if/else sites (GARAGE1 case 28: `if (flags 396 && 397 && 398)
 * Event_DisplayMapMsg(38) else Event_DisplayMapMsg(44)`,
 * map5_s03_2.c:510-522). The headless default replays every savegame
 * flag FALSE, so the TRUE-branch row (the if-body, extracted FIRST in
 * source order) is rejected and the ELSE-side row — the LAST row of the
 * pair — fires, exactly the engine's own branch. Rows of DIFFERENT fns
 * at the same step are the dual-overlay twins (NURSE1's s01/s02 rows
 * share fnGroup 0 through fnGroup consolidation but live in different
 * driver fns) — the booted overlay's row (the first) stands, the
 * pre-W183 law. Rows without a fn (the compiled fallback's "") keep the
 * first-row pick (the fallback carries no fn — the documented
 * first-row divergence there). */
static const Sh1DmsSemMsg *sem_msg_at(const Sh1DmsPlayer *p, int step) {
    const Sh1DmsSemMsg *hit = NULL;
    for (int i = 0; i < p->semMsgsN; i++) {
        if (p->semMsgs[i].fnGroup != p->semFnIdx ||
            p->semMsgs[i].step != step) continue;
        if (!hit) { hit = &p->semMsgs[i]; continue; }
        if (hit->fn[0] && p->semMsgs[i].fn[0] &&
            !strcmp(p->semMsgs[i].fn, hit->fn))
            hit = &p->semMsgs[i];   /* the pair's else side (last in src) */
    }
    return hit;
}
/* W183-F4: THE DEFERRED POST-COMPLETION JUMP — the engine's
 * `g_SysWork.sysStateSteps[0] != N`-guarded StateStepSet behind a case
 * body's own Event_DisplayMapMsg (GARAGE1 case 6, map5_s03_2.c:374-381)
 * fires on the message's FINISH tick — the tick the plain form's
 * SelectEntry0 advance (events_util.c:185-206: Event_SysStateStepIncrement
 * -> game.h:448-468 sysStateSteps[0]++) has ALREADY moved the step past
 * N, making the guard's first component TRUE. Called from the msg gate's
 * two FINISH paths (the timer-armed FINISH and the W103-A input-advance
 * take — the engine's skip path lands the same SelectEntry0) right after
 * their own `p->semStep = step + 1`, exactly the engine's own body order
 * (the helper's increment, THEN the guarded stepSet). */
static void sem_msg_completion_jump(Sh1DmsPlayer *p, int step) {
    for (int i = 0; i < p->semJumpsN; i++) {
        if (p->semJumps[i].fnGroup != p->semFnIdx) continue;
        if (p->semJumps[i].step != step) continue;
        if (p->semJumps[i].guard == 0) continue;   /* the entry class */
        if (p->semJumps[i].guard >= 5) continue;    /* the counter stage */
        if (!sem_msg_at(p, step)) continue;         /* only the msg sites */
        if (!sem_guard_pass(p->semJumps[i].guard)) continue;
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: the post-completion "
                   "SysWork_StateStepSet(0, %d) — the message helper "
                   "advanced the step (the `steps != %d` guard, "
                   "map5_s03_2.c:374-381 + events_util.c:185-206)\n",
                   step, p->semJumps[i].target, step);
        p->semStep = p->semJumps[i].target;
        return;   /* the engine's StateStepSet re-points once, the tick's
                   * own case break ends it */
    }
}
static const Sh1DmsSemTimer *sem_timer_at(const Sh1DmsPlayer *p, int step) {
    for (int i = 0; i < p->semTimersN; i++)
        if (p->semTimers[i].fnGroup == p->semFnIdx &&
            p->semTimers[i].step == step) return &p->semTimers[i];
    return NULL;
}
/* W217-F2: the standalone MAX lift row at the step (NULL = none) */
static const Sh1DmsSemTimerMax *sem_timer_max_at(const Sh1DmsPlayer *p,
                                                 int step) {
    for (int i = 0; i < p->semTimerMaxesN; i++)
        if (p->semTimerMaxes[i].fnGroup == p->semFnIdx &&
            p->semTimerMaxes[i].step == step) return &p->semTimerMaxes[i];
    return NULL;
}
/* W187: KITCHEN1's own clock row at the step (NULL = none) */
static const Sh1DmsSemAnimTimer *sem_animtimer_at(const Sh1DmsPlayer *p,
                                                  int step) {
    for (int i = 0; i < p->semAnimTimersN; i++)
        if (p->semAnimTimers[i].fnGroup == p->semFnIdx &&
            p->semAnimTimers[i].step == step) return &p->semAnimTimers[i];
    return NULL;
}
static const Sh1DmsSemWait *sem_wait_at(const Sh1DmsPlayer *p, int step) {
    for (int i = 0; i < p->semWaitsN; i++)
        if (p->semWaits[i].fnGroup == p->semFnIdx &&
            p->semWaits[i].step == step) return &p->semWaits[i];
    return NULL;
}
static const Sh1DmsSemFade *sem_fade_at(const Sh1DmsPlayer *p, int step) {
    for (int i = 0; i < p->semFadesN; i++)
        if (p->semFades[i].fnGroup == p->semFnIdx &&
            p->semFades[i].step == step) return &p->semFades[i];
    return NULL;
}
/* W152: the step's control-flow verdict (1 = the case falls through to
 * the next sequential case the same tick, 0 = a `break` ends the tick,
 * -1 = no row — the walk's fallback). */
static int sem_falls_at(const Sh1DmsPlayer *p, int step) {
    for (int i = 0; i < p->semFallsN; i++)
        if (p->semFalls[i].fnGroup == p->semFnIdx &&
            p->semFalls[i].step == step) return p->semFalls[i].falls;
    return -1;
}
/* W127: the step's AUDIO GATE row (NULL = none) */
static const Sh1DmsSemAudioGate *sem_agate_at(const Sh1DmsPlayer *p,
                                              int step) {
    for (int i = 0; i < p->semAGatesN; i++)
        if (p->semAGates[i].fnGroup == p->semFnIdx &&
            p->semAGates[i].step == step) return &p->semAGates[i];
    return NULL;
}
/* W127/F8: the step's AWAIT-ANIM row (NULL = none) */
static const Sh1DmsSemAwait *sem_await_at(const Sh1DmsPlayer *p,
                                          int step) {
    for (int i = 0; i < p->semAwaitsN; i++)
        if (p->semAwaits[i].fnGroup == p->semFnIdx &&
            p->semAwaits[i].step == step) return &p->semAwaits[i];
    return NULL;
}
static int sem_step_in(const Sh1DmsPlayer *p,
                       const Sh1DmsSemStepRow *list, int n, int v) {
    for (int i = 0; i < n; i++)
        if (list[i].fnGroup == p->semFnIdx && list[i].step == v) return 1;
    return 0;
}
/* W189: is THIS (fnGroup, step) a GATED stepReset row? — the reset sits
 * INSIDE a condition the case body re-tests every tick (HALLWAY case 10:
 * the timer_C6 cap test, map7_s02_2.c:2197-2203), so the terminal check
 * must NOT end the walk at step entry: the case body's own gate fires
 * the reset on its own crossing (the timer_C6 block's W169
 * firesStepReset path). The ungated rows stay the immediate END (the
 * engine's `case N: SysWork_StateStepReset(); break;` — steps[0] is
 * NO_VALUE the very tick the case runs, the default clause next). */
static int sem_step_gated(const Sh1DmsPlayer *p,
                          const Sh1DmsSemStepRow *list, int n, int v) {
    for (int i = 0; i < n; i++)
        if (list[i].fnGroup == p->semFnIdx && list[i].step == v)
            return list[i].gated;
    return 0;
}
/* W135-A6: the crossfade rows' step match — the SAME (fnGroup, step)
 * law over the cross row list (Sh1DmsSemCross carries the track/law
 * fields the pacing gate does not read). */
static int sem_cross_in(const Sh1DmsPlayer *p, int v) {
    for (int i = 0; i < p->semCrossN; i++)
        if (p->semCross[i].fnGroup == p->semFnIdx &&
            p->semCross[i].step == v) return 1;
    return 0;
}
/* W127/F9: the audioCmd at the cursor — the engine's own READ-PAST law:
 * the u8 cursor indexes STRAIGHT past the array end into the adjacent
 * .data u16s (events_util.c:577-578 — SD_Call(audioCmds[*audioIdx]);
 * NURSE1's 13th page-finish fires audioCmds[12] = 4665 = D_800E1500's
 * first entry). -1 = past the 16-entry window (the honest bound). */
static int sem_audio_at(const Sh1DmsSemMsg *m, int idx) {
    if (idx < 0) return -1;
    if (idx < m->nAudio) return m->audioCmds[idx];
    if (idx < m->nAudio + m->nAdj) return m->adjacent[idx - m->nAudio];
    return -1;
}
/* the fire: one audioCmd per page-Finish (the engine's own law,
 * events_util.c:577 — SD_Call(audioCmds[*audioIdx])). W158: the cmd
 * dispatches through the SD_Call TASK switch (sd_call.c:105-149), NOT
 * straight to the XA fire — the array holds XA ids by design, but the
 * READ-PAST words past its end are raw .data whose task bytes can
 * select real arms (CHRC's cmd 1 -> the mono set; SIP's 3072 ->
 * Sd_LastSfxStop, 768 -> Sd_SetupBgmMidiChannels; HALLWAY's 791/1861
 * likewise) — the direct fire dropped every one. */
static void sem_fire_next(Sh1DmsPlayer *p, const Sh1DmsSemMsg *m) {
    int id = sem_audio_at(m, p->semAudioIdx);
    if (id < 0) return;
    if (p->semAudioIdx >= m->nAudio && getenv("FOGPOC_CUTTRACE"))
        fprintf(stderr, "[cuttrace] the READ-PAST fire: audioCmds[%d] = %d "
                "(the adjacent .data — the engine's own u8 cursor reads "
                "past the array end)\n", p->semAudioIdx, id);
    sh1_audio_sd_call(id);
    p->semAudioIdx++;
}
/* W157: THE SFX ROW DISPATCH — the three engine forms the sfxCalls rows
 * carry: SD_Call(id) (the sd_call.c:105-149 task map, sh1_audio_sd_call);
 * Sd_SfxStop(id) (sd_call.c:658-660 -> Sd_SfxStopStep :663-678, the
 * sh1_audio_sfx_stop sink); Sfx_WithFlagsPlay(id, NULL, Q8_CLAMPED(1.0f),
 * SfxFlag_Mono|SfxFlag_NoDistAtten) (sfx.c:151-202: Mono -> balance
 * Q7(0); NoDistAtten -> adjVol = vol = 255; Sd_SfxPlay(id, 0, ~255 = 0)
 * — the sh1_audio_sfx_play(id, 0, 0) sink). */
static void sem_sfx_dispatch(int form, int sfxId) {
    if (form == 1) sh1_audio_sfx_stop(sfxId);
    else if (form == 2) sh1_audio_sfx_play(sfxId, 0, 0);
    else sh1_audio_sd_call(sfxId);
}
/* W127/F5: the live slot's chara (NULL = the slot is free) */
static const char *sem_slot_chara(const Sh1DmsPlayer *p, int slot) {
    if (slot < 0 || slot >= SH1_DMS_SEM_SLOTS) return NULL;
    return p->semSlots[slot][0] ? p->semSlots[slot] : NULL;
}

/* W160-F6: the ModelAnim_StatusIncrement(&NPC_CHARA(n).model.anim) row
 * (map6_s04_2.c:2554, AMUSE1 case 12): the slot's chara gets the engine's
 * anim->status++ (model.h:157-160) — status only, no time seed. */
static void sem_status_inc(const Sh1DmsPlayer *p, int step, int npc) {
    if (npc < 0 || npc >= SH1_DMS_SEM_SLOTS) return;
    const char *chara = sem_slot_chara(p, npc);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: ModelAnim_StatusIncrement(&NPC_CHARA(%d).model.anim) — %s\n", step, npc,
               chara ? chara : "no chara in the slot");
    if (chara) sh1_anm_npc_status_increment(chara);
}

/* W174: the ModelAnim_StatusDecrement(&NPC_CHARA(n).model.anim) row
 * (map5_s02_2.c:606, POOL1 case 12): the slot's chara gets the engine's
 * anim->status-- (model.h:166-169) — status only, no time seed. */
static void sem_status_dec(const Sh1DmsPlayer *p, int step, int npc) {
    if (npc < 0 || npc >= SH1_DMS_SEM_SLOTS) return;
    const char *chara = sem_slot_chara(p, npc);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: ModelAnim_StatusDecrement(&NPC_CHARA(%d).model.anim) — %s\n", step, npc,
               chara ? chara : "no chara in the slot");
    if (chara) sh1_anm_npc_status_decrement(chara);
}

/* W137: HARRY'S STATES. A SetState on the player changes PLAYER_EXTRA().state
 * at its step (Player_AnimStateSet, player.c:597-629); the overlay's
 * sharedFunc_800CDAA8_0_s02 runs that state's case on the same tick and
 * writes the status once (k_playerStateMap; -1 = it writes nothing). */
static int sem_is_drv(const Sh1DmsPlayer *p, const char *name, int fnGroup) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    return cd && fnGroup == p->semFnIdx && !strcmp(name, cd->name);
}

/* the map ANM his states play, HB_M<map>.ANM (NULL = none of them needs it) */
static const char *sem_player_map_anm(const Sh1DmsPlayer *p) {
    for (int i = 0; k_playerStateMap[i].name; i++)
        if (k_playerStateMap[i].status >= 76 &&
            sem_is_drv(p, k_playerStateMap[i].name, k_playerStateMap[i].fnGroup))
            return k_playerStateMap[i].mapAnm;
    return NULL;
}

static void sem_player_write(Sh1DmsPlayer *p, int step, int status, int pose) {
    if (getenv("FOGPOC_CUTTRACE"))
        printf("[cuttrace] step %d: the player's status %d%s\n", step, status,
               pose ? " (the idle pose)" : "");
    p->semPlStatus = status;
    p->semPlNew = pose ? 2 : 1;
}

static void sem_player_state(Sh1DmsPlayer *p, int step, int state) {
    p->semPlState = state;
    p->semPlReset = p->semPlNext = 0;   /* g_Player_AnimResetRequest = false, :607 */
    for (int i = 0; k_playerStateMap[i].name; i++)
        if (k_playerStateMap[i].state == state && k_playerStateMap[i].status >= 0 &&
            sem_is_drv(p, k_playerStateMap[i].name, k_playerStateMap[i].fnGroup)) {
            sem_player_write(p, step, k_playerStateMap[i].status, 0);
            return;
        }
}

/* W181-S7: THE ARM-TIME FREEZE FIRE. The engine's freeze law is the
 * DRIVER's own case-0 row: every Player_ControlFreeze() call site in
 * the corpus sits at the driver's case 0 (k_playerControlCalls' kind-0
 * rows are ALL step 0 — e.g. HALLWAY map7_s02_2.c:2108, OPEN
 * map0_s00_2.c:108), and its anim effect is
 * Player_ExtraStateSet(PlayerState_Reset) (player.c:266) + the frozen
 * updater's one-shot Idle write (sharedFunc_800CDAA8_0_s02's Reset
 * case: Model_AnimStatusSet(&player->model, HarryAnim_Idle, false) =
 * status 52, sharedFunc_800CDAA8_0_s02.h:292-315 — every map defines
 * HAS_PlayerState_Reset, :74-77 "All maps have 52").
 *
 * The port armed the hero on the chara-add DEFAULT WALK
 * (sh1_anm.c:2944-2946) and the freeze row fired ONLY under the armed
 * semantics walk (sem_enter_step -> sem_player_calls, :5331-5334/:5480
 * — the walk's step-0 one-shot). A boot with no walk (no compiled
 * entry: the un-armed case, e.g. OPEN's dedicated s_openDriver path)
 * walked the DMS track with the status stuck on the WalkForward loop
 * (packed 4->5, sh1_anm.c:646-647) for the whole cutscene — the
 * "HERO plays the default walking animation" bug. Firing the SAME
 * row's write at the ARM (cutscene_arm_loaded / cutscene_rewind ->
 * sh1_dms_driver_attach, the case-0 equivalent) makes the freeze law
 * hold for EVERY driver — armed or not; the armed walk's own step-0
 * fire still follows on the first tick (the same write, idempotent).
 * Drivers WITHOUT a kind-0 row (NURSE2 func_800D7A60 — its case 0
 * never calls Player_ControlFreeze, map7_s01_2.c:411-435; AQSH1
 * func_800D2408, map4_s01_2.c:373-394; the END* per-file rows — the
 * chain master froze before the segment, map7_s03_3.c:5272) keep the
 * engine's own no-freeze law: NO write at the arm. */
static void sem_player_freeze_arm_fire(Sh1DmsPlayer *p, const char *base) {
    int hasFreeze = 0;
    for (int i = 0; k_playerControlCalls[i].name; i++) {
        const Sh1PlayerCallRow *r = &k_playerControlCalls[i];
        if (r->kind != 0 || strcmp(r->name, base)) continue;
        hasFreeze = 1;   /* every kind-0 row is step 0 — the case-0 law */
        break;
    }
    if (!hasFreeze) return;
    /* Player_ExtraStateSet(PlayerState_Reset) (player.h:508-517) + the
     * driver's own k_playerStateMap state-52 row (the {name, 0, 52, 52}
     * direct rows, one per driver) — the same resolution the walk's
     * kind-0 fire takes (sem_player_calls -> sem_player_state(p, step,
     * 52)), by name: the un-armed boot has no sem_cdrv entry to match
     * sem_is_drv against. fnGroup 0 = the file's own fn (both AQRM
     * fnGroups' freeze rows write the same 52). */
    p->semPlState = 52;
    p->semPlReset = p->semPlNext = 0;
    for (int i = 0; k_playerStateMap[i].name; i++)
        if (k_playerStateMap[i].state == 52 && k_playerStateMap[i].status >= 0 &&
            k_playerStateMap[i].fnGroup == 0 &&
            !strcmp(k_playerStateMap[i].name, base)) {
            sem_player_write(p, 0, k_playerStateMap[i].status, 0);
            return;
        }
    sem_player_write(p, 0, 52, 0);
}

/* W219-A1: the keyframe-gate pass — a k_playerControlCalls gate=2 row's
 * engine test `player->model.anim.keyframeIdx > N` (PARK-2 CybilDeath
 * cases 4/5, map6_s04_2.c:2349/:2359), polled on the CURRENT player
 * keyframe at the step's own entry. The engine runs the same test in the
 * same breath (the driver body BEFORE Player_Update — the W187 tick-order
 * law — so a pending SetState write has NOT landed yet: the read is the
 * RUNNING anim's keyframe, exactly the engine's own channel). No
 * companion row = the gate never passes (the honest refuse). */
static int sem_player_kf_gate_pass(const Sh1PlayerCallRow *r) {
    for (int i = 0; k_playerKfGates[i].name; i++) {
        const Sh1PlayerKfGateRow *g = &k_playerKfGates[i];
        if (g->step != r->step || g->fnGroup != r->fnGroup ||
            strcmp(g->name, r->name)) continue;
        int kf = sh1_anm_player_keyframe();
        int pass = kf > g->kf;
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: PLAYER AnimLock kf gate — kf %d %s "
                   "%d (the engine's own case-body test, "
                   "map6_s04_2.c:2349)%s\n", r->step, kf,
                   pass ? ">" : "<=", g->kf,
                   pass ? "" : " — the if-body not taken");
        return pass;
    }
    return 0;
}

/* the calls that change his state without a SetState (k_playerControlCalls):
 * once at the step's entry, or (AnimReset) on every tick of the step. 0 = none */
static int sem_player_calls(Sh1DmsPlayer *p, int step, int everyTick) {
    int n = 0;
    for (int i = 0; k_playerControlCalls[i].name; i++) {
        const Sh1PlayerCallRow *r = &k_playerControlCalls[i];
        if (r->step != step || (r->kind == 1) != everyTick || !sem_is_drv(p, r->name, r->fnGroup))
            continue;
        /* W190: a GATED (kind 1) lock/unlock row (the call sits inside
         * the case body's own if-block) fires at the block's own
         * crossing — the wait fire (sem_player_gate_fire) owns it; the
         * entry fire skips it. Kinds 0-3 keep the entry law (their gate
         * is recorded only — OPEN's skip-steered default pair, UFO5
         * fn0's else unfreeze). W219-A1 (gate 2): the KEYFRAME gate is
         * the engine's own case-body poll — `player->model.anim.
         * keyframeIdx > N` (PARK CybilDeath cases 4/5,
         * map6_s04_2.c:2349/:2359) — read at the step's OWN entry, the
         * same breath the engine runs it in; the unconditional case-6
         * Unlock (gate 0) follows in the same sweep — the engine's own
         * lock-then-unlock breath. */
        if (r->gate == 1 && (r->kind == 4 || r->kind == 5)) continue;
        if (r->gate == 2 && (r->kind == 4 || r->kind == 5) &&
            !sem_player_kf_gate_pass(r))
            continue;
        n++;
        if (r->kind == 0) {                /* Player_ControlFreeze, player.c:266 */
            sem_player_state(p, step, 52);
        } else if (r->kind == 1) {         /* Player_AnimReset, :631 — the engine's
                                              own order runs playerAnimUnlock() FIRST
                                              (events_util.c:158-162: AnimReset =
                                              AnimUnlock + the reset request) */
            sh1_anm_player_set_unlocked(1);
            p->semPlReset = 1;
        } else if (r->kind == 4) {         /* Player_AnimLock, player.c:636-639:
                                              AnimFlag_Unlocked cleared on BOTH
                                              models — Anim_TimestepGet returns 0
                                              (anim.c:17-29): the pose-hold */
            sh1_anm_player_set_unlocked(0);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: PLAYER AnimLock — AnimFlag_Unlocked "
                       "cleared (player.c:638) — the pose-hold\n", step);
        } else if (r->kind == 5) {         /* Player_AnimUnlock, player.c:646-649 */
            sh1_anm_player_set_unlocked(1);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: PLAYER AnimUnlock — AnimFlag_Unlocked "
                       "set (player.c:648)\n", step);
        } else {                           /* Player_ControlUnfreeze, :295-324 — the
                                              shared tail's own Player_AnimFlagsSet(
                                              AnimFlag_Unlocked) at :361 */
            sh1_anm_player_set_unlocked(1);
            sem_player_state(p, step, 0);
            sem_player_write(p, step, r->kind == 3 ? 53 : 52, r->kind == 3);
        }
    }
    return n;
}

/* W190: the GATED lock/unlock fire — a k_playerControlCalls kind-4/5 row
 * whose call sits inside the case body's own if-block fires at the
 * BLOCK's own crossing, not the step entry. The corpus form: HIDDEN1
 * case 6 (map7_s02_2.c:2015-2021) — the D_800E9EDC decay (0.5/s from
 * Q12(1.0), seeded at case 0, :1815) crosses below 0 and the SAME
 * breath runs SysWork_StateStepIncrement(0), EventFlag_551 and the
 * AnimLock. FIRED FROM sem_leave_step (the any-advance choke point):
 * whatever moves the walk off the step IS the crossing — the wait
 * row's completion on the fresh tables, or any other advance family
 * on the older embed sources (the V2 live repro: the stale
 * pre-v33.216 room-GLB embed advances step 6 via its stepInc row,
 * with no wait at 6 — the single-hook wait form never fired there). */
static void sem_player_gate_fire(Sh1DmsPlayer *p, int step) {
    for (int i = 0; k_playerControlCalls[i].name; i++) {
        const Sh1PlayerCallRow *r = &k_playerControlCalls[i];
        /* W219-A1: gate 2 is the ENTRY keyframe poll's class
         * (sem_player_calls) — the leave fire stays the W190 gate-1
         * class only. */
        if (r->step != step || r->gate != 1 || (r->kind != 4 && r->kind != 5) ||
            !sem_is_drv(p, r->name, r->fnGroup))
            continue;
        sh1_anm_player_set_unlocked(r->kind == 4 ? 0 : 1);
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: PLAYER %s — the gated fire at the "
                   "block's own crossing (map7_s02_2.c:2015-2021's law)\n",
                   step, r->kind == 4 ? "AnimLock" : "AnimUnlock");
    }
}

/* W175: the armed driver's own default-clause unfreeze form (the
 * k_playerControlCalls step==-1 row): 3 = Player_ControlUnfreeze(true)
 * (the direct idle write, player.c:305-319), 2 = (false) (player.c:321
 * -> Player_ExtraStateSet(None) - the same-tick normal control's
 * natural idle, the eng NURSE2 tick-693 st52 write), 0 = the driver's
 * default clause unfreezes nothing (NURSE1/KITCHEN1/LAST3/LAST4 - the
 * player keeps his cutscene animation). The sem_end END log prints
 * THIS, never a generic form. */
static int sem_player_unfreeze_kind(const Sh1DmsPlayer *p) {
    int kind = 0;
    for (int i = 0; k_playerControlCalls[i].name; i++) {
        const Sh1PlayerCallRow *r = &k_playerControlCalls[i];
        if (r->step != -1 || (r->kind != 2 && r->kind != 3) ||
            !sem_is_drv(p, r->name, r->fnGroup))
            continue;
        kind = r->kind;   /* the driver's own row wins */
    }
    return kind;
}

/* the player's half of the tick, before the animation update: the status to
 * write (-1 = none). *steps = 0: no driver semantics AND no pending freeze
 * write — the timer rows stand (W181-S7: a pending write — the arm fire —
 * is consumed on the step channel even un-armed; the freeze is the driver's
 * case-0 row, not a DMS row). */
int sh1_dms_player_step_status(Sh1DmsPlayer *p, int keyframeIdx, int *steps, int *pose) {
    *steps = sem_cdrv(p) && (p->semMsgsN > 0 || p->semTimersN > 0 || p->semStatesN > 0);
    if (!*steps) {
        /* W181-S7: the freeze/idle rows (k_playerControlCalls) fire for
         * EVERY driver — armed or not (the engine's freeze is the
         * driver's own case-0 row, player.c:245-266; the arm fire
         * sem_player_freeze_arm_fire latches the same pending one-shot
         * write the armed walk's step-0 fire produces). A pending write
         * is consumed on the STEP channel even when the walk is not
         * armed; the timer rows keep owning the ongoing timeline once
         * the write lands (sh1_dms_driver_anim_state below). */
        if (!p->semPlNew) return -1;
        *steps = 1;
        *pose = p->semPlNew == 2;
        p->semPlNew = 0;
        return p->semPlStatus;
    }
    if (p->semPlNext && !p->semPlNew) sem_player_state(p, p->semAtStep, p->semPlNext);
    /* what the running case leaves for the next tick: Player_AnimStateReset
     * grants a reset (player.h:569), a state may pass itself on */
    p->semPlNext = p->semPlReset ? 52 : 0;
    p->semPlReset = 0;
    for (int i = 0; k_playerStateNext[i].name; i++)
        if (k_playerStateNext[i].state == p->semPlState && k_playerStateNext[i].keyframe == keyframeIdx &&
            sem_is_drv(p, k_playerStateNext[i].name, k_playerStateNext[i].fnGroup))
            p->semPlNext = k_playerStateNext[i].next;
    if (!p->semPlNew) return -1;
    *pose = p->semPlNew == 2;
    p->semPlNew = 0;
    return p->semPlStatus;
}

/* the SetState application — the engine's write: Chara_AnimStateSet
 * (chara_util.c:58-66 — the CONTROL state + model.stateStep = 0, the
 * one-shot gate). W127/F5: NPCn resolves through THE SLOT TABLE (the
 * engine's NPC_CHARA(n) = g_SysWork.npcs[n], chara.h:39 — filled by the
 * spawn timeline + the dmsReads seeds) — the DMS roster order stays the
 * documented FALLBACK only (the old law). The chara's OWN controller maps
 * the control state to the anim (k_npcStateMap). */
/* W206: the state-map row's seedFrom for a fired SetState (the fc48
 * split — Model_AnimStatusKeyframeSet sites seed, plain Set sites do
 * not; -1 = the status-only write). */
static int npc_state_map_seed_from(const char *charaName, int state) {
    for (int t = 0; t < K_NPC_STATE_MAP_N; t++)
        if (!strcmp(k_npcStateMap[t].chara, charaName) &&
            k_npcStateMap[t].control == state)
            return k_npcStateMap[t].seedFrom;
    return -1;
}

/* W206: THE NPC ANIM LOCK/UNLOCK ROWS — the corpus's 13 NPC-targeted
 * CharaAnimCmd_AnimLock/Unlock rows (Event_CharaAnimCmdExecute,
 * events_util.c:135-155 -> Chara_AnimLock/Unlock, chara_util.c:72-85).
 * W219-A1: the func_800E2950 pair (PARK's fnGroup 4 — the fn plays NO
 * DMS, the PR #1117 law re-verified by W219-A1, but it joined the corpus
 * via room_cutscene_table.json's 5th PARK row) lands below. W212: the AQRM fn1
 * (func_800D3420, the aquarium-door continuation — Cybil at NPC0,
 * #define cybilChara &NPC_CHARA(0) map4_s01_2.c:361) and HP1F03 fn0
 * (func_800D0CF8 — Kaufmann at NPC0, g_SysWork.npcs) pairs join the
 * four W206 rows. lock=1 clears AnimFlag_Unlocked (the timestep-0
 * pose freeze), lock=0 restores. */
typedef struct { const char *cut; int16_t step, fnGroup; uint8_t lock; } Sh1SemCNpcAnimLock;
static const Sh1SemCNpcAnimLock k_semCNpcAnimLocks[] = {
    { "HSPTL5",  2, 0, 1 },  /* map4_s04_2.c:498  (Lisa, NPC0) */
    { "HSPTL5",  3, 0, 0 },  /* map4_s04_2.c:503 */
    { "LAST12",  2, 0, 1 },  /* map7_s03_3.c:5753 (EndingCybil, NPC0, the prelude fn) */
    { "LAST12",  4, 0, 0 },  /* map7_s03_3.c:5761 */
    /* W212: the AQRM continuation's Cybil pose-freeze windows — the
     * aquarium-door cutscene's fn1 (func_800D3420): the step-12 lock
     * holds her frozen through the 1.0s wait (the step-13 unlock), the
     * step-22 lock through the fade + 0.3s wait (the step-24 unlock). */
    { "AQRM",   12, 1, 1 },  /* map4_s01_2.c:969  (Cybil, NPC0, fn1) */
    { "AQRM",   13, 1, 0 },  /* map4_s01_2.c:974 */
    { "AQRM",   22, 1, 1 },  /* map4_s01_2.c:1019 */
    { "AQRM",   24, 1, 0 },  /* map4_s01_2.c:1029 */
    /* W212: HP1F03's Kaufmann freeze (the fn0's own case-2/3 pair). */
    { "HP1F03",  2, 0, 1 },  /* map3_s00_2.c:177  (Kaufmann, NPC0) */
    { "HP1F03",  3, 0, 0 },  /* map3_s00_2.c:182 */
    /* W219-A1: PARK fn4 (func_800E2950, the overlay's 5th PARK map event,
     * map_events.c:77-86 eventParam 6) — the NPC0 (MSB/Cybil) pose-freeze
     * pair: case 1 locks her through the 1.0 s wait, case 2 unlocks before
     * the case-3 AwaitAnimEnd. */
    { "PARK",    1, 4, 1 },  /* map6_s04_2.c:2263 (Cybil, NPC0, fn4) */
    { "PARK",    2, 4, 0 },  /* map6_s04_2.c:2268 */
    /* W204-F1: AMUSE1's default clause — Chara_AnimReset(&NPC_CHARA(0),
     * false) (map6_s04_2.c:2666, the ONLY in-corpus NPC AnimReset site;
     * chara_util.c:38-56). The engine writes field_F4 = 1, then the
     * cond=false arm controlState = 0 + model.stateStep = 0, then always
     * flags |= AnimFlag_Unlocked. The port's DMS-sample NPC model carries
     * NONE of the controller fields (field_F4/controlState/stateStep —
     * the honest limit: the writes land on the engine's NPC state
     * machine, which the cutscene player does not run); the portable
     * half IS the Unlocked flag write — this row (lock 0 at step -1,
     * fired from sem_end between the unfreeze and the vcam return, the
     * engine's own :2663->:2666->:2667 order). Observable effect: none
     * in either world — the Parasite is never locked inside AMUSE1 and
     * Chara_ModelCharaIdClear (the clears family's own -1 rows,
     * map6_s04_2.c:2676-:2677) takes the model ten lines later. */
    { "AMUSE1", -1, 0, 0 },  /* map6_s04_2.c:2666 (the Parasite, NPC0 —
                              * Chara_AnimReset's Unlocked half) */
};

static void sem_npcanimlock_fire(Sh1DmsPlayer *p, int step) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd) return;
    for (int i = 0; i < (int)(sizeof(k_semCNpcAnimLocks) /
                             sizeof(k_semCNpcAnimLocks[0])); i++) {
        const Sh1SemCNpcAnimLock *r = &k_semCNpcAnimLocks[i];
        if (strcmp(r->cut, cd->name) != 0 || r->step != step) continue;
        if (r->fnGroup != p->semFnIdx) continue;
        /* the NPC0 slot -> the roster chara (the sem_animflag_fire law) */
        char roster[17][5];
        int n = sh1_dms_chara_roster(p, roster, 16);
        const char *charaName = sem_slot_chara(p, 0);
        if (!charaName) {
            int npcSeen = -1;
            for (int q = 0; q < n && npcSeen < 0; q++) {
                const char *c = sh1_anm_dms_chara_name(roster[q]);
                if (!c || strcmp(c, "Harry") == 0) continue;
                npcSeen++;
                if (npcSeen == 0) charaName = c;
            }
        }
        if (!charaName) {
            fprintf(stderr, "[cutscene] %s step %d: NPC0 "
                    "Chara_Anim%s — the slot has no attributed chara\n",
                    r->cut, step, r->lock ? "Lock" : "Unlock");
            continue;
        }
        sh1_anm_npc_set_unlock(charaName, !r->lock);
        if (sh1_dms_step_trace())
            printf("[cutscene] %s step %d: %s Chara_Anim%s — the NPC "
                    "AnimFlag_Unlocked write (the pose freeze, "
                    "anim.c:22-28)\n", r->cut, step, charaName,
                    r->lock ? "Lock" : "Unlock");
    }
}

/* W207 (ARROWS): THE CONTROLLER-ARM FIRE — the five boss-arm helpers
 * (incubus.c:26-63 + monster_incubator.c:404-428) the ending master and
 * the LAST3/LAST4 case bodies fire on the finale's boss slots. THE LAW
 * (the enemy-controller ARM class, NOT Chara_AnimStateSet): the helper
 * writes the model's OWN controlState + stateStep=0 — or, when the
 * controller is not running yet (controlState == None), the stateStep
 * SEED the boss's own Init promotes (Incubus_Init incubus.c:103-108 /
 * MonsterIncubator_Init monster_incubator.c:457-466). The boss's OWN
 * Update switch (Incubus_Update incubus.c:1036-1061 -> func_800DEC74
 * :855-906) then maps the control word to the anim status every tick:
 * control 2 -> func_800DDDB0 (:210-217) writes the RAW
 * model.anim.status = ANIM_STATUS(IncubusAnim_1, false) = 2; control 3
 * -> func_800DDDD8 (:219-231) writes ANIM_STATUS(IncubusAnim_2, false)
 * = 4; control 10 (func_800DD9D4's arm) hands straight to control 11
 * with NO anim write (func_800DEA54 :760-767 — the honest no-map); the
 * incubator's 2/4 (func_800E0528 :819-846 / func_800DFEF0 :554-567)
 * write no anim at entry either (its anim rides the Init's
 * Chara_AnimSet seed, monster_incubator.c:468). The RAW status writes
 * are NOT the Model_AnimStatus*Set macros (model.h:129-151) — so the
 * port fires the status WITHOUT the fc48 time/keyframe seed (the
 * #1077/W206 split: the seed only at KeyframeSet sites; incubus.c has
 * none). The CONTROL half lands unconditionally
 * (sh1_anm_npc_set_control_state — the W187 law: the word the NPC
 * controllers' SFX gates gate on). The row's chara is the HELPER's own
 * controller family (the engine's NPC_CHARA(n) slot held it — the row
 * re-attributes the slot so the later rows resolve the same chara). */
static void sem_charaarm_fire(Sh1DmsPlayer *p, int step,
                              const Sh1SemCCharaArm *r) {
    int slot = -1;
    if (!strncmp(r->target, "NPC", 3))
        slot = atoi(r->target + 3);
    /* the slot re-attribution — the engine's NPC_CHARA(n) IS this
     * chara at the arm (func_800E9444 spawned it there, or the master's
     * case-8 skip-path spawn; the walk's roster fallback may hold a
     * different name — the row's family is the engine's truth) */
    if (slot >= 0 && slot < SH1_DMS_SEM_SLOTS)
        snprintf(p->semSlots[slot], sizeof(p->semSlots[0]), "%s",
                 r->chara);
    /* 1. THE CONTROL HALF — unconditional (incubus.c:30/:43/:56,
     * monster_incubator.c:408/:421) */
    sh1_anm_npc_set_control_state(r->chara, r->control);
    /* 2. THE STATUS HALF — the controller's OWN state-entry anim write
     * (status >= 0), the RAW status-only form: no fc48 seed (incubus.c
     * :214/:227 — the direct anim.status assignments) */
    if (r->status >= 0)
        sh1_anm_npc_set_status_seed(r->chara, r->status, -1);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: %s CONTROLLER-ARM %s — the control "
               "write %d + %s (the boss's own Update switch maps it; "
               "%s)%s\n",
               step, r->target, r->chara, r->control,
               r->status >= 0 ? "the state-entry anim status" :
               "NO state-entry anim (the honest no-map — the controller "
               "hands on / the runtime owns it)",
               r->status >= 0 ? "status-only, no fc48 seed" :
               "incubus.c:760-767 / monster_incubator.c:554-567,:819-846",
               "");
}

static void sem_setstate_apply(Sh1DmsPlayer *p, int step, const char *target,
                               int state) {
    if (strncmp(target, "NPC", 3) == 0) {
        int slot = atoi(target + 3);
        const char *charaName = sem_slot_chara(p, slot);
        /* the FALLBACK: the DMS roster's n-th non-player entry (the
         * pre-W127 law — only for slots with NO attribution data) */
        if (!charaName) {
            char roster[17][5];
            int n = sh1_dms_chara_roster(p, roster, 16);
            int npcSeen = -1;
            for (int r = 0; r < n && npcSeen < slot; r++) {
                const char *c = sh1_anm_dms_chara_name(roster[r]);
                if (!c || strcmp(c, "Harry") == 0)
                    continue;         /* the player's own entry */
                npcSeen++;
                if (npcSeen == slot)
                    charaName = c;
            }
        }
        int mapped = -1;
        const char *cite = NULL;
        /* W187: THE CONTROL-STATE WRITE — Chara_AnimStateSet's OWN first
         * half (chara_util.c:63 `properties.npc.controlState = control-
         * State`): the word lands UNCONDITIONALLY, whether or not the
         * controller maps the state to a static anim (the no-map row is
         * the STATUS half's own honest print-only). The NPC controllers'
         * per-frame SFX switches (Npc_SfxPlay's callers, dahlia.c:354
         * et al) gate on this word — the #896 law table's consumer. */
        if (charaName)
            sh1_anm_npc_set_control_state(charaName, state);
        /* W207 (the spawnmap/twin salvage): THE INCUBATOR-FAMILY TWIN
         * RESOLUTION — the engine dispatches the NPC slot through
         * charaUpdateFuncs[charaId] (npc_main.c:356), and
         * Chara_Incubator's slot (charaId 36, MAR.ILM — the port's
         * "Incubator"/"MonsterIncubator" identity rows of the same host)
         * carries WHICHEVER twin the last func_800E9498/func_800E94AC
         * armed (map7_s03_3.c:8092-8100; the default is the incubator
         * twin, map7_s03/header.c:152). The state-map consult follows
         * the ENGINE's controller, not the slot's attribution: the
         * monster twin (monster_incubator.c) has NO anim rows at all
         * (the dispatch :848-875's Control 1..6 write nothing — the only
         * anim write is Init's Chara_AnimSet at :468), so a post-swap
         * MAR SetState is the honest no-map; the restored incubator
         * twin (incubator.c:55-77, func_800D3E18) answers through the
         * k_npcStateMap "Incubator" rows — the LAST5 fn1 case-0 restore
         * (:7096) arms exactly this twin three lines before the MAR
         * SetState 3 (:7099), so that row resolves IncubatorAnim_1
         * (packed status 2) like the engine's own IncubatorControl_3. */
        const char *mapChara = charaName;
        if (charaName && (!strcmp(charaName, "Incubator") ||
                          !strcmp(charaName, "MonsterIncubator"))) {
            mapChara = p->semCtrlTwinMonster ? "MonsterIncubator"
                                             : "Incubator";
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: %s SetState %d — the twin "
                       "resolution: charaUpdateFuncs[Chara_Incubator] "
                       "is the %s twin, the controller map consults "
                       "\"%s\" (map7_s03_3.c:8092-8100)\n", step, target,
                       state, p->semCtrlTwinMonster ? "MonsterIncubator"
                                                    : "Incubator",
                       mapChara);
        }
        /* W123's k_npcStateMap FIRST, then the W130 supplement (the enemy
         * controllers' rows — the generator's filter gaps); the first hit
         * wins, both tables carry the same (chara, control) -> status law
         * with their own decomp cites. */
        if (mapChara) {
            for (int t = 0; t < K_NPC_STATE_MAP_N; t++)
                if (!strcmp(k_npcStateMap[t].chara, mapChara) &&
                    k_npcStateMap[t].control == state) {
                    mapped = k_npcStateMap[t].status;
                    cite = k_npcStateMap[t].cite;
                    break;
                }
            if (mapped < 0)
                for (int t = 0; t < K_NPC_ENEMY_STATE_MAP_N; t++)
                    if (!strcmp(k_npcEnemyStateMap[t].chara, mapChara) &&
                        k_npcEnemyStateMap[t].control == state) {
                        mapped = k_npcEnemyStateMap[t].status;
                        cite = k_npcEnemyStateMap[t].cite;
                        break;
                    }
        }
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: %s SetState %d (Chara_AnimStateSet,"
               " chara_util.c:58-66 — %s%s%s%s)\n", step, target, state,
               charaName ? "the slot chara is " : "",
               charaName ? charaName : "the slot has no attributed chara",
               mapped >= 0 ? "; the controller map fires below [" :
               (charaName ? "; NO controller map row (the honest "
                "no-map — the controller writes no static anim for the "
                "state: the engine's own runtime owns it)" : ""),
               mapped >= 0 ? (cite ? cite : "") : "");
        if (mapped >= 0)
            sh1_anm_npc_set_status_seed(charaName, mapped, npc_state_map_seed_from(charaName, state));
        else if (charaName)
            LOG_WARN("[cutscene] step %d: %s (%s) SetState %d: "
                    "no controller-map row (k_npcStateMap + the W130 "
                    "supplement) — the print-only law\n",
                    step, target, charaName, state);
    } else {
        sem_player_state(p, step, state);   /* W137 */
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: %s SetState %d (Chara_AnimStateSet,"
               " chara_util.c:58-66 — the anim row via the controller)\n",
               step, target, state);
    }
}

/* W155: THE ANIM-FLAG DRAW GATE — Model_AnimFlagsSet/Clear(&<target>.model,
 * AnimFlag_Visible) (model.h:109-118: `model->anim.flags |= setFlags` /
 * `&= ~clearFlags`). AnimFlag_Visible gates the chara DRAW: the player only
 * `if (player->model.anim.flags & AnimFlag_Visible)`
 * (game_sys_states.c:173-179 — WorldGfx_CharaDraw(Chara_Harry, ...) plus
 * the combat/attack update) and the NPC only
 * `if (curNpc->model.anim.flags & AnimFlag_Visible)`
 * (npc_main.c:362-365). The cutscene drivers hide a chara for a shot:
 * HALLWAY hides the player at step 1 (map7_s02_2.c:2145), SIP hides NPC1 at
 * 26 (map6_s01_2.c:405) and the player at 42 (:490). 8 rows in the corpus
 * (HALLWAY 3, SIP 5) — the walk fires them at their step, the step -1
 * (default-clause) restore rides sem_end. */
/* W234: the NPC-slot name resolve — sem_animflag_fire's own law (the
 * slot map first, then the DMS-roster fallback sem_setstate_apply uses),
 * factored so the step-22 latch's :6020 Alessa Clear resolves the SAME
 * target the row would. */
static const char *sem_animflag_target(Sh1DmsPlayer *p, int slot) {
    const char *charaName = sem_slot_chara(p, slot);
    if (charaName) return charaName;
    char roster[17][5];
    int n = sh1_dms_chara_roster(p, roster, 16);
    int npcSeen = -1;
    for (int q = 0; q < n && npcSeen < slot; q++) {
        const char *c = sh1_anm_dms_chara_name(roster[q]);
        if (!c || strcmp(c, "Harry") == 0)
            continue;               /* the player's own entry */
        npcSeen++;
        if (npcSeen == slot)
            return c;
    }
    return NULL;
}

static void sem_animflag_fire(Sh1DmsPlayer *p, int step) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd) return;
    int fn = p->semFnIdx;
    for (int i = 0; i < cd->nAnimFlags; i++) {
        const Sh1SemCAnimFlag *r = &cd->animFlags[i];
        if (r->fnGroup != fn || r->step != step) continue;
        /* W234: THE STEP-22 LATCH SITE — the engine's Alessa Clear is
         * INSIDE the D_800F481B one-shot (map7_s03_3.c:6019-6024), not
         * a bare case-body row: the step-22 threshold block fires it
         * ONCE at the t>230 crossing (the :6020 write together with the
         * func_800E1788(2) re-arm).  Once the latch stands, this row
         * must not re-fire the write on the ~165-tick step-22 dwell
         * (the W227 VIS report's remainder). */
        if (!r->set && r->step == 22 && r->fnGroup == 1 &&
            strcmp(r->target, "NPC2") == 0 &&
            strcmp(p->semSegDms, "LAST12") == 0 && p->semD800F481B != 0)
            continue;
        if (strncmp(r->target, "NPC", 3) == 0) {
            int slot = atoi(r->target + 3);
            const char *charaName = sem_animflag_target(p, slot);
            if (!charaName) {
                fprintf(stderr, "[cutscene] step %d: %s Model_AnimFlags%s("
                        "AnimFlag_Visible): the slot has no attributed "
                        "chara — the write has no target\n", step,
                        r->target, r->set ? "Set" : "Clear");
                continue;
            }
            sh1_anm_npc_set_visible(charaName, r->set);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: %s Model_AnimFlags%s(%s, "
                       "AnimFlag_Visible) — the chara DRAW gate "
                       "(npc_main.c:362)\n", step, r->target,
                       r->set ? "Set" : "Clear", charaName);
        } else {
            sh1_anm_player_set_visible(r->set);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: PLAYER Model_AnimFlags%s("
                       "AnimFlag_Visible) — the chara DRAW gate "
                       "(game_sys_states.c:173)\n", step,
                       r->set ? "Set" : "Clear");
        }
    }
}

/* W155: THE POSITIONAL SFX — Sfx_WithFlagsPlay(sfxId, &pos, vol, flags)
 * (sfx.c:151-204). sfxCalls[] models SD_Call only, so the 28 positional
 * cutscene SFX (the door family in CHRC / GARAGE1 / HP1F03 / HSPTL5 /
 * HSPTL6 / POOL1, LOCKER's locker-door pair, SIP's two-shot pair, CAFE's
 * and KITCHEN1's) were unmodelled and never played.
 *
 * The engine's listeners: the attenuation is SOURCE-to-PLAYER
 * (sfx.c:122-126, `PLAYER_CHARA().position - pos`) gated by the
 * camera-to-player curve (sfx.c:106-119); the balance is SOURCE-to-CAMERA
 * (sfx.c:168 -> vc_util.c:377-380, `pos - camPos`). In a cutscene
 * PLAYER_CHARA().position IS the DMS HERO entry's own sample (the drivers'
 * Dms_CharacterTransformGet(&PLAYER_CHARA().position, ..., "HERO",
 * g_Cutscene_Timer, ...), e.g. map6_s01_2.c:580) and the camera is the
 * DMS feed's own target. */
static int sh1_dms_camera_targets(const Sh1DmsPlayer *p, int32_t posQ12[3],
                                  int32_t lookQ12[3], int32_t *projOut);

/* W187: THE SFX LISTENER PAIR — the Npc_SfxPlay runtime hook's listener
 * read, the SAME law sem_sfxpos_fire applies (sh1_dms.c:5962-6016): the
 * attenuation listener is the DMS HERO entry's own sample (the engine's
 * PLAYER_CHARA().position in a cutscene IS the drivers'
 * Dms_CharacterTransformGet(&PLAYER_CHARA().position, ..., "HERO", ...)
 * read, e.g. map6_s01_2.c:580) and the balance listener is the DMS
 * feed's camera target (no feed: the player stands in).  Public for
 * sh1_anm.c's anm_npc_sfx_gate (the per-keyframe gate fires inside
 * sh1_chara_tick, where the Sh1DmsPlayer feed is the tick's own arg). */
int sh1_dms_sfx_listeners(const Sh1DmsPlayer *p,
                          int32_t playerQ12[3], int32_t camQ12[3]) {
    if (!p) return 0;
    if (!dms_character_transform_get(playerQ12, (int32_t[3]){0, 0, 0},
                                     "HERO", p->timerQ12, &p->dms)) {
        playerQ12[0] = playerQ12[1] = playerQ12[2] = 0;
    }
    int32_t cl[3];
    int proj = 0;
    if (sh1_dms_camera_targets(p, camQ12, cl, &proj) == 0) {
        camQ12[0] = playerQ12[0];
        camQ12[1] = playerQ12[1];
        camQ12[2] = playerQ12[2];
    }
    return 1;
}

/* W197 (the player-half anim SFX): PLAYER_EXTRA().state as the walk holds
 * it — the sem walk's SetState rows (sem_setstate_apply -> sem_player_
 * state), the freeze fire (sem_player_freeze_arm_fire, the state-52 law)
 * and the unfreeze (-> 0) are its writers.  The func_B8 twin
 * (sharedFunc_800CDAA8_0_s02) switches on this word; the player anim-SFX
 * gate (sh1_anm.c's anm_player_sfx_gate) reads it through this accessor
 * to pick its row.  0 = PlayerState_None (no cutscene state armed). */
int sh1_dms_player_state(const Sh1DmsPlayer *p) {
    return p ? p->semPlState : 0;
}

/* W208: the ONE row fire — shared by the step-entry pass (the once
 * rows) and the cooldown tick (the DRIVR clock re-fires). The listener
 * pair + the dispatch are the W155 law verbatim (the block below).
 * W218: posSource resolves the SOURCE position — the literal class
 * (0) reads the compiled xQ12/yQ12/zQ12; the dynamic classes read
 * LIVE DMS state, the engine's own read at the fire tick:
 *   1 (npcSlot) — &NPC_CHARA(n).position: the engine's pre-switch
 *     feed block writes the slot's pose every tick
 *     (Dms_CharacterTransformGet(&NPC_CHARA(n).position, ..., "NAME",
 *     g_Cutscene_Timer, ...) — AMUSE1's "ICU", map6_s04_2.c:2705;
 *     LAST3's "DARIA", map7_s03_3.c:5201). The port resolves the
 *     slot's entry name from the armed dmsReads rows (the compiled
 *     twin of the same feed block) and samples it at the walk's
 *     timer. A failed sample (no row / no entry in the DMS) fires at
 *     the origin — the SAME zero law the HERO listener applies
 *     (sh1_dms_sfx_listeners).
 *   2 (adoor) — &g_WorldObject_Door.position: fed every tick by the
 *     DMS "ADOOR" entry once the driver's D_800E1671/D_800E9ECD gate
 *     opens at its case 6 (map7_s01_2.c:556-561, the map7_s02 twin
 *     :691-696 — the gate var is set INSIDE case 6, so the engine's
 *     case-6 open fires at the STILL-INIT pose and only the case-8
 *     close sees the fed sample; the port prefers the live sample
 *     and falls back to the compiled xQ12/yQ12/zQ12 = the
 *     WorldObject_Init literal (182.5247, 0.0, -106.064,
 *     map7_s01_2.c:2155) when the entry is absent). */
static void sem_sfxpos_row_fire(Sh1DmsPlayer *p, const Sh1SemCSfxPos *r,
                                int step) {
    double sx, sy, sz;
    if (r->posSource == 1) {            /* &NPC_CHARA(n).position */
        const char *entry = NULL;
        for (int i = 0; i < p->semDmsReadsN; i++) {
            const Sh1DmsSemDmsRead *dr = &p->semDmsReads[i];
            if (dr->npc != r->npcSlot) continue;
            if (dr->fnGroup == p->semFnIdx) { entry = dr->name; break; }
            if (!entry) entry = dr->name;
        }
        int32_t sp[3], srot[3];
        if (entry && dms_character_transform_get(sp, srot, entry,
                                                 p->timerQ12, &p->dms)) {
            sx = sp[0] / 4096.0; sy = sp[1] / 4096.0; sz = sp[2] / 4096.0;
        } else {
            sx = sy = sz = 0.0;         /* the HERO-listener zero law */
        }
    } else if (r->posSource == 2) {     /* &g_WorldObject_Door.position */
        int32_t sp[3], srot[3];
        if (dms_character_transform_get(sp, srot, "ADOOR", p->timerQ12,
                                        &p->dms)) {
            sx = sp[0] / 4096.0; sy = sp[1] / 4096.0; sz = sp[2] / 4096.0;
        } else {
            /* the fallback: the WorldObject_Init literal */
            sx = r->xQ12 / 4096.0; sy = r->yQ12 / 4096.0;
            sz = r->zQ12 / 4096.0;
        }
    } else {
        sx = r->xQ12 / 4096.0;
        sy = r->yQ12 / 4096.0;
        sz = r->zQ12 / 4096.0;
    }
    /* the PLAYER position — the DMS HERO entry's sample at the
     * current timer (the drivers' own read) */
    int32_t pp[3], pr[3];
    if (!dms_character_transform_get(pp, pr, "HERO", p->timerQ12,
                                     &p->dms)) {
        pp[0] = pp[1] = pp[2] = 0;
    }
    /* the CAMERA position — the DMS feed's own target */
    int32_t cp[3], cl[3];
    int proj = 0;
    int haveCam = sh1_dms_camera_targets(p, cp, cl, &proj) != 0;
    if (!haveCam) {                    /* no feed: the player stands in */
        cp[0] = pp[0]; cp[1] = pp[1]; cp[2] = pp[2];
    }
    sh1_audio_sfx_play_at_world(r->sfxId, r->volQ8, sx, sy, sz,
                                pp[0] / 4096.0, pp[1] / 4096.0,
                                pp[2] / 4096.0,
                                cp[0] / 4096.0, cp[1] / 4096.0,
                                cp[2] / 4096.0, r->flags);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: Sfx_WithFlagsPlay(%d, "
               "Q12_VECTOR3(%.3f, %.3f, %.3f), Q8(%d/256), flags %d) "
               "— src %.1f m from the player\n", step, r->sfxId,
               sx, sy, sz, r->volQ8, r->flags,
               sqrt((sx - pp[0] / 4096.0) * (sx - pp[0] / 4096.0) +
                    (sy - pp[1] / 4096.0) * (sy - pp[1] / 4096.0) +
                    (sz - pp[2] / 4096.0) * (sz - pp[2] / 4096.0)));
}

static void sem_sfxpos_fire(Sh1DmsPlayer *p, int step) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd) return;
    int fn = p->semFnIdx;
    for (int i = 0; i < cd->nSfxPoses; i++) {
        const Sh1SemCSfxPos *r = &cd->sfxPoses[i];
        if (r->fnGroup != fn || r->step != step) continue;
        /* W208: the cooldown rows never fire at the step ENTRY — the
         * engine's countdown fires phaseQ12 into the case (the DRIVR
         * clock, map7_s01_2.c:1691-1710: the case-0 seed Q12(0.3f)
         * runs down BEFORE the first fire). sem_sfxpos_tick owns them. */
        if (r->intervalQ12 > 0) continue;
        /* W220: the time-gated rows never fire at the ENTRY either —
         * the engine's stepData accumulator fires them offsetQ12 INTO
         * the step (sem_sfxpos_offset_tick owns them). */
        if (r->offsetQ12 > 0) continue;
        sem_sfxpos_row_fire(p, r, step);
    }
}

/* W208: THE COOLDOWN TICK — the DRIVR clock's own countdown law,
 * VERBATIM (map7_s01_2.c:1691-1704, the map7_s02 twin map7_s02_2.c:
 * 2777-2794):
 *   case 0:  D_800E1690.field_2 = Q12(0.3f);          (the seed)
 *   case 1/2 (every tick the case holds):
 *     if (*var_s0 == 0) { Sfx_WithFlagsPlay(...); *var_s0 = Q12(1.2f); }
 *     else { *var_s0 -= g_DeltaTime; if (*var_s0 < 0) *var_s0 = 0; }
 * The field is the FN's own state: seeded once at the fn's step-0
 * entry (the case-0 write — armed below), carried across the cooldown
 * cases, and only ticked at a step that carries a cooldown row (the
 * engine's cases 1/2; every other case leaves the field untouched).
 * The fire tick is the FIRST tick the field READS 0 — the decrement
 * sequence 1228, 1092, ..., 4, 0 (the < 0 clamp) fires on the NEXT
 * tick, exactly the engine's own tick order. */
static void sem_sfxpos_tick(Sh1DmsPlayer *p, int step, double dt) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd) return;
    int fn = p->semFnIdx;
    const Sh1SemCSfxPos *row = NULL;
    for (int i = 0; i < cd->nSfxPoses; i++) {
        const Sh1SemCSfxPos *r = &cd->sfxPoses[i];
        if (r->fnGroup != fn || r->step != step) continue;
        if (r->intervalQ12 > 0) { row = r; break; }
    }
    if (!row) return;                    /* this step owns no countdown */
    if (!p->semSfxPosAccArmed) {
        /* the fn's case-0 seed (the engine's field write runs ONCE, at
         * the fn's step 0 — the walk arms here on the first cooldown
         * step it enters; the seed value is the row's phaseQ12) */
        p->semSfxPosAccQ12 = row->phaseQ12;
        p->semSfxPosAccArmed = 1;
    }
    int32_t acc = p->semSfxPosAccQ12;
    if (acc == 0) {
        sem_sfxpos_row_fire(p, row, step);
        acc = row->intervalQ12;          /* the Q12(1.2f) re-arm */
    } else {
        acc -= DMS_DT_Q12(dt);           /* g_DeltaTime */
        if (acc < 0) acc = 0;            /* the < 0 clamp */
    }
    p->semSfxPosAccQ12 = acc;
}

/* W220 (HSPTL2's time-gated doors): THE STEPDATA TIME-GATED FIRE —
 * the D_800D2738 counter latch over the case's own accumulator,
 * VERBATIM (map3_s06_2.c case 6 :193-212, case 28 :323-333):
 *   case 5/27 (the step before):  D_800D2738 = 0;
 *                                  SysWork_StateStepIncrement(0);
 *   case 6/28 (every tick the case holds):
 *     if (D_800D2738 != 2/1)
 *     {
 *         g_SysWork.sysStateStepData[0] += g_DeltaTime;
 *         if (D_800D2738 == 0 && !(stepData[0] <= Q12(0.3f)))
 *         { Sfx_WithFlagsPlay(Sfx_DoorOpen0, &D_800D26F8, ...); D_800D2738++; }
 *         else if (D_800D2738 == 1 && !(stepData[0] <= Q12(1.6f)))
 *         { Sfx_WithFlagsPlay(Sfx_DoorClose0, &D_800D26F8, ...); D_800D2738++; }
 *     }
 * SysWork_StateStepIncrement(0) ZEROES sysStateStepData[0] (game.h:
 * 448-461) and the counter re-seeds 0 in the PRECEDING case — so each
 * fire lands offsetQ12 seconds AFTER THE STEP ENTRY, ONCE per step
 * entry (the counter++ per fire). The if/else-if chain fires AT MOST
 * ONE door per tick, in latchOrder sequence (case 6: OPEN at >0.3 s,
 * then CLOSE at >1.6 s — the DUAL-FIRE same-step-hold law). Corpus:
 * HSPTL2 steps 6 (open 1228/close 6553) + 28 (close 2457); the
 * position = the recovered D_800D26F8 = Q12(94.6,-1.2,101.5)
 * (MAP3_S06.BIN:0x9180 under the W120 overlay-base law). */
static void sem_sfxpos_offset_tick(Sh1DmsPlayer *p, int step, double dt) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd) return;
    /* the step-entry reset (the increment's own stepData = 0 law) */
    if (p->semSfxPosOffStep != step) {
        p->semSfxPosOffStep = step;
        p->semSfxPosOffAccQ12 = 0;
        p->semSfxPosOffFired = 0;
    }
    int fn = p->semFnIdx;
    int max_order = -1;
    for (int i = 0; i < cd->nSfxPoses; i++) {
        const Sh1SemCSfxPos *r = &cd->sfxPoses[i];
        if (r->fnGroup != fn || r->step != step) continue;
        if (r->offsetQ12 <= 0) continue;
        if (r->latchOrder > max_order) max_order = r->latchOrder;
    }
    if (max_order < 0) return;          /* this step owns no offset row */
    p->semSfxPosOffAccQ12 += DMS_DT_Q12(dt);   /* stepData[0] += dt */
    const int32_t acc = p->semSfxPosOffAccQ12;
    for (int ord = 0; ord <= max_order; ord++) {
        const Sh1SemCSfxPos *hit = NULL;
        for (int i = 0; i < cd->nSfxPoses; i++) {
            const Sh1SemCSfxPos *r = &cd->sfxPoses[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (r->offsetQ12 <= 0 || r->latchOrder != ord) continue;
            hit = r; break;
        }
        if (!hit || ((p->semSfxPosOffFired >> ord) & 1)) continue;
        if (!(acc <= hit->offsetQ12)) { /* !(stepData <= T) == > T */
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: W220 offset fire "
                       "Sfx_WithFlagsPlay(%d) order %d — acc %d > "
                       "Q12(%d), %.3f s into the step\n", step,
                       hit->sfxId, ord, acc, hit->offsetQ12,
                       (double)acc / 4096.0);
            sem_sfxpos_row_fire(p, hit, step);
            p->semSfxPosOffFired |= 1 << ord;  /* the counter++ latch */
            break;                    /* the if/else-if: ONE fire/tick */
        }
    }
}

/* W137: THE STEP-EXIT CALLS (k_semCExits) — is this step row one of the
 * calls the case makes when it LEAVES the step? The compiled entry names
 * them on every boot route (the room-GLB embed carries the bare rows). */
static int sem_exit_call(const Sh1DmsPlayer *p, int step, int kind, int id,
                         const char *target) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    for (int i = 0; cd && k_semCExits[i].name; i++) {
        const Sh1SemCExit *x = &k_semCExits[i];
        if (x->fnGroup == p->semFnIdx && x->step == step &&
            x->kind == kind && x->id == id && !strcmp(x->target, target) &&
            !strcmp(x->name, cd->name))
            return 1;
    }
    return 0;
}

/* fire them once semStep has moved off the step whose body ran last:
 * `if (g_SysWork.sysStateSteps[0] != N) { ... }` at the end of case N */
static void sem_leave_step(Sh1DmsPlayer *p) {
    int from = p->semAtStep;
    if (from < 0 || from == p->semStep) return;
    p->semAtStep = p->semStep;
    /* W190: the gated lock/unlock rows fire at the step's own LEAVE —
     * the engine's crossing law (HIDDEN1 case 6: the D_800E9EDC decay's
     * `if (< 0)` runs the stepIncrement AND the AnimLock in one breath,
     * map7_s02_2.c:2016-2021 — whatever advances the step IS the
     * crossing). Hooking the LEAVE (not any one advance block) keeps
     * the fire live for EVERY advance path — the wait row's completion,
     * a stepInc, a msg/timer gate, a jump — including the stale-embed
     * sources whose row set advances the step by a different family
     * (the pre-v33.216 room GLBs carry the older extraction; the
     * gate-fire must not depend on which family moved the step). */
    sem_player_gate_fire(p, from);
    const Sh1SemCDriver *cd = sem_cdrv(p);
    for (int i = 0; cd && k_semCExits[i].name; i++) {
        const Sh1SemCExit *x = &k_semCExits[i];
        if (x->fnGroup != p->semFnIdx || x->step != from ||
            strcmp(x->name, cd->name))
            continue;
        if (x->kind == 0) {
            if (sh1_dms_step_trace()) printf("[cutscene] step %d left: SD_Call(%d)\n", from, x->id);
            sh1_audio_sd_call(x->id);
        } else if (x->kind == 2) {
            if (sh1_dms_step_trace()) printf("[cutscene] step %d left: SysWork_StateStepReset()\n",
                   from);
            p->semStep = -1;      /* NO_VALUE: the default clause is next */
        } else if (x->kind == 3) {
            /* W201: THE FLAGWRITE EXIT — the case's own
             * `if (g_SysWork.sysStateSteps[0] != N) { Set(flag); }`
             * tail. The engine law (re-derived live): the tail's hold
             * call is what ADVANCES the step on its expiry/completion
             * tick (Event_WaitTimer's `delay < stepData[1]` ->
             * Event_SysStateStepIncrement, events_util.c:88-95 — UFO5's
             * case 9 after the Q12(2.5) hold, map6_s02_2.c:501-506;
             * Event_DisplayMapMsg's `mapMsgState > Idle` completion ->
             * the same increment, events_util.c:185-198 — PARK fn2's
             * case 7 behind msg 41, map6_s04_2.c:2370-2378), so the
             * `!= N` test is TRUE exactly on that tick and the write
             * lands on the tick the step is LEFT, AFTER the counter
             * already moved — never at the case's entry. The walk fires
             * it here (the leave — the same W137/W190 crossing law every
             * exit row rides: whatever moved the step IS the crossing),
             * and the entry fire skips the row (sem_exit_call). The op
             * rides the target slot ("set"/"clear"); id = the flag. */
            if (!strcmp(x->target, "clear"))
                sh1x_event_flag_clear(x->id);
            else
                sh1x_event_flag_set(x->id);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d left: "
                       "Savegame_EventFlag%s(EventFlag_%d) — the "
                       "`steps != %d` tail's own write (the compiled "
                       "kind-3 row)\n", from,
                       strcmp(x->target, "clear") ? "Set" : "Clear",
                       x->id, from);
        } else {
            sem_setstate_apply(p, from, x->target, x->id);
        }
    }
}

/* W171 (lens-flare audit): THE LENS-FLARE INHIBIT FIRE — the case
 * body's `LensFlare_LensFlareDisable()` / `LensFlare_LensFlareEnable()`
 * (lens_flare.c:36-44). The engine's switch runs the case ONCE per entry
 * (game.h:506-514), so the write is a one-shot per step visit, exactly
 * like the timer rows. The carriers are the port's twin seams: disable ->
 * g_flaresys.flareInhibit = 1, enable -> sh1_lens_flare_enable() (both
 * VERBATIM to lens_flare.c:36-44), which sh1_fx_pass.c:208 (the flare
 * exec's gate) and sh1_tvnoise.c:1542-1544 / :1790 (execOn/spotOn and
 * the water collector's gate) and sh1_water.c:135-137 / :164 (the water
 * shimmer's Gate 1 and waterInhibit) read every frame. Embed-first,
 * compiled fallback — the same two-source law as every other family. */
void sh1_lens_flare_disable(void);
void sh1_lens_flare_enable(void);   /* the W135-A4 seam (lens_flare.c:41-44) */

static void sem_lensflare_apply(int set, int step, const char *src) {
    if (set) sh1_lens_flare_disable();
    else     sh1_lens_flare_enable();
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: LensFlare_LensFlare%s() — "
               "flare_inhibit_f = %s (lens_flare.c:%d-44; %s)\n",
               step, set ? "Disable" : "Enable",
               set ? "true (the flare branch is held off by the "
                     "!flare_inhibit_f gate at lens_flare.c:63-64; the "
                     "water shimmer branch is OUTSIDE that gate and keeps "
                     "running — Gate 1 + water_inhibit_f own it, :83-98)"
                   : "false",
               set ? 36 : 41, src);
}

static void sem_lensflare_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semLensFlaresN > 0) {
        for (int i = 0; i < p->semLensFlaresN; i++) {
            const Sh1DmsSemLensFlare *r = &p->semLensFlares[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_lensflare_apply(r->set, step, "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nLensFlares; i++) {
            const Sh1SemCLensFlare *r = &cd->lensFlares[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_lensflare_apply(r->set, step, "the compiled row");
        }
    }
}

/* W207 (the spawnmap/twin salvage): THE CONTROLLER TWIN SWAP FIRE —
 * func_800E9498/func_800E94AC (map7_s03_3.c:8092-8100). The engine
 * writes the dispatch TABLE (charaUpdateFuncs[Chara_Incubator] =
 * MonsterIncubator_Update / Incubator_Update); the port's twin bit
 * carries the same state to the consumers: the walk-side SetState
 * resolution (sem_setstate_apply's twin consult above) and the anm
 * seam (sh1_anm_incubator_twin_set — the boss-seeds front's 9444
 * consult, PR #1082). */
static void sem_ctrltwin_apply(Sh1DmsPlayer *p, int to, int step,
                               const char *src) {
    p->semCtrlTwinMonster = to ? 1 : 0;
    sh1_anm_incubator_twin_set(p->semCtrlTwinMonster);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: func_800E%s() — the controller twin "
               "swap: charaUpdateFuncs[Chara_Incubator] = %s_Update "
               "(map7_s03_3.c:8092-8100; %s; the SetState resolutions "
               "consult this twin)\n", step,
               to ? "E9498" : "E94AC",
               to ? "MonsterIncubator" : "Incubator", src);
}

static void sem_ctrltwin_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semCtrlTwinSwapsN > 0) {
        for (int i = 0; i < p->semCtrlTwinSwapsN; i++) {
            const Sh1DmsSemCtrlTwin *r = &p->semCtrlTwinSwaps[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_ctrltwin_apply(p, r->to, step, "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nCtrlTwinSwaps; i++) {
            const Sh1SemCCtrlTwin *r = &cd->ctrlTwinSwaps[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_ctrltwin_apply(p, (int)r->to, step, "the compiled row");
        }
    }
}
/* W170 (lightIntensity audit): THE WORLD-LIGHT MULTIPLIER FIRE — the
 * case body's `g_SysWork.lightIntensity = Q12(x)` write. The engine's
 * switch runs the case ONCE per entry (game.h:506-514), so the value is
 * a one-shot per step visit, exactly like the timer/dmsLoad rows. The
 * carrier is the port's single g_SysWork.lightIntensity stand-in
 * (sh1_scene.c; the sh1_billboard.c per-frame Q12_MULT that matches
 * effects.c:476-478 runs on it). Embed-first, compiled fallback — the
 * same two-source law as every other family. */
void sh1_scene_light_intensity_q12_set(int32_t q12);

static void sem_lightint_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semLightIntsN > 0) {
        for (int i = 0; i < p->semLightIntsN; i++) {
            const Sh1DmsSemLightInt *r = &p->semLightInts[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_scene_light_intensity_q12_set(r->valueQ12);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: g_SysWork.lightIntensity = "
                       "%.4f (Q12 %d) — the WORLD-LIGHT multiplier the "
                       "frame's light is scaled by (effects.c:476-478)\n",
                       step, (double)r->valueQ12 / 4096.0, r->valueQ12);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nLightInts; i++) {
            const Sh1SemCLightInt *r = &cd->lightInts[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_scene_light_intensity_q12_set(r->valueQ12);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: g_SysWork.lightIntensity = "
                       "%.4f (Q12 %d) — the WORLD-LIGHT multiplier the "
                       "frame's light is scaled by (effects.c:476-478)\n",
                       step, (double)r->valueQ12 / 4096.0, r->valueQ12);
        }
    }
}

/* W206 (lightcon): THE FIXED-POSE LIGHT FIRE — the case body's own
 * Math_Vector3Set(&g_SysWork.lightPosition, ...) + Math_SetSVectorFast
 * (&g_SysWork.lightRotation, ...) writes (the 8 corpus rows). The
 * engine's switch runs the case ONCE per entry (game.h:506-514), so
 * the pose is a one-shot per step visit; the DMS LIGH/L_IN stream (the
 * W114 windows) may then overwrite it per tick where the driver samples
 * — AQRM's >= 21 Timer3 window, the engine's own precedence. The
 * carrier is sh1_playback_selfview.c's userLight takeover (the same
 * globals the LIGH stream drives; the arm/restore discipline rides
 * s_cutLightBoot). Embed-first, compiled fallback. */
void sh1_cutscene_light_fixed_pose(const int32_t posQ12[3],
                                   const int32_t rotQ12[3], int hasRot);

static void sem_lightset_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semLightSetsN > 0) {
        for (int i = 0; i < p->semLightSetsN; i++) {
            const Sh1DmsSemLightSet *r = &p->semLightSets[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_cutscene_light_fixed_pose(r->posQ12, r->rotQ12,
                                           r->hasRot);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: lightPosition = (%.2f, %.2f, "
                       "%.2f) m, lightRotation = (%.2f, %.2f, %.2f) deg — "
                       "the FIXED pose write (the %s row)\n",
                       step,
                       (double)r->posQ12[0] / 4096.0,
                       (double)r->posQ12[1] / 4096.0,
                       (double)r->posQ12[2] / 4096.0,
                       (double)r->rotQ12[0] * 360.0 / 4096.0,
                       (double)r->rotQ12[1] * 360.0 / 4096.0,
                       (double)r->rotQ12[2] * 360.0 / 4096.0,
                       "embed");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nLightSets; i++) {
            const Sh1SemCLightSet *r = &cd->lightSets[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_cutscene_light_fixed_pose(r->posQ12, r->rotQ12,
                                         r->hasRot);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: lightPosition = (%.2f, %.2f, "
                       "%.2f) m, lightRotation = (%.2f, %.2f, %.2f) deg — "
                       "the FIXED pose write (the %s row)\n",
                       step,
                       (double)r->posQ12[0] / 4096.0,
                       (double)r->posQ12[1] / 4096.0,
                       (double)r->posQ12[2] / 4096.0,
                       (double)r->rotQ12[0] * 360.0 / 4096.0,
                       (double)r->rotQ12[1] * 360.0 / 4096.0,
                       (double)r->rotQ12[2] * 360.0 / 4096.0,
                       "compiled");
        }
    }
}

/* W206 (lightcon): THE ORBIT STATE FIRE — the AMUSE1/PARK case-0 resets
 * (D_800ED5B6 = 0, D_800EBA30 = 0) + AMUSE1 case 21's extra rate
 * (D_800ED5B4 = -122 q3_12/s, map6_s04_2.c:2612). One-shot per step
 * visit, the same switch law. */
static void sem_lightorbitparam_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    int n = p->semLightOrbitParamsN;
    if (n > 0) {
        for (int i = 0; i < n; i++) {
            const Sh1DmsSemLightOrbitParam *r =
                &p->semLightOrbitParams[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (r->var == 0)      p->semLightOrbitAngleQ12 = r->valueQ12;
            else if (r->var == 1) p->semLightOrbitBaseQ12  = r->valueQ12;
            else if (r->var == 2) p->semLightOrbitExtraQ12 = r->valueQ12;
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: the orbit %s = %d — the "
                       "state write (map6_s04_2.c)\n",
                       step, r->var == 0 ? "angle" :
                              r->var == 1 ? "base rate" : "extra rate",
                       r->valueQ12);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nLightOrbitParams; i++) {
            const Sh1SemCLightOrbitParam *r = &cd->lightOrbitParams[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (r->var == 0)      p->semLightOrbitAngleQ12 = r->value;
            else if (r->var == 1) p->semLightOrbitBaseQ12  = r->value;
            else if (r->var == 2) p->semLightOrbitExtraQ12 = r->value;
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: the orbit %s = %d — the "
                       "state write (map6_s04_2.c)\n",
                       step, r->var == 0 ? "angle" :
                              r->var == 1 ? "base rate" : "extra rate",
                       r->value);
        }
    }
}

/* W206 (lightcon): THE ORBIT TICK — the func_800E636C advance twin
 * (map6_s04_2.c:3531-3551, VERBATIM):
 *   angle += Q12_MULT_PRECISE(dt, base);        ((s64)a*b >> 12)
 *   angle  = Q12_ANGLE_NORM_U(Q12_MULT_PRECISE(dt, extra) + angle);
 *                                               (the & 4095 wrap)
 * — per game tick, gated `!Flag443 || Flag467` (both true during
 * AMUSE1/PARK: 443 is set by func_800E219C's END — AFTER AMUSE1's own
 * event 6; 467 at its :2114) — the cutscene families here always pass.
 * The base-rate ramp (:3554-3569) never moves the base off 0 during
 * the cutscenes (NPC health NO_VALUE -> the +=50 arm clamps at 0),
 * so the finale rate is the extra term alone. Then the pose block
 * (map6_s04_2.c:2682-2698, VERBATIM — the steps-22..27 window): the
 * light pos/rot write through the same fixed-pose carrier.
 *   posX = FP_FROM(Math_Sin(angle - phase) * radius, Q12_SHIFT) + cx
 *   pos  = (posX, cy, FP_FROM(Math_Cos(angle - phase) * radius) + cz)
 *   rot  = (rotX, angle + rotYOff, rotZ)
 * FP_FROM(x, Q12_SHIFT) = x >> 12 (fixed_point.h:39-41); the sin/cos
 * are the 12-bit LUT twins (sh_math_sin/sh_math_cos). */
static void sem_lightorbit_tick(Sh1DmsPlayer *p, int step, double dt) {
    const int fn = p->semFnIdx;
    const Sh1DmsSemLightOrbit *r = NULL;
    if (p->semLightOrbitsN > 0) {
        for (int i = 0; i < p->semLightOrbitsN; i++)
            if (p->semLightOrbits[i].fnGroup == fn) {
                r = &p->semLightOrbits[i];
                break;
            }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nLightOrbits; i++)
            if (cd->lightOrbits[i].fnGroup == fn) {
                const Sh1SemCLightOrbit *s = &cd->lightOrbits[i];
                Sh1DmsSemLightOrbit tmp;
                tmp.fnGroup = s->fnGroup;  tmp.stepLo = s->stepLo;
                tmp.stepHi = s->stepHi;    tmp.phaseQ12 = s->phaseQ12;
                tmp.radiusQ12 = s->radiusQ12;  tmp.cxQ12 = s->cxQ12;
                tmp.cyQ12 = s->cyQ12;  tmp.czQ12 = s->czQ12;
                tmp.rotXQ12 = s->rotXQ12;  tmp.rotYOffQ12 = s->rotYOffQ12;
                tmp.rotZQ12 = s->rotZQ12;
                p->semLightOrbits[p->semLightOrbitsN++] = tmp;
                r = &p->semLightOrbits[p->semLightOrbitsN - 1];
                break;
            }
    }
    if (!r) return;
    /* the advance (func_800E636C :3540-3541) */
    const int32_t dtQ12 = DMS_DT_Q12(dt);
    p->semLightOrbitAngleQ12 += (int32_t)(
        ((int64_t)dtQ12 * (int64_t)p->semLightOrbitBaseQ12) >> 12);
    p->semLightOrbitAngleQ12 = (int32_t)(
        (((int64_t)dtQ12 * (int64_t)p->semLightOrbitExtraQ12) >> 12) +
        p->semLightOrbitAngleQ12) & 4095;
    /* the pose block (:2682-2698) — the steps window, EVERY tick */
    if (step >= r->stepLo && step <= r->stepHi) {
        const int32_t a = p->semLightOrbitAngleQ12;
        const int32_t ph = (a - r->phaseQ12) & 4095;
        int32_t pos[3], rot[3];
        pos[0] = (int32_t)(((int64_t)sh_math_sin(ph) *
                           (int64_t)r->radiusQ12) >> 12) + r->cxQ12;
        pos[1] = r->cyQ12;
        pos[2] = (int32_t)(((int64_t)sh_math_cos(ph) *
                           (int64_t)r->radiusQ12) >> 12) + r->czQ12;
        rot[0] = r->rotXQ12;
        rot[1] = a + r->rotYOffQ12;   /* the RAW sum — Math_SetSVectorFast
                                       * writes it unwrapped (:2696) */
        rot[2] = r->rotZQ12;
        sh1_cutscene_light_fixed_pose(pos, rot, 1);
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: the ORBIT pose — angle %d, pos "
                   "(%.2f, %.2f, %.2f) m, rot (%.2f, %.2f, %.2f) deg "
                   "(map6_s04_2.c:2682-2698)\n",
                   step, a,
                   (double)pos[0] / 4096.0, (double)pos[1] / 4096.0,
                   (double)pos[2] / 4096.0,
                   (double)rot[0] * 360.0 / 4096.0,
                   (double)rot[1] * 360.0 / 4096.0,
                   (double)rot[2] * 360.0 / 4096.0);
    }
}

/* W172 (world-env audit): THE INSTANT ENV-PRESET FIRE — the case body's
 * `WorldEnv_PresetsSet(idx0, idx1)` (world/effects.c:301-305). The engine's
 * switch runs the case ONCE per entry (game.h:506-514), so the swap is a
 * one-shot per step visit. The carrier is src/sh1_env.c's request queue,
 * drained by sh_env_sync_live (src/sh1_billboard.c) into the env the next
 * frame is simulated from — the engine's own order (the driver writes,
 * WorldEnv_Update reads the new state in the same tick). Embed-first,
 * compiled fallback — the same two-source law as every other family. */
void sh1_env_cutscene_pair_request(int idx0, int idx1);

static void sem_envpair_apply(int idx0, int idx1, int step,
                              const char *src) {
    sh1_env_cutscene_pair_request(idx0, idx1);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: WorldEnv_PresetsSet(%d, %d) — the "
               "instant env swap (world/effects.c:301-305; %s)\n",
               step, idx0, idx1, src);
}

static void sem_envpair_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semEnvPairsN > 0) {
        for (int i = 0; i < p->semEnvPairsN; i++) {
            const Sh1DmsSemEnvPair *r = &p->semEnvPairs[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_envpair_apply(r->idx0, r->idx1, step, "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nEnvPairs; i++) {
            const Sh1SemCEnvPair *r = &cd->envPairs[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_envpair_apply(r->idx0, r->idx1, step, "the compiled row");
        }
    }
}

/* W219 (the eased WorldEnv transitions): THE RAMPED ENV-SWITCH FIRE —
 * the case body's WorldEnv_TransitionStart(idx0, idx1,
 * PrimitiveType_S32, &var, start, end) (world/effects.c:335-362). The
 * engine order at the three seeded sites is the call FIRST, then the
 * `VAR = Q12(x)` write (map4_s01_2.c:854-855, map7_s03_3.c:7452-7454/
 * :7557-7559) — the arm queues the from/to snapshot + the progress
 * window, the seed writes the carrier slot, and WorldEnv_Update (the
 * next env tick) reads it. Embed-first, compiled fallback — the same
 * two-source law as every family. */
void sh1_env_cutscene_transition_arm(int idx0, int idx1, int varId,
                                     int startQ12, int endQ12,
                                     int seedQ12);
void sh1_env_cutscene_transition_advance(int varId, int dtQ12,
                                         int rateQ12, int clampMaxQ12);

static void sem_envtransition_fire_one(int idx0, int idx1, int varId,
                                       int startQ12, int endQ12,
                                       int seedQ12, int step,
                                       const char *src) {
    sh1_env_cutscene_transition_arm(idx0, idx1, varId, startQ12, endQ12,
                                    seedQ12);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: WorldEnv_TransitionStart(%d, %d, "
               "PrimitiveType_S32, &var, %d, %d) — the eased env blend "
               "armed (world/effects.c:335-362; seed %d; %s)\n",
               step, idx0, idx1, startQ12, endQ12, seedQ12, src);
}

static void sem_envtransition_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semEnvTransitionsN > 0) {
        for (int i = 0; i < p->semEnvTransitionsN; i++) {
            const Sh1DmsSemEnvTransition *r = &p->semEnvTransitions[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_envtransition_fire_one(r->idx0, r->idx1, r->varId,
                                       r->startQ12, r->endQ12,
                                       r->seedQ12, step,
                                       "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nEnvTransitions; i++) {
            const Sh1SemCEnvTransition *r = &cd->envTransitions[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_envtransition_fire_one(r->idx0, r->idx1, r->varId,
                                       r->startQ12, r->endQ12,
                                       r->seedQ12, step,
                                       "the compiled row");
        }
    }
}

/* W219: THE CARRIER ADVANCE — the later case bodies' per-tick
 * `VAR += Q12_MULT_FLOAT_PRECISE(g_DeltaTime, N)` writes (AQRM cases
 * 2/3/7 rate 12, map4_s01_2.c:880/:894/:916; ENDAB 21/22 rate 3,
 * map7_s03_3.c:7463/:7468; ENDAA 32/33 + ENDBA 9 rate 10 with the
 * `> Q12(100)` clamp, :7564-7567/:7574-7576/:7790-3793). The engine
 * advances the var EVERY tick the case holds — the write is
 * unconditional driver state, not gated on the blend being armed (the
 * blend merely reads it). Embed-first, compiled fallback. */
static void sem_envtransition_tick(Sh1DmsPlayer *p, int step, double dt) {
    const int fn = p->semFnIdx;
    const int d = DMS_DT_Q12(dt);
    if (p->semEnvTransRatesN > 0) {
        for (int i = 0; i < p->semEnvTransRatesN; i++) {
            const Sh1DmsSemEnvTransRate *r = &p->semEnvTransRates[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_env_cutscene_transition_advance(r->varId, d, r->rateQ12,
                                                r->clampMaxQ12);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nEnvTransRates; i++) {
            const Sh1SemCEnvTransRate *r = &cd->envTransRates[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_env_cutscene_transition_advance(r->varId, d, r->rateQ12,
                                                r->clampMaxQ12);
        }
    }
}

/* W179 (chara-transparency audit): THE WHOLE-MODEL SEMI-TRANSPARENCY
 * FIRE — the case body's WorldGfx_CharaModelTransparentSet(charaId,
 * bool) / CharaModelMaterialSet(charaId, abr) writes. The engine's
 * state is the REGISTERED MODEL's (draw.c:1043) — the flag applies to
 * every prim of the charaId's model and persists until the next call;
 * the write itself is idempotent state, so the entry fire is the whole
 * law. The carriers are the ANM registry's per-instance flags (the
 * port's registered-model twin — every instance of the chara, the
 * W148 timerC6 pattern): transparent state -1/0/1 (never-touched /
 * TransparentSet(false) / TransparentSet(true)) + the ABR override
 * (the one MaterialSet call; -1 = the CHARA_FILE_INFOS default the
 * chara GLB's sh1xBlendMode extra carries). */
static void sem_charatransp_apply(const char *charaRow, int set, int abr,
                                  int abrValid, int step, const char *src) {
    const char *chara = (!strncmp(charaRow, "Chara_", 6) &&
                         charaRow[6]) ? charaRow + 6 : charaRow;
    if (abrValid)
        sh1_anm_chara_blend_mode_set(chara, abr);
    else
        sh1_anm_chara_transparent_set(chara, set);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: WorldGfx_CharaModel%s(%s, %s) — "
               "the whole-model semi-transparency %s (draw.c:%s; %s)\n",
               step, abrValid ? "MaterialSet" : "TransparentSet", charaRow,
               abrValid ? (abr == 0 ? "BlendMode_Average" :
                           (abr == 1 ? "BlendMode_Additive" : "2")) :
                          (set ? "true" : "false"),
               abrValid ? "ABR switch (the tpage bits 5-6 repack, "
                          "materials.c:153-157)" :
                          (set ? "ON: every prim AB + the all-256-entry "
                                 "CLUT STP rewrite (every non-0x0000 texel "
                                 "blends)" :
                                "OFF: the prims' AB bit AND the CLUT STP "
                                "bits cleared (fully opaque)"),
               abrValid ? "1072-1079" : "1034-1070", src);
}

static void sem_charatransp_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semTranspsN > 0 || p->semMatSetsN > 0) {
        for (int i = 0; i < p->semTranspsN; i++) {
            const Sh1DmsSemTransp *r = &p->semTransps[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_charatransp_apply(r->chara, r->set, 0, 0, step,
                                 "the embed's row");
        }
        for (int i = 0; i < p->semMatSetsN; i++) {
            const Sh1DmsSemMatSet *r = &p->semMatSets[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_charatransp_apply(r->chara, 0, r->blendMode, 1, step,
                                 "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nCharaTransparents; i++) {
            const Sh1SemCTransparent *r = &cd->charaTransparents[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_charatransp_apply(r->chara, r->set, 0, 0, step,
                                 "the compiled row");
        }
        for (int i = 0; cd && i < cd->nCharaMaterialSets; i++) {
            const Sh1SemCMaterialSet *r = &cd->charaMaterialSets[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_charatransp_apply(r->chara, 0, r->blendMode, 1, step,
                                 "the compiled row");
        }
    }
}
/* W179 (AQRM fire audit): THE CUTSCENE FIRE LIT/KILL FIRE — the case
 * body's own s_MapOverlayHdr_5C config write + the
 * sharedFunc_800CAAD0_1_s05() emitter start (map4_s01_2.c:828-847: mode
 * 3 = the burn-down + respawn machine, env_effects.c:460-473; 250
 * spawns) and the BACKWARD all-slot clear (map4_s01_2.c:936-939 case 9 +
 * :1062-1065 the default — the engine's ONLY MAP4_S01 fire path: the
 * room itself never lights the family, fire.c:75's D_800C4414 bit 0 is
 * set by the emitter start alone). The engine's switch runs the case
 * ONCE per entry (game.h:506-514), so both are one-shots per step
 * visit. The carrier is sh1_fire.c's pending-request queue, consumed at
 * the fire family's sync head — the engine's own order (the driver case
 * body runs, then the same tick's func_8005E89C advances the family,
 * game_sys_states.c:110-130/:184-185). Embed-first, compiled fallback —
 * the same two-source law as every other family. */
static void sem_fire_start_apply(int cfg, int mode, int step,
                                 const char *src) {
    sh1_fire_cutscene_start(cfg, mode);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: the fire lit — the case body's own "
               "s_MapOverlayHdr_5C config write + sharedFunc_800CAAD0_"
               "1_s05() (map4_s01_2.c:828-847; mode %d, cfg overlay %d; "
               "the emitter start sets the family's D_800C4414 bit 0, "
               "fire.c:75; %s)\n", step, mode, cfg, src);
}

static void sem_fire_kill_apply(int step, const char *src) {
    sh1_fire_kill();
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: the fire killed — the BACKWARD "
               "all-slot clear (every g_Particle_Buffer field_A -> 0, "
               "map4_s01_2.c:936-939/:1062-1065; %s)\n", step, src);
}

static void sem_fire_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semFireStartsN > 0) {
        for (int i = 0; i < p->semFireStartsN; i++) {
            const Sh1DmsSemFireStart *r = &p->semFireStarts[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_fire_start_apply(r->cfg, r->mode, step, "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nFireStarts; i++) {
            const Sh1SemCFireStart *r = &cd->fireStarts[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_fire_start_apply(r->cfg, r->mode, step,
                                 "the compiled row");
        }
    }
    if (p->semFireKillsN > 0) {
        for (int i = 0; i < p->semFireKillsN; i++) {
            const Sh1DmsSemFireKill *r = &p->semFireKills[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_fire_kill_apply(step, "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nFireKills; i++) {
            const Sh1SemCFireKill *r = &cd->fireKills[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_fire_kill_apply(step, "the compiled row");
        }
    }
}

/* W197 (vfxwire audit): THE CUTSCENE SMOKE STAGE FIRE — the row's
 * emitter origin + the family binding. The engine's func_800E7944
 * re-anchors the emitter through the FOLLOW BONE's world matrix (the
 * npcBoneCoordBuffer ring buffer — bone [1] = Cybil's back under
 * D_800EBB7C == 0, bone [0x1F] = the parasite under 1,
 * map6_s04_2.c:3996-4007); the walk has NO bone pipeline (the blood
 * family's own documented deviation, sem_blood_pos), so the origin
 * rides in WORLD space on the row's DMS track sample (MSB = Cybil,
 * ICU = the parasite — the driver's own Dms_CharacterTransformGet
 * reads, map6_s04_2.c:2703-2704) + the bone offset (the engine's Q8
 * SVECTOR * 16 = Q12). overlay 1 = the port's smoke MAP6_S04 binding
 * (the module's own family assertion, the fire's cfg law). */
static void sem_smoke_stage_apply(Sh1DmsPlayer *p, int step,
                                  const char *dmsChara,
                                  int32_t ox, int32_t oy, int32_t oz,
                                  int stage, const char *src) {
    int32_t pos[3] = { 0, 0, 0 }, rot[3];
    if (dmsChara[0]) {
        int32_t pp[3];
        if (!dms_character_transform_get(pp, rot, dmsChara, p->timerQ12,
                                         &p->dms)) {
            /* no track: the world origin stands in (the row still fires) */
            pp[0] = pp[1] = pp[2] = 0;
        }
        pos[0] = pp[0] + ox;
        pos[1] = pp[1] + oy;
        pos[2] = pp[2] + oz;
    }
    sh1_smoke_cutscene_stage(1 /* the MAP6_S04 smoke binding */, stage,
                             pos[0], pos[1], pos[2]);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: func_800E7944(%d) — the smoke %s "
               "(the emitter re-anchored to %s + Q12(%d, %d, %d); %s)\n",
               step, stage,
               stage == 0 ? "start — the verbatim config + the 28-slot "
                            "seeded emitter start" :
               stage == 1 ? "shrink + the parasite follow switch" :
               stage == 2 ? "re-anchor (the per-tick bone follow)" :
                            "kill — every 13/14 slot freed",
               dmsChara[0] ? dmsChara : "-", ox, oy, oz, src);
}

/* the ONE-SHOT smoke rows — the stages 0/1/3 at their step entry (the
 * engine's once-per-visit case law: those case bodies increment the
 * same tick, map6_s04_2.c:2507-2544) */
static void sem_smoke_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semSmokeStagesN > 0) {
        for (int i = 0; i < p->semSmokeStagesN; i++) {
            const Sh1DmsSemSmokeStage *r = &p->semSmokeStages[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (r->repeat) continue;      /* the per-tick rows ride the tick */
            sem_smoke_stage_apply(p, step, r->dmsChara,
                                  r->offXQ12, r->offYQ12, r->offZQ12,
                                  r->stage, "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nSmokeStages; i++) {
            const Sh1SemCSmokeStage *r = &cd->smokeStages[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (r->repeat) continue;
            sem_smoke_stage_apply(p, step, r->dmsChara,
                                  r->offXQ12, r->offYQ12, r->offZQ12,
                                  r->stage, "the compiled row");
        }
    }
}

/* the PER-TICK smoke re-anchor — the stage-2 rows of the case-7/9
 * timer-advance steps (the engine's case body runs EVERY tick the step
 * holds: Event_CutsceneTimerAdvance + func_800E7944(2) + break,
 * map6_s04_2.c:2519-2522/:2531-2535 — the emitter follows the chara
 * every tick, the live puffs get the vy half-follow inside the module) */
static void sem_smoke_tick(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semSmokeStagesN > 0) {
        for (int i = 0; i < p->semSmokeStagesN; i++) {
            const Sh1DmsSemSmokeStage *r = &p->semSmokeStages[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (!r->repeat) continue;     /* the one-shots ride the entry */
            sem_smoke_stage_apply(p, step, r->dmsChara,
                                  r->offXQ12, r->offYQ12, r->offZQ12,
                                  r->stage, "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nSmokeStages; i++) {
            const Sh1SemCSmokeStage *r = &cd->smokeStages[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (!r->repeat) continue;
            sem_smoke_stage_apply(p, step, r->dmsChara,
                                  r->offXQ12, r->offYQ12, r->offZQ12,
                                  r->stage, "the compiled row");
        }
    }
}

/* W215 (glassvis): THE CUTSCENE GLASS BREAK FIRE — the walk's row hands
 * the port module's verbatim break (sh1_glass_cutscene_break: the
 * module's kGlassBreakMap0S01[breakIdx], the fire family's cfg law).
 * The engine's call sites pass the named VECTOR3 consts + the Q12
 * scalars VERBATIM (map0_s01_events.c:688/:701); the row carries the
 * same exact ints (extracted through the W208 named-const resolution
 * + the fixed_point.h:30-31 truncation), so the trace prints them and
 * the module fires its own gated-equal table (the one fire source; the
 * W215 gate asserts the two are byte-equal). The overlay binding is
 * the module's family index (0 MAP0_S01 / 1 MAP7_S01) — the module's
 * consume refuses a cross-overlay row (the fire's no-op law). */
static void sem_glass_break_apply(int overlay, int breakIdx, int step,
                                  int32_t ox, int32_t oy, int32_t oz,
                                  int32_t nx, int32_t ny, int32_t nz,
                                  int32_t force, int32_t size,
                                  int32_t halfW, int32_t halfH,
                                  int32_t grid, int slot, const char *src) {
    sh1_glass_cutscene_break(overlay, breakIdx);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: the glass broke — "
               "sharedFunc_800CCB8C_0_s01(pane=(%d, %d, %d)Q12, "
               "normal=(%d, %d, %d)Q12, force=%d, size=%d, halfW=%d, "
               "halfH=%d, grid=%d, slot=%d) (break %d of overlay %d; the "
               "walk's glassBreak row — the engine's driver-case fire "
               "ONLY, map0_s01_events.c:688/:701; %s)\n",
               step, ox, oy, oz, nx, ny, nz, force, size, halfW, halfH,
               grid, slot, breakIdx, overlay, src);
}

/* the ONE-SHOT glass rows — the case-entry fires (the engine's
 * once-per-visit case law: the case-15/17 bodies increment the same
 * tick, map0_s01_events.c:687-704) */
static void sem_glass_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semGlassBreaksN > 0) {
        for (int i = 0; i < p->semGlassBreaksN; i++) {
            const Sh1DmsSemGlassBreak *r = &p->semGlassBreaks[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_glass_break_apply(r->overlay, r->breakIdx, step,
                                  r->oxQ12, r->oyQ12, r->ozQ12,
                                  r->nxQ12, r->nyQ12, r->nzQ12,
                                  r->forceQ12, r->sizeQ12, r->halfWQ12,
                                  r->halfHQ12, r->gridQ12, r->slot,
                                  "the walk's row table (the embed's "
                                  "copy or the compiled load's)");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nGlassBreaks; i++) {
            const Sh1SemCGlassBreak *r = &cd->glassBreaks[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_glass_break_apply(r->overlay, r->breakIdx, step,
                                  r->oxQ12, r->oyQ12, r->ozQ12,
                                  r->nxQ12, r->nyQ12, r->nzQ12,
                                  r->forceQ12, r->sizeQ12, r->halfWQ12,
                                  r->halfHQ12, r->gridQ12, r->slot,
                                  "the compiled table (the direct "
                                  "fallback)");
        }
    }
}

/* W215 (glassvis): THE HOLD ARM — the walk's glassBreak rows own the
 * break: the module's room-stand-in fixed-tick heuristic stands down
 * (the coexistence law — the engine fires from the driver case ONLY).
 * ONE pass per arm (the latch re-arms at every sh1_dms_sem_reset: the
 * boot's attach AND every runtime re-arm), run at the walk top BEFORE
 * the first step dispatch — the arm precedes every glass sync of every
 * tick path (playback_step runs the walk first, then the family sync).
 * The overlay consults the rows (the embed's own rows first, the
 * compiled twin otherwise); a walk with NO glass rows never arms FROM
 * THE WALK — but the boot/live arms' hold (ANY armed cutscene in a
 * glass room, rows or no rows — sh1_main.c's W179-discipline arms)
 * stands CAFE.DMS's stand-in down anyway: the engine's own law
 * (MapEvent_CafeCutscene never calls the family, map0_s01_events.c:
 * 140/:174 — a walk firing the room stand-in is the engine violation);
 * the stand-in's documented home is the no-cutscene render ONLY. */
static void sem_glass_hold_arm(Sh1DmsPlayer *p) {
    int n = p->semGlassBreaksN, ov = -1;
    if (n > 0) {
        ov = p->semGlassBreaks[0].overlay;
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        if (cd && cd->nGlassBreaks > 0) {
            n = cd->nGlassBreaks;
            ov = cd->glassBreaks[0].overlay;
        }
    }
    if (n <= 0 || ov < 0) return;
    sh1_glass_cutscene_hold(ov);
    if (sh1_dms_step_trace())
        printf("[cutscene] the glass stand-in stood down — the walk's "
               "glassBreak rows own the break (overlay %d, %d row(s); "
               "the engine fires from the driver case only, "
               "map0_s01_events.c:688/:701)\n", ov, n);
}

/* W207 (ENDSNOW): THE CUTSCENE WEATHER FIRE — the END family's
 * pre-switch pair + RSU's recipe switches into sh1_rain.c's pending
 * fire-hold slots (the module consumes them at its per-frame sync,
 * the engine's own driver-body-before-render order).
 *
 * THE ENGINE LAWS (every cite re-derived @ae9ba34f3):
 *   Particle_EnvironmentSet(2, 127) — particle.c:3733+: the recipe
 *     re-pack (arg1 127 = keep the draw case; arg0 2 = snow + the
 *     wind flag; the E0CB0 packing + the sharedFunc_800D0A60 merge).
 *   WeatherParticle_SystemUpdate(0, mapIdx, 0) — the case-0 re-init
 *     arm (particle.c:186-423): DD598 = 0, PrevPosition = 0, the
 *     transition lock re-armed, E0CB8/E0CB6/E0CB4 = E0CB0, then
 *     WeatherParticle_SnowInit re-runs — NO Update/draw that tick.
 *   WeatherParticle_SystemUpdate(0, mapIdx, 1) — the default case
 *     (particle.c:425-635): the transition driver +
 *     WeatherParticle_Update (:625 — the draw) + the beyond-banks
 *     zero; on the endings map this arm is the ONLY per-tick weather
 *     source (GameState_InGame_Update skips the automatic call for
 *     MapIdx_MAP7_S03, game_sys_states.c:166-169).
 *   sharedFunc_800D0B18_0_s00(N) — particle.c:3881+: the snow->rain
 *     TARGET cross-fade (the 512-tick sine ramp; RSU's case-0 site is
 *     the corpus's ONLY DMS-driver D0B18, map6_s00.c:186).
 *
 * THE ROW FORMS: envSet(arg0, arg1) / sysUpdate (repeat entry = the
 * arg3-0 re-init at the case entry; repeat tick + stepGe = the
 * per-tick `>= stepGe` window with arg3 = step != stepGe) / target
 * (arg0). The overlay string is the family binding: the engine's
 * driver fn is compiled only on its own map (the smoke family's own
 * law, sh1_smoke.c:616-619) — sh1_rain.c's consume refuses a
 * cross-map row. */
static void sem_weather_fire(Sh1DmsPlayer *p, int step,
                             const Sh1DmsSemWeather *r, int arg3,
                             const char *src) {
    switch (r->form) {
    case 1:
        sh1_weather_cutscene_sys_update(r->overlay, arg3);
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: WeatherParticle_SystemUpdate"
                   "(0, mapIdx, %d) — the %s (arg3 %s; %s)\n",
                   step, arg3,
                   arg3 == 0 ? "case-0 re-init — the recipe sync, the "
                                "lock re-arm, SnowInit; NO draw this "
                                "tick (particle.c:186-423)"
                             : "per-tick default case — the transition "
                                "driver + WeatherParticle_Update (the "
                                "draw) + the beyond-banks zero "
                                "(particle.c:425-635)",
                   arg3 == 0 ? "0 (the literal)" :
                              "steps[0] != the gate step",
                   src);
        break;
    case 2:
        sh1_weather_cutscene_target(r->overlay, r->arg0);
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: sharedFunc_800D0B18_0_s00(%d) — "
                   "the snow->rain TARGET cross-fade (the 512-tick sine "
                   "ramp, particle.c:3881+; %s)\n", step, r->arg0, src);
        break;
    default:
        sh1_weather_cutscene_env_set(r->overlay, r->arg0,
                                     (unsigned)r->arg1);
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: Particle_EnvironmentSet(%d, %d) "
                   "— the recipe re-pack (arg1 127 keeps the draw case; "
                   "arg0 2 = snow + wind; E0CB0 + the D0A60 merge, "
                   "particle.c:3733+; %s)\n",
                   step, r->arg0, r->arg1, src);
        break;
    }
}

/* the ONE-SHOT weather rows — the envSet/target/arg3-0 forms at their
 * step entry. The engine's `== N` pre-switch guard is a step-entry
 * ONE-SHOT because the case-N body increments the SAME tick (ENDAA
 * case 31, map7_s03_3.c:7537/:7560; ENDBA case 8, :7759/:7789), and
 * RSU's in-switch forms are the case bodies' own one-shots
 * (map6_s00.c:184-186 case 0, :236-237 case 10 — both bodies increment
 * the same tick, :191/:240) */
static void sem_weather_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semWeathersN > 0) {
        for (int i = 0; i < p->semWeathersN; i++) {
            const Sh1DmsSemWeather *r = &p->semWeathers[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (r->repeat) continue;   /* the window rows ride the tick */
            sem_weather_fire(p, step, r, 0, "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nWeathers; i++) {
            const Sh1SemCWeather *cr = &cd->weathers[i];
            if (cr->fnGroup != fn || cr->step != step) continue;
            if (cr->repeat) continue;
            Sh1DmsSemWeather tmp;
            memset(&tmp, 0, sizeof(tmp));
            tmp.step = cr->step; tmp.fnGroup = cr->fnGroup;
            tmp.form = cr->form; tmp.arg0 = cr->arg0;
            tmp.arg1 = cr->arg1; tmp.stepGe = cr->stepGe;
            tmp.repeat = cr->repeat;
            snprintf(tmp.overlay, sizeof(tmp.overlay), "%s", cr->overlay);
            sem_weather_fire(p, step, &tmp, 0, "the compiled row");
        }
    }
}

/* the PER-TICK weather window — the pre-switch `>= N` SystemUpdate
 * arm (ENDAA's `if (steps[0] >= 31)`, map7_s03_3.c:7263-7266; ENDBA's
 * `>= 8`, :7670-7673): fires EVERY walk tick from the gate step on,
 * arg3 = (step != gate) — 0 at the entry tick (the re-init), 1 every
 * later tick (the draw arm). The row is repeat "tick" with stepGe. */
static void sem_weather_tick(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semWeathersN > 0) {
        for (int i = 0; i < p->semWeathersN; i++) {
            const Sh1DmsSemWeather *r = &p->semWeathers[i];
            if (r->fnGroup != fn || !r->repeat) continue;
            if (r->stepGe < 0 || step < r->stepGe) continue;
            sem_weather_fire(p, step, r, step != r->stepGe,
                             "the embed's row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nWeathers; i++) {
            const Sh1SemCWeather *cr = &cd->weathers[i];
            if (cr->fnGroup != fn || !cr->repeat) continue;
            if (cr->stepGe < 0 || step < cr->stepGe) continue;
            Sh1DmsSemWeather tmp;
            memset(&tmp, 0, sizeof(tmp));
            tmp.step = cr->step; tmp.fnGroup = cr->fnGroup;
            tmp.form = cr->form; tmp.arg0 = cr->arg0;
            tmp.arg1 = cr->arg1; tmp.stepGe = cr->stepGe;
            tmp.repeat = cr->repeat;
            snprintf(tmp.overlay, sizeof(tmp.overlay), "%s", cr->overlay);
            sem_weather_fire(p, step, &tmp, step != cr->stepGe,
                             "the compiled row");
        }
    }
}

/* W207: the DEFAULT-CLAUSE weather rows — the step==-1 sentinel (RSU's
 * terminal `default:` instant-rain pair, map6_s00.c:303-304), fired at
 * the walk's END paths exactly like the default-clause sfx/spawn rows
 * (the same -1 form, sem_default_sfx_rows' law). */
static void sem_weather_default_rows(Sh1DmsPlayer *p) {
    const int fn = p->semFnIdx;
    if (p->semWeathersN > 0) {
        for (int i = 0; i < p->semWeathersN; i++) {
            const Sh1DmsSemWeather *r = &p->semWeathers[i];
            if (r->fnGroup != fn || r->step != -1) continue;
            sem_weather_fire(p, -1, r, 0, "the default-clause row");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nWeathers; i++) {
            const Sh1SemCWeather *cr = &cd->weathers[i];
            if (cr->fnGroup != fn || cr->step != -1) continue;
            Sh1DmsSemWeather tmp;
            memset(&tmp, 0, sizeof(tmp));
            tmp.step = cr->step; tmp.fnGroup = cr->fnGroup;
            tmp.form = cr->form; tmp.arg0 = cr->arg0;
            tmp.arg1 = cr->arg1; tmp.stepGe = cr->stepGe;
            tmp.repeat = cr->repeat;
            snprintf(tmp.overlay, sizeof(tmp.overlay), "%s", cr->overlay);
            sem_weather_fire(p, -1, &tmp, 0, "the default-clause row");
        }
    }
}

/* W181 (blood audit): THE CUTSCENE BLOOD FIRE — the row's spawn
 * position + the emitter-chara stand-in. The engine's AMUSE1 form
 * rotates SVECTOR(10,-17,30) Q8 through HarryBone_RightHand's world
 * matrix (func_800E73B4, map6_s04_2.c:3883-3895) and the LAST3 form
 * adds (0.2,-0.9,0.2) Q12 to NPC0's position (map7_s03_3.c:6462-6464);
 * the walk has NO bone pipeline (the smoke family's own precedent,
 * sh1_smoke.c:156), so the offset rides in WORLD space on the DMS
 * track sample of the row's own chara (HERO / LITL) — the documented
 * deviation. The emitter chara (the engine's arg1: NPC_CHARA(0)) is
 * driven by the "MSB" DMS track (map6_s04_2.c:2703 — Cybil for
 * AMUSE1, the "Cybil!" msg at :2595; ICU/Parasite is NPC1, :2704)
 * and by NPC0 = LITL for LAST3. */
/* the emitter chara's DMS position. W183 (the corrected comment): the
 * engine's arg1 NPC_CHARA(0) is the roster's SLOT-0 entry — the
 * npcAnim link's own slot law (MSB/Cybil for AMUSE1 per map6_s04_2.c:
 * 2703, LITL for LAST3); the code below picks the roster's first
 * non-player entry, which is NOT the same law when the roster order
 * differs from the slot order (LAST3's roster starts BAR — the pick
 * is inert there only because LAST3's size-8 row claims no emitter). */
static void sem_blood_emitter_pos(Sh1DmsPlayer *p, int32_t cpos[3]) {
    char roster[17][5];
    int n = sh1_dms_chara_roster(p, roster, 16);
    const char *em = NULL;
    for (int q = 0; q < n && !em; q++) {
        const char *cn = sh1_anm_dms_chara_name(roster[q]);
        if (cn && !strcmp(cn, "Harry")) continue;   /* the player */
        em = roster[q];      /* the first non-player entry = NPC0 */
    }
    int32_t pr[3];
    if (!em || !dms_character_transform_get(cpos, pr, em, p->timerQ12,
                                            &p->dms)) {
        cpos[0] = cpos[1] = cpos[2] = 0;
    }
}
static int sem_blood_pos(Sh1DmsPlayer *p, const Sh1DmsSemBloodSplash *r,
                         int32_t pos[3], int32_t cpos[3]) {
    int32_t pp[3], pr[3];
    if (!dms_character_transform_get(pp, pr, r->dmsChara, p->timerQ12,
                                     &p->dms)) {
        /* no track: the world origin stands in (the row still fires) */
        pp[0] = pp[1] = pp[2] = 0;
    }
    pos[0] = pp[0] + r->offXQ12;
    pos[1] = pp[1] + r->offYQ12;
    pos[2] = pp[2] + r->offZQ12;
    if (cpos) sem_blood_emitter_pos(p, cpos);
    return 1;
}

static void sem_blood_splash_apply(Sh1DmsPlayer *p, int step,
                                   const Sh1DmsSemBloodSplash *r,
                                   const char *src) {
    int32_t pos[3], cpos[3];
    sem_blood_pos(p, r, pos, cpos);
    /* the module's charaId: the corpus's emitter charas (the parasite /
     * the LittleIncubus) are neither SplitHead nor Floatstinger — 0 =
     * the common case (the depth bias 32, overridden by the size-9 33);
     * charaNpcIdx = Chara_NpcIdxGet(NPC0) = 0 (the emitter's own npc
     * slot, func_8005F6B0's D_800C42E8[i].field_1 write) */
    sh1_blood_cutscene_splash(pos[0], pos[1], pos[2], r->size, r->type,
                              0, 0, cpos[0], cpos[1], cpos[2]);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: func_8005F6B0(%s, Q12(%.3f, %.3f, "
               "%.3f), %d, %d) — the blood splash (%s; the engine's own "
               "%s form)\n", step, r->dmsChara,
               pos[0] / 4096.0, pos[1] / 4096.0, pos[2] / 4096.0,
               r->size, r->type, src,
               r->repeat == 1 ? "window re-fire" :
               r->repeat == 2 ? "accumulator re-fire" : "one-shot");
}

/* the ONE-SHOT blood rows — the once-mode splash, the pools, and the
 * clears (fired at the step's entry, the engine's once-per-visit case
 * law — HP1F03 case 0's three pools, map3_s00_2.c:163-165, run in a
 * case that advances the same tick). Also re-arms the interval
 * accumulator at the interval row's own step entry. */
static void sem_blood_group(Sh1DmsPlayer *p, int step) {
    const int fn = p->semFnIdx;
    if (p->semBloodSplashN > 0) {
        for (int i = 0; i < p->semBloodSplashN; i++) {
            const Sh1DmsSemBloodSplash *r = &p->semBloodSplash[i];
            if (r->fnGroup != fn) continue;
            if (r->step == step && r->repeat == 0)
                sem_blood_splash_apply(p, step, r, "the embed's row");
            if (r->step == step && r->repeat == 2)
                p->semBloodAccQ12 = 0;   /* sysStateStepData[0] at entry */
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nBloodSplashes; i++) {
            const Sh1SemCBloodSplash *r = &cd->bloodSplashes[i];
            if (r->fnGroup != fn || r->step != step) continue;
            if (r->repeat == 0) {
                Sh1DmsSemBloodSplash tmp;
                memset(&tmp, 0, sizeof(tmp));
                tmp.step = r->step; tmp.fnGroup = r->fnGroup;
                tmp.size = r->size; tmp.type = r->type;
                tmp.posMode = r->posMode; tmp.repeat = r->repeat;
                snprintf(tmp.dmsChara, sizeof(tmp.dmsChara), "%s",
                         r->dmsChara);
                tmp.offXQ12 = r->offXQ12; tmp.offYQ12 = r->offYQ12;
                tmp.offZQ12 = r->offZQ12;
                tmp.winLoQ12 = r->winLoQ12; tmp.winHiQ12 = r->winHiQ12;
                tmp.intervalQ12 = r->intervalQ12;
                sem_blood_splash_apply(p, step, &tmp, "the compiled row");
            }
            if (r->repeat == 2)
                p->semBloodAccQ12 = 0;
        }
    }
    if (p->semBloodPoolsN > 0) {
        for (int i = 0; i < p->semBloodPoolsN; i++) {
            const Sh1DmsSemBloodPool *r = &p->semBloodPools[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_blood_cutscene_pool(r->xQ12, r->yQ12, r->zQ12,
                                    r->radius, r->colorArg, r->growthArg);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: func_800625F4(Q12(%.2f, %.2f, "
                       "%.2f), %d, %d, %d) — the blood pool (the embed's "
                       "row)\n", step, r->xQ12 / 4096.0, r->yQ12 / 4096.0,
                       r->zQ12 / 4096.0, r->radius, r->colorArg,
                       r->growthArg);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nBloodPools; i++) {
            const Sh1SemCBloodPool *r = &cd->bloodPools[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_blood_cutscene_pool(r->xQ12, r->yQ12, r->zQ12,
                                    r->radius, r->colorArg, r->growthArg);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: func_800625F4(Q12(%.2f, %.2f, "
                       "%.2f), %d, %d, %d) — the blood pool (the compiled "
                       "row)\n", step, r->xQ12 / 4096.0, r->yQ12 / 4096.0,
                       r->zQ12 / 4096.0, r->radius, r->colorArg,
                       r->growthArg);
        }
    }
    if (p->semBloodClearsN > 0) {
        for (int i = 0; i < p->semBloodClearsN; i++) {
            const Sh1DmsSemBloodClear *r = &p->semBloodClears[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_blood_cutscene_clear(r->filtered);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: func_8005E70C() — the %s blood "
                       "clear (the embed's row)\n", step,
                       r->filtered ? "FILTERED type-1" : "full");
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nBloodClears; i++) {
            const Sh1SemCBloodClear *r = &cd->bloodClears[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sh1_blood_cutscene_clear(r->filtered);
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: func_8005E70C() — the %s blood "
                       "clear (the compiled row)\n", step,
                       r->filtered ? "FILTERED type-1" : "full");
        }
    }
}

/* the PER-TICK blood re-fires — the engine's case body runs EVERY tick
 * the step holds: the AMUSE1 window (func_800E73B4(g_Cutscene_Timer)
 * called every tick of case 2 AFTER Event_CutsceneTimerAdvance,
 * map6_s04_2.c:2491-2494; the splash re-fires while the ADVANCED timer
 * is strictly inside (Q12(6.0), Q12(8.0)) — func_800E73B4's own `if`,
 * map6_s04_2.c:3888) and the LAST3 accumulator (sysStateStepData[0]
 * += g_DeltaTime; if (> Q12(0.3)) { fire; -= Q12(0.2); -= Rng(0,
 * Q12(0.1)-1); }, map7_s03_3.c:6457-6468 — one Rng_Rand16 draw before
 * the fire, map7_s03_3.c:6461). The emitter-follow target rides the
 * same per-tick pass (the engine re-reads the claimed NPC's position
 * every tick — the map6_s04_2.c:3885-3892 RightHand recompute) —
 * only rows whose size claims a
 * slot (arg2 != 8, func_8005F6B0 :877-904; LAST3's size 8 claims none). */
static void sem_blood_tick(Sh1DmsPlayer *p, int step, double dt) {
    const int fn = p->semFnIdx;
    if (p->semBloodSplashN > 0) {
        for (int i = 0; i < p->semBloodSplashN; i++) {
            const Sh1DmsSemBloodSplash *r = &p->semBloodSplash[i];
            if (r->fnGroup != fn) continue;
            if (r->repeat == 1 && r->step == step &&
                p->timerQ12 > r->winLoQ12 && p->timerQ12 < r->winHiQ12)
                sem_blood_splash_apply(p, step, r, "the embed's row");
            if (r->repeat == 2 && r->step == step) {
                p->semBloodAccQ12 += DMS_DT_Q12(dt);
                if (p->semBloodAccQ12 > r->intervalQ12) {
                    sem_blood_splash_apply(p, step, r, "the embed's row");
                    /* W183: Q12(0.2f) = (s32)(0.2f*4096) = 819 — the
                     * TO_FIXED C-truncation law (fixed_point.h:30-31),
                     * NOT 2048 (the old value halved the re-fire rate);
                     * the RNG span is Rng_GenerateIntFromInput(rand, 0,
                     * Q12(0.1f)-1) = rand % 409 (inclusive bounds,
                     * rng.h:62-63; Q12(0.1f) truncates to 409), NOT 410
                     * (map7_s03_3.c:6467-6468 verbatim). */
                    p->semBloodAccQ12 -= 819;       /* Q12(0.2f) */
                    p->semBloodRng = p->semBloodRng * 1664525u + 1013904223u;
                    p->semBloodAccQ12 -= (int32_t)(
                        (uint32_t)(p->semBloodRng >> 17) % 409u);
                }
            }
            if (r->size != 8) {   /* the emitter-claiming rows only */
                int32_t cpos[3];
                sem_blood_emitter_pos(p, cpos);
                sh1_blood_emitter_follow(0, cpos[0], cpos[1], cpos[2]);
            }
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nBloodSplashes; i++) {
            const Sh1SemCBloodSplash *r = &cd->bloodSplashes[i];
            if (r->fnGroup != fn) continue;
            if (r->repeat == 1 && r->step == step &&
                p->timerQ12 > r->winLoQ12 && p->timerQ12 < r->winHiQ12) {
                Sh1DmsSemBloodSplash tmp;
                memset(&tmp, 0, sizeof(tmp));
                tmp.step = r->step; tmp.fnGroup = r->fnGroup;
                tmp.size = r->size; tmp.type = r->type;
                tmp.posMode = r->posMode; tmp.repeat = r->repeat;
                snprintf(tmp.dmsChara, sizeof(tmp.dmsChara), "%s",
                         r->dmsChara);
                tmp.offXQ12 = r->offXQ12; tmp.offYQ12 = r->offYQ12;
                tmp.offZQ12 = r->offZQ12;
                tmp.winLoQ12 = r->winLoQ12; tmp.winHiQ12 = r->winHiQ12;
                tmp.intervalQ12 = r->intervalQ12;
                sem_blood_splash_apply(p, step, &tmp, "the compiled row");
            }
            if (r->repeat == 2 && r->step == step) {
                p->semBloodAccQ12 += DMS_DT_Q12(dt);
                if (p->semBloodAccQ12 > r->intervalQ12) {
                    Sh1DmsSemBloodSplash tmp;
                    memset(&tmp, 0, sizeof(tmp));
                    tmp.step = r->step; tmp.fnGroup = r->fnGroup;
                    tmp.size = r->size; tmp.type = r->type;
                    tmp.posMode = r->posMode; tmp.repeat = r->repeat;
                    snprintf(tmp.dmsChara, sizeof(tmp.dmsChara), "%s",
                             r->dmsChara);
                    tmp.offXQ12 = r->offXQ12; tmp.offYQ12 = r->offYQ12;
                    tmp.offZQ12 = r->offZQ12;
                    sem_blood_splash_apply(p, step, &tmp, "the compiled row");
                    /* W183: the same truncation-law fix — 819 / %409
                     * (see the embed site's note above). */
                    p->semBloodAccQ12 -= 819;       /* Q12(0.2f) */
                    p->semBloodRng = p->semBloodRng * 1664525u + 1013904223u;
                    p->semBloodAccQ12 -= (int32_t)(
                        (uint32_t)(p->semBloodRng >> 17) % 409u);
                }
            }
            if (r->size != 8) {   /* the emitter-claiming rows only */
                int32_t cpos[3];
                sem_blood_emitter_pos(p, cpos);
                sh1_blood_emitter_follow(0, cpos[0], cpos[1], cpos[2]);
            }
        }
    }
}

/* W199 (the UFO spawn audit): THE PER-TICK SAUCER FAMILY — the engine's
 * case body re-runs Particle_UfoSpawn EVERY game frame the step holds
 * (the particle is ONE-SHOT, ufo.c:65), and the loop-form sites also
 * advance their own emitter motion EVERY tick (the drift/bob/flight/
 * ring/expansion/ascent laws are the case bodies' OWN statements — each
 * driver's law below replicates its fn's exact statement order, the
 * cites on every block). The stepData twin (semUfoStepDataQ12) resets at
 * every step CHANGE (the engine's SysWork_StateStepIncrement/Set both
 * clear sysStateStepData[0], game.h:448-488); the UFO5 tail accumulator
 * (semUfoTailAccQ12 = D_800D3C8C) does NOT (case-0 init, the post-
 * switch advance only, map6_s02_2.c:437/:576); semUfoBobDir carries the
 * per-driver latch twins (UFO2's D_800D7D95 vy-bob direction,
 * UFO3's D_800F035D teleport latch — one driver per arm, never both).
 */
static void sem_ufo_tick(Sh1DmsPlayer *p, int step, double dt) {
    const int fn = p->semFnIdx;
    if (p->semUfoSpawnsN == 0) return;
    if (step != p->semUfoLastStep) {
        p->semUfoLastStep = step;
        p->semUfoStepDataQ12 = 0;   /* the StateStep* clear law */
    }
    const int32_t dtQ12 = DMS_DT_Q12(dt);
    const int ov = p->semUfoOverlay;
    uint32_t tmask = 0;        /* the tail print's live-mask trace */
    /* the row lookup: embed-first, the compiled twin the fallback (the
     * fire family's law) */
    for (int pass = 0; pass < 2; pass++) {
        int n = pass == 0 ? p->semUfoSpawnsN : 0;
        const Sh1DmsSemUfoSpawn *rows = p->semUfoSpawns;
        if (pass == 1) {
            const Sh1SemCDriver *cd = sem_cdrv(p);
            if (!cd || !cd->nUfoSpawns || p->semUfoSpawnsN > 0) break;
            n = cd->nUfoSpawns;
        }
        for (int i = 0; i < n; i++) {
            const Sh1DmsSemUfoSpawn *r = pass == 0 ?
                &rows[i] : NULL;
            Sh1DmsSemUfoSpawn tmp;
            if (pass == 1) {
                const Sh1SemCUfoSpawn *cr = &sem_cdrv(p)->ufoSpawns[i];
                tmp.step = cr->step; tmp.fnGroup = cr->fnGroup;
                tmp.sizeQ12 = cr->sizeQ12; tmp.jitterQ12 = cr->jitterQ12;
                tmp.flags = cr->flags; tmp.emitters = cr->emitters;
                tmp.tail = cr->tail;
                r = &tmp;
            }
            if (r->fnGroup != fn || r->step != step) continue;
            if (!r->tail) {
                /* ---- the IN-SWITCH rows: the case body's own order ----
                 * UFO1 case 9 (map1_s03.c:1539-1546): spawn FIRST, then
                 * stepData += dt, then the drift gates.
                 * UFO2 case 9 (map4_s05.c:426-452): spawn, then += dt,
                 * then the bob (after 1.5 s) + the vx drift (after 0.5 s).
                 * UFO3 case 9 (map5_s01.c:894-1015): stepData += dt FIRST,
                 * the 63-bucket flight switch, the vy/vz drift, then spawn.
                 * UFO4 case 9 (map6_s01_2.c:801-826): the ring expansion
                 * (reads the PREVIOUS tick's stepData), the spawn loop,
                 * then stepData += dt. */
                if (ov == 0 && step == 9) {
                    sh1_ufo_cutscene_spawn(r->sizeQ12, r->jitterQ12,
                                           r->flags, ~0u);
                    int32_t x, y, z;
                    sh1_ufo_cutscene_emitter_get(0, &x, &y, &z);
                    p->semUfoStepDataQ12 += dtQ12;
                    if (p->semUfoStepDataQ12 > 16384) {   /* Q12(4.0f) */
                        x += (int32_t)(((int64_t)dtQ12 * -4915) >> 12);
                        y += (int32_t)(((int64_t)dtQ12 * -1638) >> 12);
                        sh1_ufo_cutscene_emitter_set(0, x, y, z);
                    }
                } else if (ov == 1 && step == 9) {
                    sh1_ufo_cutscene_spawn(r->sizeQ12, r->jitterQ12,
                                           r->flags, ~0u);
                    int32_t x, y, z;
                    sh1_ufo_cutscene_emitter_get(0, &x, &y, &z);
                    p->semUfoStepDataQ12 += dtQ12;
                    if (p->semUfoStepDataQ12 > 6144) {    /* Q12(1.5f) */
                        if (p->semUfoBobDir) {
                            y -= (int32_t)(((int64_t)dtQ12 * 14336) >> 12);
                            if (y < -71680) {             /* Q12(-17.5f) */
                                p->semUfoBobDir = 0;
                            }
                        } else {
                            y += (int32_t)(((int64_t)dtQ12 * 14336) >> 12);
                            if (y > -59392) {             /* Q12(-14.5f) */
                                p->semUfoBobDir = 1;
                            }
                        }
                    }
                    if (p->semUfoStepDataQ12 > 2048) {    /* Q12(0.5f) */
                        x -= (int32_t)(((int64_t)dtQ12 * 10240) >> 12);
                    }
                    sh1_ufo_cutscene_emitter_set(0, x, y, z);
                } else if (ov == 2 && step == 9) {
                    p->semUfoStepDataQ12 += dtQ12;
                    int32_t x, y, z;
                    sh1_ufo_cutscene_emitter_get(0, &x, &y, &z);
                    /* the 63-bucket flight switch (stepData / Q12(0.1f)
                     * = / 409, INTEGER division, map5_s01.c:897-1010).
                     * mulX drives vy, mulZ drives vz (the decomp's own
                     * axis naming — verified); vx never moves. */
                    int32_t mulX = 0, mulZ = 0;
                    const int32_t bkt = p->semUfoStepDataQ12 / 409;
                    switch (bkt) {
                        case 0: case 1: case 2: case 3:
                            mulX = 0; mulZ = 0; break;
                        case 4: case 5: case 6: case 11: case 12:
                        case 13: case 18: case 19: case 20:
                            mulX = -3686; mulZ = 4096; break;
                        case 7: case 8: case 9: case 10: case 14:
                        case 15: case 16: case 17: case 21: case 22:
                        case 23: case 24:
                            mulX = 4915; mulZ = 4096; break;
                        case 25:
                            if (p->semUfoBobDir == 0) {
                                y = -53248; z = 10240;   /* (:939-940) */
                                p->semUfoBobDir++;
                            }
                            /* fall through */
                        case 26: case 27: case 31: case 32: case 33:
                        case 37: case 38: case 39: case 43: case 44:
                        case 45:
                            mulX = -4915; mulZ = -4915; break;
                        case 28: case 29: case 30: case 34: case 35:
                        case 36: case 40: case 41: case 42:
                            mulX = 4915; mulZ = -4915; break;
                        case 46:
                            if (p->semUfoBobDir == 1) {
                                y = -64512; z = -50176;  /* (:975-977) */
                                p->semUfoBobDir++;
                            }
                            /* fall through */
                        case 59:
                            mulX = 0; mulZ = -6553; break;
                        case 47: case 48: case 49: case 56: case 57:
                        case 58:
                            mulX = 2457; mulZ = -6553; break;
                        case 50: case 51: case 52: case 53: case 54:
                        case 55:
                            mulX = -2457; mulZ = -6553; break;
                    }
                    if (bkt >= 60) {                      /* the default */
                        mulX = 0; mulZ = 0;
                    }
                    y += (int32_t)(((int64_t)dtQ12 * (mulX * 4)) >> 12);
                    z += (int32_t)(((int64_t)dtQ12 * (mulZ * 4)) >> 12);
                    sh1_ufo_cutscene_emitter_set(0, x, y, z);
                    sh1_ufo_cutscene_spawn(r->sizeQ12, r->jitterQ12,
                                           r->flags, ~0u);
                } else if (ov == 3 && step == 9) {
                    /* the ring expansion (map6_s01_2.c:801-819, reading
                     * the PREVIOUS tick's stepData — this tick's += dt
                     * comes AFTER the spawn at :826) */
                    int32_t vs4 = 0;
                    if (p->semUfoStepDataQ12 > 3276) {    /* Q12(0.8f) */
                        vs4 = (p->semUfoStepDataQ12 - 3276) >> 2;
                        if (vs4 > 1024) vs4 = 1024;       /* Q12(0.25f) */
                        vs4 = 4096 - sh_math_cos(vs4);
                    }
                    for (int i = 0; i < r->emitters && i < 5; i++) {
                        int32_t x, y, z;
                        sh1_ufo_cutscene_emitter_get(i, &x, &y, &z);
                        if (vs4 > 0 || p->semUfoStepDataQ12 > 3276) {
                            const int32_t rv =
                                sh1_ufo_cutscene_ring_vy(i);
                            int64_t t = ((vs4 * (int64_t)rv) >> 12) + rv;
                            t = (t * 4915) >> 12;    /* * 1.2f, TO_FIXED */
                            const int32_t ang = (i << 12) / 5;
                            x += (int32_t)(((int64_t)dtQ12 *
                                (int32_t)(((int64_t)t *
                                sh_math_sin(ang)) >> 12)) >> 12);
                            y += (int32_t)(((int64_t)dtQ12 *
                                (int32_t)(((int64_t)t *
                                sh_math_cos(ang)) >> 12)) >> 12);
                            sh1_ufo_cutscene_emitter_set(i, x, y, z);
                        }
                    }
                    sh1_ufo_cutscene_spawn(r->sizeQ12, r->jitterQ12,
                                           r->flags, ~0u);
                    p->semUfoStepDataQ12 += dtQ12;
                } else {
                    /* steps 6/7/8 (all drivers) + the drivers without a
                     * motion law at this step: the plain per-frame loop */
                    sh1_ufo_cutscene_spawn(r->sizeQ12, r->jitterQ12,
                                           r->flags, ~0u);
                }
            } else {
                /* ---- the UFO5 POST-SWITCH TAIL (map6_s02_2.c:572-592):
                 * D_800D3C8C += dt; per saucer: the skip gate
                 * (EventFlag_469 || acc < D_800D3C2C[i]) -> spawn, then
                 * (inside the SAME gate) the ascent drift after > 1.5 s:
                 * vx += dt*3.5, vy += dt*1.2, vz += dt*(-0.2)
                 * (Q12_MULT_FLOAT_PRECISE; TO_FIXED: 14336/4915/-819).
                 * Under the headless flags-false law EventFlag_469 stays
                 * FALSE, so the staggered table kills each saucer's
                 * spawn at its own 7.0-7.9 s mark. */
                p->semUfoTailAccQ12 += dtQ12;
                uint32_t mask = 0;
                tmask = 0;
                const int f469 = sh1x_event_flag_get(469);
                const int cnt = sh1_ufo_cutscene_count();
                for (int i = 0; i < cnt && i < 15; i++) {
                    const int skip = sh1_ufo_cutscene_skip(i);
                    if (f469 || (skip >= 0 &&
                                 p->semUfoTailAccQ12 < skip)) {
                        mask |= 1u << i;
                        tmask |= 1u << i;
                        if (p->semUfoTailAccQ12 > 6144) {
                            int32_t x, y, z;
                            sh1_ufo_cutscene_emitter_get(i, &x, &y, &z);
                            x += (int32_t)(((int64_t)dtQ12 * 14336) >> 12);
                            y += (int32_t)(((int64_t)dtQ12 * 4915) >> 12);
                            z += (int32_t)(((int64_t)dtQ12 * -819) >> 12);
                            sh1_ufo_cutscene_emitter_set(i, x, y, z);
                        }
                    }
                }
                sh1_ufo_cutscene_spawn(r->sizeQ12, r->jitterQ12,
                                       r->flags, mask);
            }
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: Particle_UfoSpawn x%d "
                       "(Q12(%d), Q12(%d), arg3 %s) — the per-frame "
                       "saucer loop (%s%s%s %04x)\n", step, r->emitters,
                       r->sizeQ12, r->jitterQ12,
                       r->flags == 2 ? "i == 0" :
                       r->flags == 1 ? "1" : "0",
                       r->tail ? "the post-switch tail, "
                         "map6_s02_2.c:578-592" : "the case body's own "
                         "loop",
                       r->tail ? ", acc " : "",
                       r->tail ? " mask " : "", r->tail ? tmask : 0);
        }
    }
}

/* ==================================================================== */
/* W201 (hum): THE SAUCER-HUM ENVELOPE — the five Channeling-Stone      */
/* drivers' looping Sfx_Unk1467 drone, driven per game tick through     */
/* sh1_audio_sfx_attributes_update (the Sd_SfxAttributesUpdate twin,     */
/* sd_call.c:502-583). ONE row per driver (embed-first, the compiled     */
/* k_semCHumLoops twin the fallback); the per-tick law:                 */
/*                                                                      */
/*   case 0      the entry one-shots fired the sfxCalls row's SD_Call     */
/*              (the KEY-ON, at FULL volume — SD_Call's vol 0 form,      */
/*              sd_call.c:121-125) EARLIER THIS TICK; the hum tick then  */
/*              fires the INITIAL attenuation r->initAtt (255 = SILENT, */
/*              the fade-in start) ONCE and clears the envelope + the   */
/*              wobble timer (the case-0 resets: map1_s03.c:1487-1489,   */
/*              map4_s05.c:368-370, map5_s01.c:838-840, map6_s01_2.c:    */
/*              731-733, map6_s02_2.c:432-434).                          */
/*   steps > 0  vol += dt*Q12(0.25f) capped Q12(0.9961f) = 4080 (the      */
/*              ramp-in — SILENT -> FULL over ~4.0 s); the fade branch   */
/*              (fadeForm 0: steps >= 10, map1_s03.c:1452 / map4_s05.c:  */
/*              :332 / map5_s01.c:805 / map6_s01_2.c:699; fadeForm 1:    */
/*              steps == 11 || == 13, map6_s02_2.c:391) vol -= dt*       */
/*              Q12(0.5f) floored 0 (the fade-out, ~2.0 s to silence).   */
/*              The update passes ~(vol >> 4) as the u8 attenuation     */
/*              (att 0 = FULL, 255 = SILENT).                            */
/*   wobble     the per-driver pitch composition (the row's wobble form, */
/*              all through the verbatim 12-bit sine LUT — sh_sine_     */
/*              table.h, Math_Sin/Cos, libkmath.s:19-50):               */
/*                0 UFO1  ((Sin(t>>2)*2) + Cos(t>>4) +                    */
/*                        Cos(Sin((t>>2)*2))) >> 9 (map1_s03.c:1446-     */
/*                        1452; the timer += dt at the FN END :1577 —    */
/*                        timerPhase 1)                                  */
/*                1 UFO2  ((Sin(t>>1)*2) + Cos(t>>4) +                    */
/*                        Cos(Cos(t>>1))) >> 9 (map4_s05.c:318-330)      */
/*                2 UFO3  (((Sin(t>>2)*2) + Sin(t>>3)) +                  */
/*                        Sin(Cos(t>>4))) >> 8 (map5_s01.c:796-804)     */
/*                3 UFO4  pitch 0 ALWAYS (map6_s01_2.c:686-695: the      */
/*                        wobble math is dead code — the results are     */
/*                        discarded)                                    */
/*                4 UFO5  ((Sin(t>>3)*2) + Cos(t>>4) +                    */
/*                        Sin(Cos(t>>4))) >> 9 with the DOUBLE timer     */
/*                        advance (map6_s02_2.c:375-385, t += dt twice  */
/*                        :386-387)                                     */
/*   key-off    the sfxCalls stop rows own it (UFO1 map1_s03.c:1573,    */
/*              UFO3 map5_s01.c:1036, UFO4 map6_s01_2.c:849, UFO5's     */
/*              non-469 default map6_s02_2.c:567); UFO2 has NO stop      */
/*              (map4_s05.c:475-489) — the hum fades to register 0 and  */
/*              the voice leaks SILENTLY, the engine's own law. THIS    */
/*              IS THE UFO2 VERDICT'S FIX: the owner's "full volume     */
/*              forever" was the port artifact of the key-on row firing  */
/*              at FULL volume with the whole envelope family absent —  */
/*              with this law the hum fades in, wobbles, and fades to   */
/*              silence; only the inaudible keyed-on voice remains.     */
/*                                                                      */
/* W205 (the union note): this general form REPLACED the W203-B era's   */
/* UFO2-only tick — the earlier law gated the whole tick on the ACTIVE- */
/* DMS segment name (`if (!p->semSegDms[0] ||                            */
/* strcmp(p->semSegDms, "UFO2") != 0) return;`) and hardcoded the row     */
/* values (1467/255/1024/4080/2048/ge10/ufo2/timerPhase 0/no-stop); the */
/* rows now carry the same five constants per driver and the row        */
/* lookup (fnGroup) replaces the name gate — UFO2's E2E law is the      */
/* SAME (the row's fields are the old literals verbatim).              */
/* ==================================================================== */
static int sem_hum_wobble(const Sh1DmsSemHumLoop *r, int32_t t) {
    switch (r->wobble) {
    case 0:  {   /* UFO1 — map1_s03.c:1446-1452 */
        const int32_t tmp1 = t >> 2;
        const int32_t sin0 = sh_math_sin(tmp1);
        const int32_t cos0 = sh_math_cos(t >> 4);
        return ((sin0 * 2) + cos0 +
                sh_math_cos(sh_math_sin(tmp1 * 2))) >> 9;
    }
    case 1:  {   /* UFO2 — map4_s05.c:318-330 */
        const int32_t tmp1 = t >> 1;
        const int32_t sin0 = sh_math_sin(tmp1);
        const int32_t cos0 = sh_math_cos(t >> 4);
        const int32_t pitch = ((sin0 * 2) + cos0 +
                 sh_math_cos(sh_math_cos(tmp1))) >> 9;
        return pitch;
    }
    case 2:  {   /* UFO3 — map5_s01.c:796-804 */
        const int32_t sin0 = sh_math_sin(t >> 2);
        const int32_t sin1 = sh_math_sin(t >> 3);
        return (((sin0 * 2) + sin1) +
                sh_math_sin(sh_math_cos(t >> 4))) >> 8;
    }
    case 4:  {   /* UFO5 — map6_s02_2.c:375-385 */
        return ((sh_math_sin(t >> 3) * 2) + sh_math_cos(t >> 4) +
                sh_math_sin(sh_math_cos(t >> 4))) >> 9;
    }
    default:     /* 3 = UFO4 — the dead-code form, pitch 0 always */
        return 0;
    }
}

static void sem_hum_tick(Sh1DmsPlayer *p, int step, double dt) {
    const int fn = p->semFnIdx;
    /* the row lookup: embed-first, the compiled twin the fallback (the
     * fire family's law — the GLB embeds that predate W201 carry no
     * humLoops, so the compiled table serves them) */
    const Sh1DmsSemHumLoop *r = NULL;
    for (int i = 0; i < p->semHumLoopsN; i++)
        if (p->semHumLoops[i].fnGroup == fn) {
            r = &p->semHumLoops[i];
            break;
        }
    if (!r) {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        if (!cd || !cd->nHumLoops) return;
        for (int i = 0; i < cd->nHumLoops; i++)
            if (cd->humLoops[i].fnGroup == fn) {
                static Sh1DmsSemHumLoop tmp;
                const Sh1SemCHumLoop *s = &cd->humLoops[i];
                tmp.step = s->step;  tmp.fnGroup = s->fnGroup;
                tmp.sfxId = s->sfxId;  tmp.initAtt = s->initAtt;
                tmp.rampUpRateQ12 = s->rampUpRateQ12;
                tmp.rampUpCapQ12 = s->rampUpCapQ12;
                tmp.rampDownRateQ12 = s->rampDownRateQ12;
                tmp.fadeForm = s->fadeForm;  tmp.wobble = s->wobble;
                tmp.timerPhase = s->timerPhase;
                tmp.doubleDt = s->doubleDt;  tmp.keyOff = s->keyOff;
                r = &tmp;
                break;
            }
        if (!r) return;
    }
    if (step != r->step) {
        if (step < 0) return;   /* the default: the engine's driver has
                                * already left (SysWork_StateSetNext,
                                * map1_s03.c:1561) — no update fires; the
                                * stop rows own the key-off */
    }
    const int32_t dtQ12 = DMS_DT_Q12(dt);
    p->semHumLastStep = step;
    if (step == r->step) {
        /* the case-0 tick: the key-on already fired (the sfxCalls
         * row's SD_Call, the entry one-shots earlier this tick); the
         * INITIAL attenuation + the case-0 resets fire ONCE — the
         * engine's literal form (Q8_CLAMPED(1.0f) = 255 = MUTE,
         * map4_s05.c:366-367; the rows carry it as initAtt):
         * sh1_audio_sfx_attributes_update(1467, 0, 255, 0) */
        if (!p->semHumKeyed) {
            p->semHumKeyed = 1;
            sh1_audio_sfx_attributes_update(r->sfxId, 0, r->initAtt, 0);
            p->semHumVolQ12 = 0;
            p->semHumTQ12 = 0;
            if (sh1_dms_step_trace())
                printf("[cutscene] step 0: the saucer hum keyed + the "
                       "initial attenuation %d (Sd_SfxAttributesUpdate, "
                       "sd_call.c:502-583)\n", r->initAtt);
        }
    } else if (step > 0 || (r->fadeForm == 1 &&
                           (step == 11 || step == 13))) {
        /* the envelope branches — EVERY tick the driver holds (the
         * engine's own if-chain, run before the switch). The row
         * rates in their UFO2 literal form (the fields carry the
         * same Q12 constants the engine spells inline): rampUpRateQ12
         * = 1024 -> vol += (dtQ12 * 1024) >> 12 (Q12(0.25f)/s);
         * rampDownRateQ12 = 2048 -> vol -= (dtQ12 * 2048) >> 12
         * (Q12(0.5f)/s); the cap rampUpCapQ12 = 4080
         * (Q12(0.9961f)) — DMS_Q12_MULT_PRECISE is the same
         * (int64) product >> 12 the old inline spellings wrote. */
        const int isFade =
            r->fadeForm == 0 ? step >= 10 : (step == 11 || step == 13);
        if (isFade) {
            p->semHumVolQ12 -= DMS_Q12_MULT_PRECISE(dtQ12,
                                                   r->rampDownRateQ12);
            if (p->semHumVolQ12 < 0) p->semHumVolQ12 = 0;
        } else {
            p->semHumVolQ12 += DMS_Q12_MULT_PRECISE(dtQ12,
                                                   r->rampUpRateQ12);
            if (p->semHumVolQ12 > r->rampUpCapQ12)
                p->semHumVolQ12 = r->rampUpCapQ12;
        }
        const int pitch = sem_hum_wobble(r, p->semHumTQ12);
        /* timerPhase 0: the engine advances the timer BETWEEN the pitch
         * calc and the if-chain (map4_s05.c:330, map5_s01.c:803,
         * map6_s01_2.c:697, map6_s02_2.c:386-387 — twice for UFO5) */
        if (r->timerPhase == 0) {
            p->semHumTQ12 += dtQ12;
            if (r->doubleDt) p->semHumTQ12 += dtQ12;
        }
        /* ~(vol >> 4) as u8: the one's complement of the natural Q8
         * volume (att 0 = FULL, 255 = SILENT) */
        const int att =
            (255 - (p->semHumVolQ12 >> 4)) & 0xFF;
        sh1_audio_sfx_attributes_update(r->sfxId, 0, att, pitch);
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: the saucer hum envelope vol "
                   "%d/4080 (att %d), wobble pitch %d\n",
                   step, p->semHumVolQ12, att, pitch);
        /* timerPhase 1: the engine advances the timer at the FN END
         * (map1_s03.c:1577 — every tick, the case-0 reset above has
         * already run) */
        if (r->timerPhase == 1) p->semHumTQ12 += dtQ12;
    }
}

/* W231 (the sfx falloff-law audit): THE PER-TICK FALLOFF CONSUMER —
 * Sfx_WithFalloffAndPitchPlay's own law, VERBATIM (sfx.c:250-296).
 * The engine's case bodies call it EVERY tick the step holds (behind
 * Event_CutsceneTimerAdvance + break), and it NEVER keys a voice: it
 * computes the balance (Vc_StereoBalanceGet — the stereo-config path,
 * sfx.c:259-266; the port's MONO mixer passes 0, the same law the hum
 * family applies, sem_hum_tick), the attenuation and the adjVol
 * ladder, then hands them to Sd_SfxAttributesUpdate alone (:295 — the
 * no-op-when-not-playing law, sd_call.c:540-543, so the ticks outside
 * the voice's own key-on..stop window are silent no-ops in the engine
 * too; the port's sh1_audio_sfx_attributes_update carries the same
 * gate, W203-B).
 *
 * The adjVol ladder, field by field (sfx.c:268-293):
 *   vol      clamped to Q8_CLAMPED(1.0f) = 255 (fixed_point.h:303-304:
 *            CLAMP(Q8(x), Q8(0.0f), Q8(1.0f) - 1) — a vol < 0 returns
 *            WITHOUT any update, :273-276);
 *   atten0   AttenuationCalc(vol, pos, falloff) = (vol * dist) /
 *            falloff — the s32 TRUNCATING division (C semantics);
 *   unkVol   vol - 255;
 *   the gate (atten0 - unkVol) >= 255 || (…same…) >= 0;
 *   atten2   atten0 - unkVol; adjVol = 255 when atten2 >= 255 (the
 *            FAR-FIELD law: the u16 adjVol carries 255 = MUTE in Sd's
 *            inverted domain, sd_call.c:551-552 — convertedVol =
 *            volumeLeft - (volumeLeft*vol)/255), else
 *   atten1   (u8)(atten0 - (vol + 1)) — THE u8 WRAP IS THE LAW (the
 *            PS1 quirk: AMUSE1's vol 32 at dist 1.62 m gives atten0 3
 *            and adjVol (u8)(3 - 33) = 226; at 0.40 m atten0 0 and
 *            adjVol 223 — the trace's own key-on contrast is 191,
 *            evidence/w182s1/eng_out/AMUSE1.0.txt.gz T 312);
 *   else     adjVol = Q8(0.0f) = 0 (unreachable for vol <= 255 — the
 *            honest verbatim branch).
 * dist = |PLAYER_CHARA().position - pos| in Q12 — Math_Vector3Mag-
 * CalcSafe VERBATIM (math.h:215-216: Q6_TO_Q12(SquareRoot0(SQUARE(
 * Q12_TO_Q6(x)) + ...)); Q12_TO_Q6 is >>6, Q6_TO_Q12 is <<6,
 * SquareRoot0 the GTE floor sqrt — the dms_vec2_mag idiom's own 3D
 * form, sh1_dms.c:14387). The listener pair: the SOURCE is the
 * &NPC_CHARA(n).position live DMS sample (the driver's own pre-switch
 * feed row — sem_sfxpos_row_fire's resolution law), the PLAYER is the
 * DMS "HERO" entry's own sample (the drivers' own read — the same
 * pair sh1_dms_sfx_listeners applies). */
static int32_t sem_falloff_mag3_safe(int32_t x, int32_t y, int32_t z) {
    /* Math_Vector3MagCalcSafe (math.h:215-216), the dms_vec2_mag law
     * with the third axis: the Q6 squares + the GTE floor sqrt + the
     * <<6 back-scale (the products/sum in uint32 spell the engine's
     * s32 arithmetic without the UB) */
    uint32_t a = (uint32_t)(x >> 6), b = (uint32_t)(y >> 6),
             c = (uint32_t)(z >> 6);
    uint32_t s = a * a + b * b + c * c;
    uint32_t r = (uint32_t)sqrt((double)s);
    while (r > 0 && (uint64_t)r * (uint64_t)r > (uint64_t)s) r--;
    while ((uint64_t)(r + 1) * (uint64_t)(r + 1) <= (uint64_t)s) r++;
    return (int32_t)(r << 6);
}

/* the ONE row fire — the engine law above against the LIVE samples */
static void sem_falloff_row_fire(Sh1DmsPlayer *p,
                                 const Sh1DmsSemSfxFalloff *r, int step) {
    /* the case-13 window — the engine's own `if (g_Cutscene_Timer <
     * Q12(202.0f))` gate (map6_s04_2.c:2559; the W159-F2 stop row owns
     * the else side — outside the window the stop already keyed the
     * voice off and the engine does NOT call the update) */
    if (r->timerGuardOp == 1 && !(p->timerQ12 >= r->timerGuardQ12)) return;
    if (r->timerGuardOp == 2 && !(p->timerQ12 <  r->timerGuardQ12)) return;
    if (r->timerGuardOp == 3 && !(p->timerQ12 >  r->timerGuardQ12)) return;
    if (r->timerGuardOp == 4 && !(p->timerQ12 <= r->timerGuardQ12)) return;
    /* the SOURCE position — the &NPC_CHARA(n).position live DMS sample
     * (the slot's dmsReads entry, the engine's own pre-switch feed
     * write, map6_s04_2.c:2704; a failed sample fires at the origin —
     * the HERO-listener zero law, sh1_dms_sfx_listeners) */
    int32_t sp[3] = { 0, 0, 0 }, srot[3];
    if (r->posSource == 1) {
        const char *entry = NULL;
        for (int i = 0; i < p->semDmsReadsN; i++) {
            const Sh1DmsSemDmsRead *dr = &p->semDmsReads[i];
            if (dr->npc != r->npcSlot) continue;
            if (dr->fnGroup == p->semFnIdx) { entry = dr->name; break; }
            if (!entry) entry = dr->name;
        }
        if (entry)
            dms_character_transform_get(sp, srot, entry, p->timerQ12,
                                        &p->dms);
    }
    /* the PLAYER position — the DMS HERO entry's own sample at the
     * walk's timer (the drivers' own read; the falloff listener,
     * sfx.c:244-246) */
    int32_t pp[3] = { 0, 0, 0 }, prot[3];
    if (!dms_character_transform_get(pp, prot, "HERO", p->timerQ12,
                                     &p->dms)) {
        pp[0] = pp[1] = pp[2] = 0;
    }
    /* dist = |PLAYER - source| in Q12 (Math_Vector3MagCalcSafe) */
    const int32_t dist = sem_falloff_mag3_safe(pp[0] - sp[0],
                                               pp[1] - sp[1],
                                               pp[2] - sp[2]);
    /* THE ENGINE LADDER (sfx.c:268-293) — VERBATIM */
    int32_t vol = r->volQ8;
    if (vol > 255) vol = 255;                 /* Q8_CLAMPED(1.0f) =
                                              * CLAMP(256, 0, 255) */
    if (vol < 0) return;                      /* :273-276 — no update */
    const int32_t atten0 = vol * dist / r->falloffQ12;  /* s32 / trunc */
    const int32_t unkVol = vol - 255;
    int32_t adjVol;
    if ((atten0 - unkVol) >= 255 || (atten0 - unkVol) >= 0) {
        const int32_t atten2 = atten0 - unkVol;
        adjVol = 255;                         /* Q8_CLAMPED(1.0f) — the
                                              * FAR FIELD: 255 = MUTE */
        if (atten2 < 255)
            adjVol = (int32_t)(uint8_t)(atten0 - (vol + 1)); /* THE u8
                                                  * WRAP — the PS1 law */
    } else {
        adjVol = 0;                           /* Q8(0.0f) */
    }
    /* balance 0: the port's MONO mixer (the hum family's own law —
     * Vc_StereoBalanceGet is the engine's stereo-config path only);
     * the (uint8_t) re-cast spells the q0_8 param's own truncation
     * (the u16 adjVol carries at most 255 — the far-field MUTE in
     * Sd's inverted domain, sd_call.c:551-552) */
    sh1_audio_sfx_attributes_update(r->sfxId, 0,
                                    (int)(uint8_t)adjVol, r->pitch);
    if (sh1_dms_step_trace())
        printf("[cutscene] step %d: Sfx_WithFalloffAndPitchPlay(%d, "
               "&NPC_CHARA(%d).position, %d, Q12(%.1f), %d) — dist %.2f m, "
               "atten0 %d, adjVol %d (the Sd_SfxAttributesUpdate "
               "overwrite, sfx.c:295)\n",
               step, r->sfxId, r->npcSlot, r->volQ8,
               (double)r->falloffQ12 / 4096.0, r->pitch,
               (double)dist / 4096.0, atten0, (int)(uint8_t)adjVol);
}

/* the per-tick dispatch — every row whose (fnGroup, step) is CURRENT
 * fires (the engine's own case-body law); a step outside the rows'
 * windows never ticks (the 202 stop row already owns the voice past
 * the case-13 window — the engine calls NOTHING there) */
static void sem_falloff_tick(Sh1DmsPlayer *p, int step, double dt) {
    (void)dt;   /* the law has no dt term — the position samples carry
                 * the per-tick variation */
    const int fn = p->semFnIdx;
    /* the embed-first row source (the loader armed BOTH routes into
     * the same p->semFalloffLoops array; a pre-W231 GLB embed carries
     * no sfxFalloffLoops — the compiled twin serves, the hum family's
     * own fallback law) */
    if (p->semFalloffLoopsN > 0) {
        for (int i = 0; i < p->semFalloffLoopsN; i++) {
            const Sh1DmsSemSfxFalloff *r = &p->semFalloffLoops[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_falloff_row_fire(p, r, step);
        }
        return;
    }
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd || !cd->nSfxFalloffs) return;
    for (int i = 0; i < cd->nSfxFalloffs; i++) {
        static Sh1DmsSemSfxFalloff tmp;
        const Sh1SemCSfxFalloff *s = &cd->sfxFalloffs[i];
        if (s->fnGroup != fn || s->step != step) continue;
        tmp.step = s->step;  tmp.fnGroup = s->fnGroup;
        tmp.sfxId = s->sfxId;  tmp.volQ8 = s->volQ8;
        tmp.falloffQ12 = s->falloffQ12;  tmp.pitch = s->pitch;
        tmp.posSource = s->posSource;  tmp.npcSlot = s->npcSlot;
        tmp.timerGuardQ12 = s->timerGuardQ12;
        tmp.timerGuardOp = s->timerGuardOp;
        sem_falloff_row_fire(p, &tmp, step);
    }
}

/* the step's one-shot rows — fired ONCE per step visit (the entered
 * latch); the scrub-back re-arms (a replay re-fires, the PoC's viewer
 * semantics — the engine is linear) */
/* W134-W2b: THE LIGHTNING HOOK TABLE — the A6 §4 storyboard's case
 * rows (each cites the decomp site; the map7_s03 fx family's driver
 * surface). act: 0 state_set, 1 static_on, 2 ground_static, 3 epilogue.
 * The fn indices: LAST12's func_800E4714 is fn group 1 (the prelude
 * func_800E3F30 is 0); LAST5's func_800E70F0 fn 0, func_800E7380 fn 1. */
typedef struct { const char *dms; int fn, step, act, arg; } Sh1SemLnHook;
static const Sh1SemLnHook k_semLnHooks[] = {
    /* E14: func_800E1788(1) — the birth flash, case 19 (:5995) */
    { "LAST12", 1, 19, 0, 1 },
    /* E15: case 22's t>230 sub-branch -> state 2 (the threshold block
     * below handles t>230/t>285; this row fires the entry default) */
    { "LAST12", 1, 22, 0, 2 },
    /* E16: the ground-static arm, case 25 (:6060, D_800F4828) */
    { "LAST12", 1, 25, 2, 1 },
    /* E20: the conversation strikes + the ramp, case 0 (:4810-4828) */
    { "LAST5", 0, 0, 0, 4 },
    /* E21+E25: the 3-bolts/frame god barrage + the static-on-Harry,
     * case 4 (:4830-4847 + :7043-7045) */
    { "LAST5", 0, 4, 0, 5 },
    { "LAST5", 0, 4, 1, 1 },
    /* W211-D: the DB154 static-on-Harry walk is gated on the global
     * step 5..7 (map7_s03_3.c:7072-7075: step >= 5 && step < 8). The
     * fn0 case-4 row arms it at step 4; the draw must not start
     * until step 5, so the arm is cleared at step 4 and re-armed at
     * step 5; the E7380 fn1 walk continues past 7, so the arm is
     * cleared again at step 8 — without it the port drew the 17 sprites
     * every tick until sh1_lightning_reset. */
    { "LAST5", 0, 4, 1, 0 },
    { "LAST5", 1, 5, 1, 1 },
    { "LAST5", 1, 8, 1, 0 },
    /* E36: the death strikes state 7, the E7380 case 0 (:7107) */
    { "LAST5", 1, 0, 0, 7 },
    /* E37: state 8 + the epilogue dolly, case 5 (:7141 + :7196-7220) */
    { "LAST5", 1, 5, 0, 8 },
    /* W224 (the E62CC rows, map31 §1): THE GOD-BIRTH LIGHTNING CHOREOGRAPHY —
     * func_800E62CC's own func_800E1788 writes, the whole death-to-birth
     * sequence (every row cites the decomp site; the states resolve through
     * the ported D_800ED274 table g_lnTable, sh1_lightning.c's
     * ln_state_machine cases 11-15):
     *   step 5  state 11 (row [10], the incubus-death beam)  :6658
     *   step 7  state 12 (row [11] then t>3.5 -> [12])        :6668
     *   step 9  state 13 (row [13] -> [14] -> [15] <-> [14],
     *           the oscillating pair, decomp "@bug Missed break"
     *           :4769)                                       :6691
     *   step 13 state 14 (row [16], 4 s then the final strike) :6729
     *   step 17 state 15 (row [17])                            :6751
     * The fn group is LAST4 fnGroup 0 (func_800E62CC — the standalone
     * --cutscene LAST4 boot walks it; the E3B6C arm's natural flag-578
     * route is the documented remainder, map31 §0). */
    /* W231: THE E62CC EPILOGUE-STATIC LIFECYCLE — the LAST4 arm/clear
     * pair (func_800E62CC's OWN D_800F4820 writes, map7_s03_3.c — NOT
     * the E7380 rows above):
     *   case 0 (:6624)  D_800F4820 = 0 — the fn-ENTRY clear (written
     *                   before the increment to 1): a family left armed
     *                   by a prior walk (LAST5's own arm deliberately
     *                   survives its walk END — the W220 law) dies at
     *                   LAST4's first tick. The engine's OTHER clear
     *                   class for this family is the map-boot reset
     *                   (Map_WorldObjectsInit :8172 — the port's
     *                   scene-load sh1_lightning_reset, W231 in
     *                   sh1_main.c), which covers the fresh-load path.
     *   case 11 (:6716-6720) SysWork_StateStepIncrement(0);
     *                   D_800F4820 = 1 (:6718); D_800F4824 = 0; flag
     *                   593 — the ARM, written AFTER the increment but
     *                   consumed by the SAME tick's per-frame FX hook
     *                   (func_800E9874, :8233-8252: the update phase's
     *                   map-event fn runs first, game_sys_states.c:119,
     *                   the draw phase's hook after it, :153-156), so
     *                   the family's first render lands on the step-11
     *                   tick itself. The walk-visit fire (sem_enter_
     *                   step's hook dispatch, the step-11 tick's case
     *                   entry — the one-shot block, BEFORE the stepInc
     *                   fall-through block, the same update-phase
     *                   ordering) is the same tick: equivalent timing.
     * The arm is ARM-ONLY (act 4 — sh1_lightning_epilogue_arm): the
     * D_800ED8B0 dolly rows are func_800E7380's OWN fn tail
     * (:7196-7220, the ONLY D_800ED8B0 walker), never the E62CC
     * path's — the dolly feed gate stays OFF (W231's g_lnDollyFeedOn
     * law in sh1_lightning.c). */
    { "LAST4", 0, 0, 4, 0 },
    { "LAST4", 0, 11, 4, 1 },
    { "LAST4", 0, 5, 0, 11 },
    { "LAST4", 0, 7, 0, 12 },
    { "LAST4", 0, 9, 0, 13 },
    { "LAST4", 0, 13, 0, 14 },
    { "LAST4", 0, 17, 0, 15 },
    /* W233 (W227's blueprint): THE GOD-BIRTH STORM HOOKS — the E62CC
     * case rows the storm module rides (every row cites the decomp site;
     * act 4 is the W231 epilogue_arm above, acts 5/6/7 are the W233
     * storm surfaces — sh1_lightning.h's W227/W233 block):
     *   case 0  act 7 — Rng_SetSeed(0) (:6626; arg = the seed)
     *   case 9  act 5 — func_800D7E50(&NPC_CHARA(2).position) +
     *            func_800D947C (:6695-6696) — the noise-grid init + the
     *            80-slot world pool clear; the dispatch resolves the
     *            INCUBUS inst (NPC_CHARA(2) = Chara_Incubus id 22,
     *            chara.h:97) via sh1_chara_inst_list, NULL -> the
     *            module's D_800ED244 anchor fallback
     *   case 36 act 6 — func_800D7ED0 (:6879; the Cybil-alive leg only —
     *            the headless walk's 33->38 stepSet jump never reaches
     *            36, so NO guard mechanism is needed; the
     *            FOGPOC_FLAG449 seam walks it in the E2E) */
    { "LAST4", 0, 0, 7, 0 },
    { "LAST4", 0, 9, 5, 0 },
    { "LAST4", 0, 36, 6, 0 },
    { "LAST5", 1, 5, 3, 1 },
};

/* W183-E1b (the E-SPLIT surface): THE STEP'S OWN FLAG WRITES — the
 * Savegame_EventFlagSet/Clear sites inside the case bodies (the compiled
 * Sh1SemCFlagWrite rows with step >= 0; the flagWrites are a W134-W2a
 * A7 family the GLB embeds never carried, so the compiled entry is the
 * one source — sem_cdrv serves it on every route). AQRM fn1's case-0
 * EventFlag_312 (map4_s01_2.c:868), PARK fn1's case-0 EventFlag_461
 * (map6_s04_2.c:2034): one shot per step visit, the entered latch's
 * own law (the engine's case body runs once, the switch advances).
 * The -1 END rows fire at sem_end; the -2 pre-switch rows never match a
 * walked step (the extractor's before-the-switch marker — inert, the
 * runtime-guarded D_800EBB61 pair's own form). */
static void sem_flagwrite_fire_group(Sh1DmsPlayer *p, int step) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    for (int i = 0; cd && i < cd->nFlagWrites; i++) {
        const Sh1SemCFlagWrite *r = &cd->flagWrites[i];
        if (r->fnGroup != p->semFnIdx || r->step != step) continue;
        /* W201: the `steps != N` STEP-EXIT TAIL — the row belongs to the
         * k_semCExits kind-3 family (the extractor's at_exit law): the
         * engine fires it on the tick the step is LEFT (sem_leave_step's
         * kind-3 fire — the tail's hold call advanced the counter first),
         * so the entry fire must NEVER take it. The op-derived target
         * string is the same key sem_exit_call matches kind 3 on. */
        if (sem_exit_call(p, step, 3, r->flagIdx,
                          r->op == 1 ? "clear" : "set"))
            continue;
        /* W199b: the row's own guard — the W183-E1b compile dropped it,
         * so the guarded writes fired unconditionally (UFO5 case 0's
         * EventFlag_469 under the four-stone conjunction,
         * map6_s02_2.c:416-420: the engine NEVER sets 469 without all
         * four stone flags; the headless walk holds them FALSE — class
         * 1, the loud reject, the same branch law every other guarded
         * family rides). */
        if (!sem_guard_pass(r->guard)) {
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: Savegame_EventFlag%s"
                       "(EventFlag_%d) — the guard branch not taken"
                       " (class %d, the headless flags-FALSE default)"
                       " — skipped\n", step,
                       r->op == 1 ? "Clear" : "Set", r->flagIdx,
                       r->guard);
            continue;
        }
        if (r->op == 1)
            sh1x_event_flag_clear(r->flagIdx);
        else
            sh1x_event_flag_set(r->flagIdx);
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: Savegame_EventFlag%s(EventFlag_%d) "
                   "— the case body's own flag write (the compiled row)\n",
                   step, r->op == 1 ? "Clear" : "Set", r->flagIdx);
    }
}

/* W219 (the W218-A3 flashlight spec): the Game_TurnFlashlightOn rows
 * (k_semCFlashlights, the generated standalone span table — the
 * k_semCNpcAnimLocks law: cut-name keyed, fired from the step walk).
 * The engine law (effects.c:270-274): isFlashlightOn = true + the
 * savegame FlashlightOff-bit clear — the ramp DIRECTION of the off/on
 * preset crossfade (WorldEnv_Update, effects.c:404-455; the port twin
 * sh_env_tick, sh1_billboard.c:585-653 — the dt*4 ramp). GATED by
 * sh_env_flashlight_allowed (the !isFlashlightUnavailable inventory
 * rule, sh1_billboard.c:809 — the engine's own identical-pair auto-off
 * makes the write a no-op there, effects.c:343-350). NOT a boot law
 * and NOT a K_F override: outside the cutscene the user toggle
 * (sh1_main.c:1799) stays the only writer — the owner's aim-#3
 * user-programmable-light surface is untouched; the row wins over a
 * user-forced OFF only for the cutscene's duration (the engine's call
 * is unconditional). The savegame-bit clear has NO port twin (no
 * savegame model — out of scope, the W218-A3 audit's own note). */
static void sem_flashlight_fire(Sh1DmsPlayer *p, int step) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd) return;
    for (int i = 0; i < (int)(sizeof(k_semCFlashlights) /
                             sizeof(k_semCFlashlights[0])); i++) {
        const Sh1SemCFlashlight *r = &k_semCFlashlights[i];
        if (strcmp(r->cut, cd->name) != 0 || r->step != step) continue;
        if (r->fnGroup != p->semFnIdx) continue;
        if (!r->set) continue;   /* no corpus Off site — the honest arm */
        /* the W172 pair-request seam: the request rides this frame's
         * sh_env_sync_live (the port's WorldEnv_Update), which drains
         * it BEFORE the frame's reads — the engine's own order (the
         * case body writes isFlashlightOn; WorldEnv_Update then seeds
         * the frame's light/fog). The GATE (sh_env_flashlight_allowed)
         * rides the drain (sh1_billboard.c). */
        sh1_env_cutscene_flashlight_request(1);
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: Game_TurnFlashlightOn() — "
                   "isFlashlightOn = 1 requested (effects.c:270-274; the "
                   "0.25 s env crossfade rides sh_env_tick's dt*4 ramp; "
                   "the row wins over a user-forced OFF for the "
                   "cutscene — the engine's call is unconditional)\n",
                   step);
    }
}

static void sem_enter_step(Sh1DmsPlayer *p) {
    int step = p->semStep;
    p->semAtStep = step;   /* W137: this case's body runs now */
    sem_player_calls(p, step, 1);
    sem_animflag_fire(p, step);   /* W155: the AnimFlag_Visible draw gate */
    sem_npcanimlock_fire(p, step);  /* W206: the NPC Chara_AnimLock/Unlock pose freeze */
    sem_sfxpos_fire(p, step);     /* W155: the Sfx_WithFlagsPlay rows */
    /* W171: the case body's LensFlare_LensFlareDisable/Enable write */
    sem_lensflare_fire_group(p, step);
    /* W172: the case body's WorldEnv_PresetsSet(idx0, idx1) swap */
    sem_envpair_fire_group(p, step);
    /* W219: the case body's WorldEnv_TransitionStart(..., S32, &var,
     * ...) eased blend arm (fired AFTER any same-step instant pair —
     * the engine's own statement order, e.g. ENDAA case 31's
     * PresetsSet(9,9) at map7_s03_3.c:7556 then TransitionStart(17,17)
     * at :7557) */
    sem_envtransition_fire_group(p, step);
    /* W219: the case body's Game_TurnFlashlightOn force-on (the
     * flashlightOn rows — the user-OFF divergence fix, W218-A3) */
    sem_flashlight_fire(p, step);
    /* W179: the case body's WorldGfx_CharaModelTransparentSet /
     * CharaModelMaterialSet write (the whole-model semi-transparency
     * toggle + the one ABR switch) */
    sem_charatransp_fire_group(p, step);
    if (step < 0 || step >= SH1_DMS_SEM_STEPS) return;
    if (p->semEntered[step]) return;
    p->semEntered[step] = 1;
    const int fn = p->semFnIdx;
    /* W181 (blood audit): the case body's ONE-SHOT blood rows (the
     * pools, the clears, a once-mode splash) + the interval
     * accumulator's step-entry re-arm (the engine's case law: the body
     * runs once per step visit, the switch advances; the per-tick
     * window/interval re-fires ride the walk's own (b1.55) block after
     * the timer advance) */
    sem_blood_group(p, step);
    /* W170: the case body's g_SysWork.lightIntensity = Q12(x) write */
    sem_lightint_fire_group(p, step);
    /* W206 (lightcon): the case body's FIXED light pose write + the
     * orbit state writes (the 8 rows + the AMUSE1/PARK resets + the
     * case-21 extra rate) — the engine's switch order: the literals
     * land with the rest of the case's one-shots */
    sem_lightset_fire_group(p, step);
    sem_lightorbitparam_fire_group(p, step);
    /* W179: the case body's own fire lit (the config write + the emitter
     * start) / kill (the all-slot clear) — the engine's ONLY MAP4_S01
     * fire path */
    sem_fire_group(p, step);
    /* W197 (vfxwire): the case body's own smoke stage (the AMUSE1
     * parasite smoke's start/re-anchor/shrink/kill — the engine's own
     * func_800E7944 case calls) */
    sem_smoke_group(p, step);
    /* W215 (glassvis): the case body's own glass break (the engine's
     * driver-case fire ONLY — CAFE2's two cafe windows at steps 15/17) */
    sem_glass_group(p, step);
    /* W207 (ENDSNOW): the step's own weather one-shots (the END
     * family's pre-switch EnvironmentSet(2,127) — a step-entry ONE-SHOT
     * because the case body increments the same tick — + RSU's case
     * recipe switches; the per-tick `>= N` window rows ride the tick
     * block below) */
    sem_weather_group(p, step);
    /* W183-E1b: the case body's own Savegame_EventFlagSet/Clear sites
     * (the E-SPLIT chain's own writes — AQRM fn1's EventFlag_312 at its
     * case 0, PARK fn1's EventFlag_461 at its case 0) */
    sem_flagwrite_fire_group(p, step);
    /* W127/F11: THE DIRECT TIMER WRITE — g_Cutscene_Timer = Q12(x) (the
     * case body's own assignment, NURSE1 case 8's 21.0f,
     * map7_s01_2.c:296): applied verbatim BEFORE any gate reads the
     * timer (the msgs under the step gate at the RIGHT value — the old
     * walk left the timer at the prior row's cap, ~2 s of drift).
     * W134-W2a/2: the raw "NO_VALUE" rows (valueQ12 < 0 — the extractor
     * carries the literal) are the DMS-OFF SENTINEL (A1 §6 D-10: the
     * per-tick body gates on g_Cutscene_Timer >= 0, map0_s00_2.c:227;
     * UFO1 case 0's write at map1_s03.c:1482, AMUSE2 case 43's at
     * map6_s04_2.c:3014): the samplers FREEZE (the consumer feeds hold
     * the last sample), the timer is NEVER floored to 0, and the next
     * >= 0 write (a timer row's floor clamp-up or a later timerSet)
     * ends the window. */
    for (int i = 0; i < p->semTimerSetsN; i++) {
        const Sh1DmsSemTimerSet *t = &p->semTimerSets[i];
        if (t->fnGroup != fn || t->step != step) continue;
        /* W135-A4: the guarded form fires under the SAME branch law the
         * dmsLoads rows ride (AMUSE2 case 43: the NO_VALUE write + the
         * AMUSE2B read sit in the ONE Sd_AudioStreamingCheck block,
         * map6_s04_2.c:3012-3018 — the write lands when the stream has
         * ended, exactly the read's own gate). */
        if (!sem_guard_pass(t->guard)) {
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: g_Cutscene_Timer write (Q12 %d) — "
                   "the guard branch not taken (class %d, the headless "
                   "default) — skipped\n", step, t->valueQ12, t->guard);
            continue;
        }
        if (t->valueQ12 < 0) {
            p->semDmsOff = 1;
            p->timerQ12 = -1;
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: g_Cutscene_Timer = NO_VALUE (the "
                   "DMS-off sentinel — the samplers freeze, map0_s00_2.c:"
                   "226)\n", step);
        } else {
            p->semDmsOff = 0;   /* a >= 0 write ends the off-window */
            p->timerQ12 = t->valueQ12;
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: g_Cutscene_Timer = %.3f (the DIRECT "
                   "case-body write)\n", step,
                   (double)t->valueQ12 / 4096.0);
        }
    }
    /* W134-W2a/1 + W136-T4: THE A7 ROWS at the step — the embed's OWN
     * rows serve FIRST (the owner's GLB-alone law); the ACTIVE compiled
     * entry's rows are the no-embed fallback (the two sources carry the
     * same data, ONE fire body each — the helpers above):
     *   spawns2   — the func_800E9260/9444/9490/94C0 family (E10/E11/
     *               E12: the modelLoad, the slotSpawn seeding, the
     *               slotDespawn, the anmSwap window);
     *   dmsLoads  — the mid-walk DMS container re-arm (D-1: AMUSE2->
     *               AMUSE2B at case 43; the finale's LAST12 case-29 LAST5
     *               hand-off; ENDC's 449-gated case-11 row);
     *   machineSets/dmsIndexWrites — the master's own D_800F4805/
     *               D_800F4806 state writes (the sub-driver's default
     *               "++" rides the segment hand-off in the walk). */
    if (p->semDmsLoadsN > 0) {
        for (int i = 0; i < p->semDmsLoadsN; i++) {
            const Sh1DmsSemDmsLoad *r = &p->semDmsLoads[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_dmsload_fire(p, step, r->file, r->guard, r->buf);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nDmsLoads; i++) {
            const Sh1SemCDmsLoad *r = &cd->dmsLoads[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_dmsload_fire(p, step, r->file, r->guard, r->buf);
        }
    }
    /* W189: THE BRANCH LAW — the spawns2 rows carry the guard class
     * (the same sem_guard_pass law the dmsLoads/timerSets rows ride).
     * LAST4 case 27 loads EndingCybil ONLY under the 449-TRUE branch
     * (the else loads EndingKaufmann, map7_s03_3.c:6795-6805) and
     * case 33 spawns EndingCybil ONLY there — the flags-FALSE route
     * jumps 33 -> 38 and never stages her (the phantom-Cybil class:
     * the walk fired the unguarded rows on the FALSE route, staging
     * EndingCybil + BOTH the SBL_LAST and KAU_LAST swap windows where
     * the engine stages ONE). The master's !449 pair
     * (func_800E4714:5851-5852) is class 2 — still fires. */
    if (p->semSpawn2sN > 0) {
        for (int i = 0; i < p->semSpawn2sN; i++) {
            const Sh1DmsSemSpawn2 *s = &p->semSpawn2s[i];
            if (s->fnGroup != fn || s->step != step) continue;
            if (s->guard == 3)
                continue;   /* W189: the AUDIO-GATE rows defer to the
                             * per-tick poll — the engine re-tests the
                             * branch every tick the step holds and fires
                             * on the passing tick (LAST3 case 36,
                             * map7_s03_3.c:6368-6372), so the entry
                             * latch must not own them */
            if (!sem_guard_pass(s->guard)) {
                if (sh1_dms_step_trace())
                    printf("[cutscene] step %d: the spawns2 row (%s, "
                           "kind %d) guard class %d — the headless "
                           "flags-FALSE default rejects it — skipped\n",
                           step, s->chara, s->kind, s->guard);
                continue;
            }
            sem_spawn2_fire(p, step, s->kind, s->slot, s->chara,
                            s->swapStem[0] ? s->swapStem : NULL);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nSpawns2; i++) {
            const Sh1SemCSpawn2 *s = &cd->spawns2[i];
            if (s->fnGroup != fn || s->step != step) continue;
            if (s->guard == 3)
                continue;   /* W189: the per-tick poll owns the audio
                             * gate rows (see the embed branch above) */
            if (!sem_guard_pass(s->guard)) {
                if (sh1_dms_step_trace())
                    printf("[cutscene] step %d: the spawns2 row (%s, "
                           "kind %d) guard class %d — the headless "
                           "flags-FALSE default rejects it — skipped\n",
                           step, s->chara, s->kind, s->guard);
                continue;
            }
            sem_spawn2_fire(p, step, s->kind, s->slot, s->chara,
                            s->swapStem);
        }
    }
    if (p->semDmsIndexN > 0) {
        for (int i = 0; i < p->semDmsIndexN; i++) {
            const Sh1DmsSemDmsIndex *r = &p->semDmsIndex[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_dmsidx_fire(p, step, (int)r->value);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nDmsIndex; i++) {
            const Sh1SemCDmsIndex *r = &cd->dmsIndex[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_dmsidx_fire(p, step, (int)r->value);
        }
    }
    if (p->semMachinesN > 0) {
        for (int i = 0; i < p->semMachinesN; i++) {
            const Sh1DmsSemMachine *r = &p->semMachines[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_machine_fire(step, r->write);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nMachines; i++) {
            const Sh1SemCMachine *r = &cd->machines[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_machine_fire(step, r->write);
        }
    }
    /* W135-A2 (A5 D5) + W136-T4: THE SCRIPTED-CAMERA ROWS — the case
     * body's Event_CameraPositionSet/LookAtSet one-shots (the fire
     * helper carries the law). The DYNAMIC rows (AMUSE1's Math_Sin
     * orbit, isConst false) are in NEITHER the compiled tables NOR the
     * embed — the honest data stays in tools/driver_semantics.json. */
    if (p->semCamsN > 0) {
        for (int i = 0; i < p->semCamsN; i++) {
            const Sh1DmsSemCam *c = &p->semCams[i];
            if (c->fnGroup != fn || c->step != step) continue;
            sem_cam_fire(p, step, c->kind, c->warp,
                         c->vxQ12, c->vyQ12, c->vzQ12);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nCams; i++) {
            const Sh1SemCCam *c = &cd->cams[i];
            if (c->fnGroup != fn || c->step != step) continue;
            sem_cam_fire(p, step, c->kind, c->warp,
                         c->vxQ12, c->vyQ12, c->vzQ12);
        }
    }
    sem_player_calls(p, step, 0);   /* W137 */
    /* W207 (the spawnmap/twin salvage): the controller twin swap rows
     * fire BEFORE the states rows — the engine's own source order
     * (func_800E7380's case-0 block runs func_800E94AC() at :7096 and
     * the MAR SetState 3 at :7099, three lines apart), so the twin bit
     * is current when the same-step SetState resolution consults it. */
    sem_ctrltwin_fire_group(p, step);
    for (int i = 0; i < p->semStatesN; i++) {
        const Sh1DmsSemState *s = &p->semStates[i];
        if (s->fnGroup != fn || s->step != step) continue;
        if (sem_exit_call(p, step, 1, s->state, s->target)) continue;
        /* W175: the playback-end-gated PLAYER row does NOT fire at the
         * step's entry — the engine polls Player_AnimPlaybackStateGet()
         * every tick of the case and fires at the FIRST End tick (the
         * one-shot Prev-latch law, map7_s03_3.c:5889-5896). The pending
         * slot below carries the row; sem_gate_poll fires it. */
        if (s->playbackGate && !strcmp(s->target, "PLAYER")) {
            p->semPlGateOn = 1;
            p->semPlGateStep = step;
            p->semPlGateState = s->state;
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: PLAYER SetState %d ARMED — "
                       "the playback-end gate (Player_AnimPlaybackStateGet"
                       "() == End && Prev == Active, map7_s03_3.c:5889-"
                       "5896) polls every tick\n", step, s->state);
            continue;
        }
        sem_setstate_apply(p, step, s->target, s->state);
    }
    /* W127/F8: the playtoend form's SetState (Event_CharaAnimPlayToEnd's
     * sub-state 0 = SetState + inc, events_util.c:715-731) */
    for (int i = 0; i < p->semAwaitsN; i++) {
        const Sh1DmsSemAwait *a = &p->semAwaits[i];
        if (a->fnGroup != fn || a->step != step || !a->form) continue;
        sem_setstate_apply(p, step, a->target, a->state);
    }
    /* W207 (ARROWS): THE CONTROLLER-ARM ROWS — the boss-ARM writes at
     * their step entry (LAST3 case 53 map7_s03_3.c:6507 -> control 2 ->
     * the Incubus intro anim; LAST4 case 3 :6648 -> control 3 -> the
     * egg-laying anim — the fire helper carries the law) */
    {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nCharaArms; i++) {
            const Sh1SemCCharaArm *r = &cd->charaArms[i];
            if (r->fnGroup != fn || r->step != step) continue;
            sem_charaarm_fire(p, step, r);
        }
    }
    for (int i = 0; i < p->semSpawnsN; i++) {
        const Sh1DmsSemSpawn *s = &p->semSpawns[i];
        if (s->fnGroup != fn || s->step != step) continue;
        if (s->rosterShared) continue;  /* W164-A: the union row is the
                                        * OTHER window's own row */
        const char *chara = (!strncmp(s->chara, "Chara_", 6) &&
                             s->chara[6]) ? s->chara + 6 : s->chara;
        if (s->kind == 0) {
            /* the SPAWN — the engine's first-free-slot allocation
             * (spawn.c:79-101: NPC_CHARA(i).model.charaId ==
             * Chara_None -> the slot takes the chara) */
            int slot = -1;
            for (int n = 0; n < SH1_DMS_SEM_SLOTS && slot < 0; n++)
                if (!p->semSlots[n][0]) slot = n;
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: Chara_Spawn %s (spawn.c:79-101 — "
                   "the first-free-slot law)%s\n", step, s->chara,
                   slot >= 0 ? "" : " — NO FREE SLOT (8 live)");
            if (slot >= 0) {
                snprintf(p->semSlots[slot], sizeof(p->semSlots[0]),
                         "%s", chara);
                /* W170: THE LIVE-INSTANCE STAGING (the W135-A5 law the
                 * spawns2 case-1 and chain case-5 rows already carry):
                 * Chara_Spawn's first-free-slot write is
                 * `NPC_CHARA(i).model.charaId = charaId` (spawn.c:95)
                 * + `anim.flags |= AnimFlag_Visible` (spawn.c:117-121)
                 * — that pair is what puts the chara in Game_NpcUpdate's
                 * loop and in front of the renderer (npc_main.c:256-260,
                 * :362-364). A NAME-only slot leaves the SetState writes
                 * and the *_LAST swap rebinding 0 instances (POOL1's
                 * Mumbler: Chara_Spawn(Chara_Mumbler, ..., 17) case 7,
                 * map5_s02_2.c:580 — the slot took the name and no
                 * instance ever staged). sh1_anm_chara_slot_spawn is
                 * the func_800E9444/Chara_Spawn twin (bzero + charaId +
                 * AnimFlag_Visible, map7_s03_3.c:8078-8085; spawn.c:35):
                 * primary rows are already staged by the boot's
                 * load-row staging, alias rows take the row-keyed
                 * rebind, an unstaged chara refuses loudly. */
                /* W188+W187 (the union — the engine's ONE
                 * Chara_Spawn, spawn.c:35-127): the position half
                 * rides the W188 slot_spawn_at law (posX/posZ + the
                 * collision-floor probe + rotY — the constant form;
                 * the player-relative expression rows keep the old
                 * name-only write), then the payload's stateStep seed
                 * (:96) rides sh1_anm_chara_spawn_place with its own
                 * position write DISARMED (hasPos 0) — the W188
                 * floor probe already placed the instance; the engine
                 * writes each field exactly once. The DMS-track-driven
                 * actors are re-sampled from their track the same tick
                 * (the driver's per-tick Dms_CharacterTransformGet —
                 * sh1_chara_tick's dmsIdx half), exactly the engine's
                 * spawn-write-then-feed order. */
                if (s->hasPos)
                    sh1_anm_chara_slot_spawn_at(chara, s->xQ12, s->zQ12,
                                                s->rotYQ312);
                else
                    sh1_anm_chara_slot_spawn(chara);
                sh1_anm_chara_spawn_place(chara, 0,
                                          s->xQ12, s->zQ12,
                                          s->rotYQ312, s->stateStep);
            }
        } else {
            /* the LOAD / FSIMAGE — W127/F10 + W130: the model swap class.
             * THE ENGINE'S OWN LAW (verified in full): Chara_Load
             * (spawn.c:13-19) registers the model (Fs_CharaAnimDataAlloc
             * the ANM slot + WorldGfx_CharaLoad -> WorldGfx_CharaModelLoad
             * registeredCharaModels[charaId], draw.c:1124-1196) and NEVER
             * writes an NPC slot — a load with a LATER spawn row of the
             * same chara is the PRELOAD (AMUSE2's case-10 Flauros load
             * feeds the case-25 spawn); a load with NO later spawn in
             * THIS driver registers the model for a LATER CUTSCENE'S own
             * spawn in the same overlay (NURSE1 case 19/24's
             * Chara_Load(1, Chara_BloodyLisa) feeds NURSE2's case-0
             * Chara_Spawn(Chara_BloodyLisa), map7_s01_2.c:415) or the
             * ambient system (CAFE's case-48 AirScreamer load feeds the
             * next map's gameplay). The PoC's ONE-BOOT-PER-CUTSCENE form
             * manifests that next-cutscene swap HERE: the live slots'
             * render re-binds to the loaded chara's GLB (the re-bind
             * is the next cutscene's spawn made visible in this boot —
             * the engine's live Lisa keeps rendering Lisa under the
             * 0.5 s case-20 fade). */
            int laterSpawn = 0;
            for (int e = 0; e < p->semSpawnsN && !laterSpawn; e++)
                if (p->semSpawns[e].fnGroup == s->fnGroup &&
                    p->semSpawns[e].kind == 0 &&
                    !strcmp(p->semSpawns[e].chara, s->chara))
                    laterSpawn = 1;
            if (laterSpawn) {
                if (sh1_dms_step_trace()) printf("[cutscene] step %d: Chara_%s %s (the preload for "
                       "the later Chara_Spawn — spawn.c:14-19)\n",
                       step, s->kind == 2 ? "FsImageCalc" : "Load",
                       s->chara);
            } else {
                if (sh1_dms_step_trace()) printf("[cutscene] step %d: Chara_%s %s (the model "
                       "registration for a LATER cutscene's own spawn — "
                       "spawn.c:13-19 + draw.c:1124-1196; the PoC's "
                       "one-boot re-bind below)\n",
                       step, s->kind == 2 ? "FsImageCalc" : "Load",
                       s->chara);
                for (int n = 0; n < SH1_DMS_SEM_SLOTS; n++) {
                    if (!p->semSlots[n][0]) continue;
                    if (!strcmp(p->semSlots[n], chara)) continue;
                    if (sh1_anm_npc_rebind(p->semSlots[n], chara)) {
                        LOG_DBG("[cutscene]   slot %d: %s -> %s (the GLB "
                               "re-bind)\n", n, p->semSlots[n], chara);
                        snprintf(p->semSlots[n],
                                 sizeof(p->semSlots[0]), "%s", chara);
                    }
                }
            }
        }
    }
    /* W127/F5: the SLOT FREE — Chara_ModelCharaIdClear(&NPC_CHARA(n))
     * (spawn.c:127-140): the slot empties for the next spawn
     * (AMUSE2 case 29 frees slot 1 before Dahlia's case-45 spawn).
     *
     * W159: THE DESPAWN IS THE CHARAID, NOT THE BOOKKEEPING. The engine's
     * whole clear is
     *     if (chara->model.charaId <= CHARA_LAST_ENEMY_ID)
     *         CLEAR_FLAG(g_SysWork.field_228C, chara->attackingNpcIdx);
     *     chara->model.charaId = Chara_None;              (spawn.c:139)
     * and it is `Chara_None` that REMOVES the character: Game_NpcUpdate's
     * per-NPC loop skips it outright (`if (curNpc->model.charaId ==
     * Chara_None || curNpc->model.charaId == Chara_Padlock) continue;`,
     * npc_main.c:256-260) — no charaUpdateFunc (so no animation advance)
     * and no WorldGfx_CharaDraw (npc_main.c:362-364). The port freed the
     * slot-name string ONLY, so the spawned instance stayed in the scene,
     * kept ticking its ANM and kept drawing for the rest of the cutscene.
     * Measured against the original code's own log (harnesses/
     * cutscene-emulator): NURSE2's BloodyLisa stops existing on the very
     * tick case 8 runs (tick 299) while the port's ran on past it. The
     * instance is despawned here; a later Chara_Spawn re-arms it
     * (spawn.c:117-121 sets the charaId back + AnimFlag_Visible). */
    for (int i = 0; i < p->semClearsN; i++) {
        const Sh1DmsSemClear *c = &p->semClears[i];
        if (c->fnGroup != fn || c->step != step) continue;
        if (c->npc < 0 || c->npc >= SH1_DMS_SEM_SLOTS) continue;
        if (c->op == 1) { sem_status_inc(p, step, c->npc); continue; }
        if (c->op == 2) { sem_status_dec(p, step, c->npc); continue; }
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: Chara_ModelCharaIdClear(&NPC_CHARA(%d))"
               " — slot %d freed (%s)\n", step, c->npc, c->npc,
               p->semSlots[c->npc][0] ? p->semSlots[c->npc] : "already free");
        /* W159: chara->model.charaId = Chara_None — the live instance
         * dies with the slot (spawn.c:139 + npc_main.c:256-260) */
        if (p->semSlots[c->npc][0]) sh1_anm_chara_slot_despawn(p->semSlots[c->npc]);
        p->semSlots[c->npc][0] = 0;
    }
    for (int i = 0; i < p->semSfxN; i++) {
        Sh1DmsSemSfx *s = &p->semSfx[i];
        if (s->fnGroup != fn || s->step != step) continue;
        if (sem_exit_call(p, step, 0, s->sfxId, "")) continue;
        /* W159-F2: a timer-guarded row defers to the per-tick gate below
         * (the case body tests the timer before its advance) */
        if (s->tgOp != 0) { s->pend = 1; continue; }
        /* W157: the trace names the row's own engine form */
        if (sh1_dms_step_trace())
            printf("[cutscene] step %d: %s(%d%s)\n", step,
                   s->form == 1 ? "Sd_SfxStop"
                   : s->form == 2 ? "Sfx_WithFlagsPlay" : "SD_Call",
                   s->sfxId,
                   s->form == 2 ? ", NULL, Q8_CLAMPED(1.0f), Mono|NoDistAtten" : "");
        /* W134-A9: the task map's own twin (sd_call.c:105-149 — the XA
         * stop 19 / XA play [4096,5887] / the SFX play [1280,1791] /
         * the stop / last-sfx / stop-all rows: the SFX ids PLAY now,
         * the W123 one-authority suppression law intact); W157: the
         * stop / withFlagsMono forms route through sem_sfx_dispatch. */
        sem_sfx_dispatch(s->form, s->sfxId);
    }
    /* W135-A6: THE BGM CROSSFADE / NEW-SONG rows — the ending family's
     * Bgm_* driver calls fire at the step ENTRY (the engine's own case
     * bodies: LAST3 case 1's Bgm_CrossfadeToTrack(Track29) :6148, case
     * 21's Bgm_NewSongPlay(Track40) :6262, ENDAA/ENDBA case 0's
     * Track35 :7276/:7683). The row routes through sh1_audio_bgm_track_
     * switch — the engine's already-active branch, the pending payload
     * (staged at the arm), the SD_Call(23) fade law, the immediate
     * Sd_BgmSet; the walk's own 4-tick pacing gate below holds the step
     * while the sub-machine runs its cases. */
    for (int i = 0; i < p->semCrossN; i++) {
        const Sh1DmsSemCross *c = &p->semCross[i];
        if (c->fnGroup != fn || c->step != step) continue;
        if (!c->track[0]) {
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: the BGM crossfade row (the "
                   "pacing gate's own form — no track id in this row's "
                   "source)\n", step);
            continue;
        }
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: %s(%s) — the BGM row fires\n", step,
               c->law == 1 ? "Bgm_NewSongPlay" : "Bgm_CrossfadeToTrack",
               c->track);
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] step %d: the BGM row fires "
                    "(track %s, law %d)\n", step, c->track, c->law);
        sh1_audio_bgm_track_switch(c->track, c->law);
    }
    /* W181 (S3/BGM): THE STICKY SONG-CHANGE rows — the engine's own
     * case-body Bgm_SongChange(bgmIdx) writes (NURSE1 case 0 x2,
     * map7_s01_2.c:257 / map7_s02_2.c:393, both BgmCmd_Track4) fire at
     * the step ENTRY like the cross family. NO playback change happens
     * here (bgm_update.c:361-367 is a map-header write only) — the
     * target routes to sh1_audio_cutscene_song_change, which latches
     * the sticky cmd the cutscene END's room restore consults (the
     * Sd_BgmControl pass the next load/boot runs: Sd_BgmUpdate's
     * no-re-decision for a sticky cmd != BgmCmd_UpdateTrack +
     * Sd_ActiveBgmCheck's already-active seamless no-op — song_control.c
     * :46-89/:137-143). */
    for (int i = 0; i < p->semSongChangeN; i++) {
        const Sh1DmsSemSongChange *c = &p->semSongChange[i];
        if (c->fnGroup != fn || c->step != step) continue;
        if (!c->track[0]) continue;
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: Bgm_SongChange(%s) — the sticky "
               "map-header write (bgm_update.c:361-367; the post-cutscene "
               "room keeps it)\n", step, c->track);
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] step %d: the sticky song-change "
                    "row fires (track %s)\n", step, c->track);
        sh1_audio_cutscene_song_change(c->track);
    }
    /* W135-A6: THE PAD-VIBRATION row — Vibration_Rumble() under its
     * pre-switch step-window guard (the four ending sites: func_800E62CC
     * >= 12 :6608-6611, func_800E7380 6..9 :7087-7090, func_800E787C
     * 1..13 :7268-7271, func_800E86BC 1..5 :7675-7677) =
     * Vibration_PlayStrength(VibScriptIdx_Rumble, 0xA0), vibration.c:
     * 252-256. The port has NO pad: the row fires ONCE at the window's
     * entry as the traced presentation event (the motor law itself
     * stays documented data-only — the honest form). */
    for (int i = 0; i < p->semRumbleN; i++) {
        Sh1DmsSemRumble *r = &p->semRumble[i];
        if (r->fnGroup != fn || r->fired) continue;
        if (step < r->lo) continue;
        if (r->hi >= 0 && step > r->hi) continue;
        r->fired = 1;
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: Vibration_Rumble() — the pad-vibration "
               "gate opens (the window %d..%d, vibration.c:252-256: "
               "Vibration_PlayStrength(VibScriptIdx_Rumble, 0xA0)); the "
               "port has no pad — the row fires as the traced event\n",
               step, r->lo, r->hi);
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] step %d: the rumble row fires "
                    "(window %d..%d)\n", step, r->lo, r->hi);
    }
    /* W171: THE DIRECT PAD PLAY — Vibration_PlayStrength(script,
     * strength) in the case body (LOCKER case 8: VibScriptIdx_Unk18,
     * 96 — map1_s01.c:900; the script's waveform is
     * g_VibScript_Steps[28], vibration.c:50/:71). Fires ONCE at its
     * step as the traced presentation event, before the case body's
     * sfx rows below (the engine's own order at :900-902). */
    for (int i = 0; i < p->semVibPlayN; i++) {
        Sh1DmsSemVibPlay *v = &p->semVibPlays[i];
        if (v->fnGroup != fn || v->fired || v->step != step) continue;
        v->fired = 1;
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: Vibration_PlayStrength(script %d, %d) — the direct pad play (map1_s01.c:900 form); the "
               "port has no pad — the row fires as the traced event\n",
               step, v->scriptIdx, v->strength);
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] step %d: the vibPlay row fires "
                    "(script %d, strength %d)\n",
                    step, v->scriptIdx, v->strength);
    }
    /* W134-W2b: THE LIGHTNING HOOKS — the A6 §4 storyboard's case
     * numbers (the map7_s03 fx family: func_800E1788(1/2/3) the birth
     * flashes at cases 19/22; the ground-static arm at case 25; the
     * conversation strikes state 4 at LAST5 case 0; the god barrage
     * state 5 + static-on-Harry at case 4; the death strikes state 7/8
     * + the epilogue dolly at the E7380 cases 0/5 — the E14/E15/E16/
     * E20/E21/E25/E36/E37 rows). The step-22 t>230/t>285 sub-branch
     * thresholds ride the per-tick block below (the engine's own
     * timer checkpoints, map7_s03_3.c:6017-6039). */
    for (int i = 0; i < (int)(sizeof(k_semLnHooks) /
                             sizeof(k_semLnHooks[0])); i++) {
        const Sh1SemLnHook *h = &k_semLnHooks[i];
        if (h->fn != fn || h->step != step) continue;
        if (strcmp(p->semSegDms, h->dms) != 0) continue;
        /* W234: the step-22 state writes are the D_800F481B latch's own
         * (the threshold block fires 2/3 ONCE at the :6022/:6036
         * crossings) — the E15 entry row must NOT re-fire state 2 per
         * tick: past t>285 it would re-arm the machine to 2 on the very
         * tick AFTER state 3's fire, clobbering the storm's state-3
         * window (the engine's only step-22 writers are the latched
         * branches, map7_s03_3.c:6017-6039). */
        if (h->act == 0 && h->fn == 1 && h->step == 22 &&
            strcmp(h->dms, "LAST12") == 0)
            continue;
        switch (h->act) {
        case 0: sh1_lightning_state_set(h->arg); break;
        case 1: sh1_lightning_static_on(h->arg); break;
        case 2: sh1_lightning_ground_static(h->arg); break;
        case 3: sh1_lightning_epilogue(h->arg, step); break;
        /* W231: the E62CC arm-only surface — the LAST4 case-0/case-11
         * pair (NO dolly feed; sh1_lightning.c's g_lnDollyFeedOn law) */
        case 4: sh1_lightning_epilogue_arm(h->arg); break;
        /* W233: the storm surfaces — the grid init resolves the INCUBUS
         * (NPC_CHARA(2) = Chara_Incubus, id 22, chara.h:97) through the
         * live inst list, the module's D_800ED244 fallback otherwise */
        case 5: {
            int32_t incPos[8][3];
            int incIds[8];
            int nInc = sh1_chara_inst_list(8, incPos, incIds);
            int incIdx = -1;
            for (int i = 0; i < nInc; i++)
                if (incIds[i] == 22) { incIdx = i; break; }
            sh1_lightning_storm_grid_init(
                incIdx >= 0 ? incPos[incIdx] : NULL);
            break;
        }
        case 6: sh1_lightning_storm_grid_clear(); break;
        case 7: sh1_lightning_rng_seed((uint32_t)h->arg); break;
        default: break;
        }
        if (sh1_dms_step_trace()) printf("[cutscene] step %d: the lightning hook (act %d, arg %d — "
               "the storyboard case row)\n", step, h->act, h->arg);
    }
}

/* the END — the default clause (the stepReset markers + the past-the-
 * last-step walk + the sfxCall-19 exit) */
/* W135-A4: the cross-module restore-stack consumers (the unity TU's
 * late definitions — the same forward-declaration discipline as the
 * sh1_chara_bind_dms prototype above):
 *   vcam_cutscene_end            — sh1_vcam.c (vcReturnPreAutoCamWork(true),
 *                                 the W134-A6 exit stack);
 *   sh1_cutscene_event_fade_cmd  — sh1_raster.c (Event_ScreenFadeCmd's
 *                                 border-retract form);
 *   sh1_cutscene_light_restore   — sh1_playback_selfview.c (the DMS
 *                                 LIGH/L_IN carrier restore — the port's
 *                                 Game_FlashlightAttribsSet-class link);
 *   sh1_lens_flare_enable        — sh1_lens_flare.c
 *                                 (LensFlare_LensFlareEnable verbatim,
 *                                 lens_flare.c:41-44). */
void vcam_cutscene_end(void);
void sh1_cutscene_event_fade_cmd(int cmdStart, int fadeOut, int fadeType,
                                  int32_t fadeTimestep);
/* W148: the live-state poll the Wait branch runs (events_util.c:276-291)
 * — sh1_raster.c's exports of fade.h:48-55 + the border state getter. */
int sh1_screen_is_fade_finished(void);
int sh1_screen_is_fade_none(void);
int sh1_cutscene_border_state(void);
void sh1_cutscene_light_restore(void);
void sh1_lens_flare_enable(void);
/* W170: the world-light multiplier carrier (sh1_scene.c) */
int32_t sh1_scene_light_intensity_q12_get(void);

/* W135-A4: THE END RESTORE STACK — the default clause's own ordered
 * restore chain, the VERBATIM sequence of map7_s03_3.c:5493-5522 (the
 * ending finish's default — the task-pinned END law; the same class
 * family every driver's default runs, A1 §2.5's END CLASS LIST, the
 * per-driver variants cited per link). W175: the PLAYER half of the
 * chain is the ARMED DRIVER'S OWN -1 row (k_playerControlCalls —
 * kind 3 true / kind 2 false / none), never a generic write; the
 * :5494-class items below are the SHARED restore family, not a
 * player-write law:
 *   Player_ControlUnfreeze(true)              :5494 (THE ENDINGS' master
 *     default's own TRUE form — AMUSE2's default runs the false form,
 *     map6_s04_2.c:3148; NURSE2 :531; the port's gameplay return rides
 *     the ended edge, the driver's own row is the honest print);
 *   SysWork_StateSetNext(SysState_Gameplay)   :5495;
 *   vcReturnPreAutoCamWork(true)              :5496 — the W134-A6 exit
 *     stack (vcam_cutscene_end: the user flags clear, the warp flags
 *     re-arm, the projection resets to SCREEN_GEOM_DIST) — fired at the
 *     natural END now (was the Z-key disarm's own only);
 *   [the savegame flag sets :5508 — AMUSE2's EventFlag_451
 *     map6_s04_2.c:3155 — the port's headless replay has no savegame
 *     model, the honest print];
 *   Event_ScreenFadeCmd(Start, false, 2, ...) :5511 — the border
 *     retract (the type-0 :5510 black fade is the ending's own extra,
 *     not the class link);
 *   g_Cutscene_Timer = NO_VALUE               :5513 — the DMS-off
 *     sentinel (the samplers freeze);
 *   SD_Call(19)                                :5517 — the dialogue XA
 *     stop (the AMUSE2/NURSE2 forms, map6_s04_2.c:3163 /
 *     map7_s01_2.c:547);
 *   the chara clears (AMUSE2's :3152-3153 — the walk's own default-
 *     clause clears below);
 *   LensFlare_LensFlareEnable()               — AMUSE2's own :3164 +
 *     NURSE2's :539 (lens_flare.c:41-44: flare_inhibit_f = false);
 *   Game_FlashlightAttribsSet() + lightIntensity = 1.0 — :5521 /
 *     NURSE2 :540-542 (the port's light carrier restore +
 *     lightIntensity Q12(1.0f));
 *   func_8003D01C() + Player_WeaponAttackRestore() :5515-5516 — the
 *     held-item hide-flag clear + the weapon-attack restore (the port's
 *     weapon surface is the W135-A3 lane — the honest print). */

/* W135-A7: THE DEFAULT-CLAUSE SD_Call ROWS — k_semCSfx rows with step
 * == -1 (the extractor's default-clause sentinel; the same -1 form the
 * k_semCMachines default bump, :4062, and the semClears slot frees,
 * :3791, ride). When the fn's switch falls through to its `default:`
 * clause the clause body's own SD_Call sites fire through the task-map
 * twin (sh1_audio_sd_call, sd_call.c:105-149). The corpus rows:
 *   CAFE  SD_Call(23)        map0_s01_events.c:459 — the BGM
 *         bgmFadeSpeed=2 fade-to-silence at the cutscene END;
 *   UFO5  SD_Call(Sfx_Unk1611) map6_s02_2.c:566 — the EventFlag_469-
 *         else branch (the headless no-flags path's own form);
 *   the 18 sfxId-19 rows — the per-driver SD_Call(19) XA stops (the
 *         sem_end chain's hardcoded :5517 law covers the row-less
 *         LAST5 family; the double stop is the idempotent form).
 * WHY every terminal trigger runs this clause: SysWork_StateStepReset
 * sets sysStateSteps[0] = NO_VALUE (game.h:506-514) and the NO_VALUE
 * jumps do the same — the engine's NEXT tick reads the switch at -1
 * and takes `default:`; the walk collapses those two ticks into its
 * own terminal (the sem_end chain's established law). The fnGroup
 * filter is the ending fn's OWN clause (AQRM's two rows fire at their
 * own fn's END; PARK's event-dispatched group-2 row never fires in
 * the headless walk — its cases never run either). The container-swap
 * hand-off (the AMUSE2->AMUSE2B ONE-fn-over-the-swapped-buffer walk,
 * map6_s04_2.c:3018) has NO default clause between the segments and
 * is excluded by placement (the call sites sit after its check).
 */
static void sem_default_sfx_rows(Sh1DmsPlayer *p) {
    for (int i = 0; i < p->semSfxN; i++) {
        const Sh1DmsSemSfx *s = &p->semSfx[i];
        if (s->fnGroup != p->semFnIdx || s->step != -1) continue;
        /* W157: the DEFAULT clause's own form (the AMUSE1/ENDBA-family
         * Sd_SfxStop rows ride step -1 beside the SD_Call(19) rows) */
        LOG_INFO("[cutscene] the DEFAULT clause: %s(%d) (the "
               "default-clause row%s)\n",
               s->form == 1 ? "Sd_SfxStop"
               : s->form == 2 ? "Sfx_WithFlagsPlay" : "SD_Call", s->sfxId,
               s->form == 1 ? ", sd_call.c:658-660"
               : s->form == 2 ? ", sfx.c:151-202" : ", sd_call.c:105-149");
        sem_sfx_dispatch(s->form, s->sfxId);
    }
}

/* W192: THE DEFAULT-CLAUSE Chara_Spawn ROWS — the walk's
 * p->semSpawns rows with step == -1 (the extractor's default-clause
 * sentinel, the same -1 form the sfx/crossfade/animflag/clears rows
 * ride). The walk's case-entry fire (sem_enter_step, above) matches
 * `s->step == step` against the WALKED step — the walked steps are
 * 0..N and the switch's `default:` body runs at the step PAST the last
 * labeled case (the stepReset NO_VALUE -1 form, game.h:506-514, or the
 * expiry increment to the first unlabeled number, the OPEN 13 -> 14
 * class) — so a step==-1 row NEVER matched anything: the row was dead
 * data (the W188 CS-8 finding — PARK's MonsterCybil was the named
 * case).
 *
 * THE ENGINE LAW (verified in full, both corpus sites):
 *   OPEN  map0_s00_2.c:221-222 — Chara_ProcessLoads() + Chara_Spawn
 *        (Chara_Cheryl, 0, Q12(-29.5), Q12(128.7), Q12(-0.3125), 1)
 *        in the default clause, AFTER the skip/natural if-else (the
 *        spawn fires on BOTH the skip and the natural END paths —
 *        Cheryl is the post-cutscene gameplay actor the cafe-road room
 *        sees run off into the fog);
 *   PARK map6_s04_2.c:1994-1995 — Chara_ProcessLoads() + Chara_Spawn
 *        (Chara_MonsterCybil, 0, Q12(26.5), Q12(108.5), Q12(1.0/32), 3)
 *        in func_800E1D50's (fn group 0's) default, BEFORE the
 *        EventFlag_441 set (:1997) — MonsterCybil is the post-cutscene
 *        boss the Cybil-turns fight plays against (func_800E15FC
 *        targets her NPC_CHARA(0) the very next line).
 * These are the ONLY two default-clause Chara_Spawn sites in the
 * 44-driver corpus (the W192 census — every driver's default clause
 * scanned; the NURSE1 defaults carry Chara_ProcessLoads alone, a
 * no-op in the port's synchronous one-boot form, and the alley
 * Grey-Children spawns live in the NON-DMS map-event family,
 * MapEven_CutsceneAlleyGetsDarker map0_s00_2.c:957-959 — outside the
 * DMS walk's corpus, the W188 queue's separate lane).
 *
 * The fire position in the END chain — AFTER vcReturnPreAutoCamWork
 * (item 2) and BEFORE the savegame flag writes (item 3): the engine's
 * own order at both sites (PARK's spawn :1995 precedes its flagSet
 * :1997; OPEN has no flag row after). Chara_ProcessLoads is the
 * load-completion wait (Fs_QueueWaitForEmpty + the model-process
 * pass, spawn.c:23-27) — the port's one-boot staging is synchronous
 * (the boot's load-row staging, sh1_main.c), so the wait is already
 * satisfied; the spawn itself (first-free-slot + charaId + Visible +
 * the position writes) is the same law sem_enter_step's case-entry
 * fire carries — verbatim spawn.c:79-121. The fnGroup filter is the
 * ending fn's OWN clause (the sem_default_sfx_rows law: the walk
 * ends at its armed fn's default; the event-dispatched sibling
 * groups' -1 rows are THEIR OWN map events', never this walk's). */
static void sem_default_spawn_rows(Sh1DmsPlayer *p) {
    for (int i = 0; i < p->semSpawnsN; i++) {
        const Sh1DmsSemSpawn *s = &p->semSpawns[i];
        if (s->fnGroup != p->semFnIdx || s->step != -1) continue;
        if (s->kind != 0) continue;      /* the load/fsimage kinds carry
                                         * no slot write (spawn.c:13-19) */
        if (s->rosterShared) continue;  /* W164-A: the union row is the
                                         * OTHER window's own row */
        const char *chara = (!strncmp(s->chara, "Chara_", 6) &&
                             s->chara[6]) ? s->chara + 6 : s->chara;
        /* the first-free-slot allocation (spawn.c:79-101 — the same
         * law the case-entry fire carries) */
        int slot = -1;
        for (int n = 0; n < SH1_DMS_SEM_SLOTS && slot < 0; n++)
            if (!p->semSlots[n][0]) slot = n;
        LOG_INFO("[cutscene] the DEFAULT clause: Chara_ProcessLoads() + "
               "Chara_Spawn %s (the default-clause row%s)%s\n", s->chara,
               s->hasPos ? " — the position law rides the row"
                         : "",
               slot >= 0 ? "" : " — NO FREE SLOT (8 live)");
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] the walk END: the default-clause "
                    "Chara_Spawn row fires (chara %s%s)\n", s->chara,
                    slot >= 0 ? "" : " — NO FREE SLOT");
        if (slot < 0) continue;
        snprintf(p->semSlots[slot], sizeof(p->semSlots[0]), "%s", chara);
        /* the func_800E9444/Chara_Spawn twin (bzero + charaId +
         * AnimFlag_Visible, map7_s03_3.c:8078-8085; spawn.c:35 +
         * :111-115 — the position pair when the row resolved it) */
        if (s->hasPos)
            sh1_anm_chara_slot_spawn_at(chara, s->xQ12, s->zQ12,
                                        s->rotYQ312);
        else
            sh1_anm_chara_slot_spawn(chara);
    }
}

/* W181 (S3, sub-bug 3): THE DEFAULT-CLAUSE BGM CROSSFADE ROWS — the
 * semCross rows with step == -1 (law 2, the CHAIN-MASTER class): the
 * master's own crossfade PAST the finale, compiled onto the vial-branch
 * driver (the branch true-leg fn's own fn group — the fnGroup filter is
 * the ending fn's OWN clause, the sem_default_sfx_rows law). The
 * engine's plain walk NEVER reaches the master's case 6 (func_800E3390's
 * Bgm_CrossfadeToTrack(BgmCmd_Track40), map7_s03_3.c:5365): case 3's
 * vial leg runs func_800E514C (LAST3), whose own default bumps
 * D_800F4805 3 -> 4 (:6570-6572) and state 4 matches NO case label ->
 * the master's default (:5518-5522) ENDS the chain; the row is the
 * SKIP path's own form (the pre-switch gate :5261-5267 jumps 0 < state
 * < 4 -> = 5, and case 5's vial leg ++ -> 6 :5356 FALLS THROUGH into
 * the crossfade) — where Track40 is ALREADY ACTIVE from LAST3's own
 * case-21 Bgm_NewSongPlay (:6262), so the engine's fire is the
 * Sd_ActiveBgmCheck-false NO-OP (bgm_utils.c:34-38). The port fires the
 * row at the walk END (the same collapse the -1 sfx rows ride); the
 * track_switch already-active branch carries the engine's no-op. The
 * no-vial default (case 3 else -> func_800E70F0) never reaches 6, and
 * the row rides LAST3 only — the LAST12 no-vial chain walk never fires
 * it. Corpus row: LAST3 {step -1, fnGroup 0, law 2, Track40}. */
static void sem_default_crossfade_rows(Sh1DmsPlayer *p) {
    for (int i = 0; i < p->semCrossN; i++) {
        const Sh1DmsSemCross *c = &p->semCross[i];
        if (c->fnGroup != p->semFnIdx || c->step != -1) continue;
        if (!c->track[0]) continue;
        LOG_INFO("[cutscene] the DEFAULT clause: Bgm_CrossfadeToTrack"
               "(%s) — the chain-master row (the walk-END fire, law %d)"
               "\n", c->track, c->law);
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] the walk END: the BGM "
                    "default-clause row fires (track %s, law %d)\n",
                    c->track, c->law);
        sh1_audio_bgm_track_switch(c->track, c->law);
    }
}

/* W195/W197 (the RC-2 census class): THE DRIVER'S OWN DEFAULT-CLAUSE
 * Event_ScreenFadeCmd ROWS — the semFades rows with step == -1 of the
 * ACTIVE fn group, fired in row order (the W175 "the driver's own -1
 * rows are the whole player-write law of the END" law — the same form
 * sem_default_sfx_rows / sem_default_crossfade_rows /
 * sem_default_spawn_rows and the envPair / fireKill / lensFlare /
 * lightInt / flagWrite loops already apply). The corpus census, every
 * cite re-read against the decomp @ae9ba34f3 (W197-FADE): 13 walked
 * driver-fns carry a type-0 (Black) fade-in NEXT TO the type-2 border
 * retract in their OWN default clause — CAFE map0_s01_events.c:457-458
 * (2 then 0), SQSU map4_s01_2.c:1261-1262 (2 then 0), AQRM fn0
 * map4_s01_2.c:770-771 (0 then 2) + fn1 :1067/:1070 (2 then 0), CHRC
 * map2_s01_2.c:462-464 (0 then 2), DRIVR map7_s01_2.c:1744-1745 (0
 * then 2; the MAP7_S02 twin func_800E0CB4 map7_s02_2.c:2830-2831 the
 * same), HP1F03 map3_s00_2.c:441-442 (0 then 2), HSPTL2
 * map3_s06_2.c:375-376 (2 then 0), HSPTL5 map4_s04_2.c:639-640 (2
 * then 0), HSPTL6 map7_s00_2.c:307-308 (2 then 0), LOCKER map1_s01.c:
 * 984-985 (2 then 0), NURSE2 map7_s01_2.c:538+:548 (2 then the
 * Q12(1.0f) black fade-in; the MAP7_S02 twin func_800DAA4C
 * map7_s02_2.c:673/:683 the same), SIP map6_s01_2.c:563-564 (0 then
 * 2) — the type-0 row is the engine's Screen_FadeStart(0, true,
 * false) un-black (events_util.c:249-253 -> fade.h:66-69:
 * Event_ScreenFadeCmd's fadeOut==false + Black leg); without it the
 * screen stays BLACK at the gameplay resume. The single-row drivers
 * (the type-2 retract alone: GARAGE1 map5_s03_2.c:575, HALLWAY
 * map7_s02_2.c:2218, HIDDEN1 :2053, POOL1 map5_s02_2.c:820, ENDC
 * map7_s03_3.c:7981, KITCHEN1 map7_s02_2.c:1569, RSU map6_s00.c:291,
 * LAST5 fn1 map7_s03_3.c:7192, UFO5 fn0 map6_s02_2.c:561 — the
 * EventFlag_469-FALSE else branch, the headless flags-FALSE default,
 * the W155 guard law) fire their own row through the same loop. Wait
 * rows never fire (their branch only polls, events_util.c:272-291).
 * The rows are content-deduped at BOTH loads (the embed loader's fade
 * parse dedupes; the compiled tables' generator dedupes) — the
 * twin-overlay drivers (NURSE2/DRIVR: the same fn in MAP7_S01 +
 * MAP7_S02) fire each distinct row ONCE, exactly the one fn the boot
 * ran. Returns the fire count. */
/* W222b: THE MASTER'S OWN DEFAULT-CLAUSE FADES — the chain.fades rows
 * the generator compiles (k_semCChainFades, step -1 = the master
 * func_800E3390's own `default:` clause, map7_s03_3.c:5510/:5511).
 * THE LAW: the ending fn's default bumps D_800F4805 (fn0's
 * `D_800F4805++` at :7066) and the master's switch has NO case 4 —
 * the state lands on the DEFAULT clause, whose body fires the
 * Event_ScreenFadeCmd(Start, false, 0, ...) black fade-IN (:5510) +
 * the (Start, false, 2, ...) border retract (:5511) BEFORE the map
 * event arms the next fn (func_800E3D18 -> E7380). The walk's concat
 * boundary (the fn-group hand-off below) is the port's model of that
 * boundary: the driver's own -1 rows fire first (sem_default_fade_rows
 * / sem_default_spawns2_rows — the fn's own default body), then THESE
 * rows (the master's default body), then the re-arm. Without the
 * :5510 fade-in the fn0 fade-out (its own case-7 Auto, :7059) holds
 * the FadeOutComplete black tile through the WHOLE fn1 god-birth
 * storm — the measured 39 s black window (t 149-187) over the
 * family the #1177 fix had just made visible. The case-5/case-8
 * rows (steps 5/8) are the vial-path skip states — they never fire
 * in the headless no-flags default (the master's walk never reaches
 * them: fn0's default goes to 4 -> the default clause, not 5), kept
 * compiled for the day the skip path is modeled. */
static void sem_chain_default_fades(Sh1DmsPlayer *p) {
    if (!p->semChain) return;
    /* THE MASTER-STATE GATE: the concat boundary must CROSS a chain
     * segment boundary — the current fn group is a chain seg AND the
     * next fn group is the FOLLOWING seg of the SAME driver (the
     * engine's between-fns master default: the fn's own default bumps
     * D_800F4805 onto the master's default clause, and the NEXT fn is
     * armed by a SEPARATE machine invocation — the E3D18 event for
     * the LAST5 fg0 -> fg1 form, map7_s03_3.c:5594-5634). The fn
     * groups ONE master state runs back-to-back (the LAST12 E3F30 ->
     * E4714 class: master case 1 -> case 2, no default clause between
     * them) must NOT fire — the old ungated form fired the :5510
     * fade-IN mid-LAST12 and derailed the whole chain's fade
     * lifecycle (the measured dead tail). */
    const char *cur = p->semC ? p->semC->name : NULL;
    if (!cur) return;
    int nSegsSel = 0;
    const Sh1SemCChainSeg *segsSel = sem_chain_segs(p->semChain,
                                                    &nSegsSel);
    int at = -1;
    for (int i = 0; i < nSegsSel; i++) {
        const Sh1SemCChainSeg *sg = &segsSel[i];
        if (strcmp(sg->dms, cur) == 0 && sg->fnGroup == p->semFnIdx) {
            at = i;
            break;
        }
    }
    if (at < 0) return;                 /* the current fn is not a chain seg */
    if (at + 1 >= nSegsSel) return;  /* no following seg */
    {
        const Sh1SemCChainSeg *nx = &segsSel[at + 1];
        if (strcmp(nx->dms, cur) != 0 || nx->fnGroup != p->semFnIdx + 1)
            return;                      /* the concat is not the seg crossing */
    }
    for (int i = 0; i < p->semChain->nFades; i++) {
        const Sh1SemCChainFade *f = &p->semChain->fades[i];
        if (f->step != -1) continue;          /* the default clause only */
        if (f->cmd == 1 /*ScreenFadeCmd_Wait: a poll, never a fire*/)
            continue;
        if (!sem_guard_pass(f->guard)) continue;
        sh1_cutscene_event_fade_cmd(1, f->fadeOut, f->fadeType,
                                    f->timestepQ12);
        LOG_INFO("[cutscene] the fn boundary: Event_ScreenFadeCmd(Start,"
               " %s, %d, Q12(%.4f), false) — the MASTER's own default-"
               "clause fade row (func_800E3390, the D_800F4805 machine;"
               " the black fade-in at 0 clears the ending fn's fade-out,"
               " the border retract at 2)\n",
               f->fadeOut ? "true" : "false", f->fadeType,
               (double)f->timestepQ12 / 4096.0);
    }
}

static int sem_default_fade_rows(Sh1DmsPlayer *p) {
    int fired = 0;
    for (int i = 0; i < p->semFadesN; i++) {
        const Sh1DmsSemFade *f = &p->semFades[i];
        if (f->step != -1 || f->fnGroup != p->semFnIdx) continue;
        if (f->cmd == 1 /*ScreenFadeCmd_Wait: a poll, never a fire*/)
            continue;
        sh1_cutscene_event_fade_cmd(1, f->fadeOut, f->fadeType,
                                    f->timestepQ12);
        LOG_INFO("[cutscene] the END: Event_ScreenFadeCmd(%s, %s, %d, "
               "Q12(%.4f), false) — the driver's own default-clause fade "
               "row (fadeType %s; the border retract at 2, the black "
               "fade-in at 0)\n",
               f->cmd == 2 ? "ScreenFadeCmd_Auto" :
                             "ScreenFadeCmd_Start",
               f->fadeOut ? "true" : "false", f->fadeType,
               f->timestepF,
               f->fadeType == 0 ? "Black" :
               f->fadeType == 1 ? "White" :
               f->fadeType == 2 ? "ScreenBorders" : "CutsceneBorders");
        fired++;
    }
    return fired;
}

/* W203: THE DEFAULT-CLAUSE spawns2 ROWS — the ending family's own
 * `default:` hides (func_800E9490 — `chara->model.charaId =
 * Chara_None;` and nothing else, map7_s03_3.c:8087-8090). The 8
 * corpus sites: LAST5 fn0 :7066 (Dahlia — the god-birth phase's own
 * end, the chain boundary before the farewell), LAST3 fn0
 * :6574-6575 (Kaufmann + Dahlia), LAST4 fn0 :6925 (Kaufmann),
 * LAST12 fn0 :5832 (Sibyl), ENDAA/ENDAB fn0 :7601, ENDC fn0 :7985.
 * The rows were compiled all along (k_semCSpawns2's step==-1 pool —
 * the generator extracts them, gen_driver_semantics.py:3646-3658)
 * but NO call site could ever fire one: sem_enter_step's loop
 * matches `s->step == step` against the WALKED step (>= 0 — the
 * terminal step<0 check intercepts before the dispatch), and sem_end
 * fired every OTHER -1 family (sfx/fades/animFlags/Chara_Spawn/
 * flags/clears) but never spawns2 — the walk's Dahlia stayed on
 * screen through the whole "Thank you daddy" epilogue (the owner's
 * "characters that are supposed to be visible only at a specific
 * time never disappear"). The fire law (the sem_enter_step form):
 * the fnGroup filter (the ENDING fn's own clause), the guard==3
 * audio-gate rows stay with the per-tick poll, the guard law, then
 * sem_spawn2_fire — kind 2's despawn (the W159 slot-despawn +
 * name-clear law). */
static void sem_default_spawns2_rows(Sh1DmsPlayer *p) {
    if (p->semSpawn2sN > 0) {
        for (int i = 0; i < p->semSpawn2sN; i++) {
            const Sh1DmsSemSpawn2 *s = &p->semSpawn2s[i];
            if (s->fnGroup != p->semFnIdx || s->step != -1) continue;
            if (s->guard == 3) continue;   /* the per-tick poll owns
                                             * the audio-gate rows */
            if (!sem_guard_pass(s->guard)) continue;
            sem_spawn2_fire(p, -1, s->kind, s->slot, s->chara,
                            s->swapStem[0] ? s->swapStem : NULL);
        }
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nSpawns2; i++) {
            const Sh1SemCSpawn2 *s = &cd->spawns2[i];
            if (s->fnGroup != p->semFnIdx || s->step != -1) continue;
            if (s->guard == 3) continue;   /* the per-tick poll owns
                                             * the audio-gate rows */
            if (!sem_guard_pass(s->guard)) continue;
            sem_spawn2_fire(p, -1, s->kind, s->slot, s->chara, s->swapStem);
        }
    }
}

/* W227: THE BOOT-VISIBILITY KEEP SET — one name per firing-capable
 * spawn row of THIS walk (see sh1_anm.c's sh1_anm_chara_spawn_pending_
 * boot for the engine law). Sources: the walk's own kind-0 Chara_Spawn
 * rows, the func_800E9444 slotSpawn rows (both table forms — the
 * loaded embed arrays and the compiled Sh1SemCDriver), the chain
 * master's own kind-5 rows, and EVERY chain segment driver's spawn
 * rows (the segment hand-off reloads each segment's tables — the
 * once-per-arm pass must see the later segments' rows too or it would
 * hold a chara off end-to-end whose spawn fires two segments in).
 * Guard-protected rows count (a guarded row is a real engine row; the
 * headless flags-FALSE default simply never fires it); rosterShared
 * rows do NOT (W164-A: the union copy never fires — its chara's real
 * row, if any, is the non-shared copy that does). */
#define SEM_VIS_KEEP_MAX 192
static void sem_vis_keep_add(const char *const *keep, int *nKeep,
                             const char *name) {
    if (!name || !name[0] || *nKeep >= SEM_VIS_KEEP_MAX) return;
    const char *kn = (!strncmp(name, "Chara_", 6) && name[6]) ?
                     name + 6 : name;
    for (int i = 0; i < *nKeep; i++) {
        const char *k = keep[i];
        if (!strncmp(k, "Chara_", 6) && k[6]) k += 6;
        if (!strcmp(k, kn)) return;
    }
    /* keep[] is const-char* storage owned by the caller's stack array */
    ((const char **)keep)[*nKeep] = name;
    (*nKeep)++;
}

static void sem_spawn_pending_boot_pass(Sh1DmsPlayer *p) {
    const char *keep[SEM_VIS_KEEP_MAX];
    int nKeep = 0;
    for (int i = 0; i < p->semSpawnsN; i++)
        if (p->semSpawns[i].kind == 0 && !p->semSpawns[i].rosterShared)
            sem_vis_keep_add(keep, &nKeep, p->semSpawns[i].chara);
    if (p->semSpawn2sN > 0) {
        for (int i = 0; i < p->semSpawn2sN; i++)
            if (p->semSpawn2s[i].kind == 1)
                sem_vis_keep_add(keep, &nKeep, p->semSpawn2s[i].chara);
    } else {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nSpawns2; i++)
            if (cd->spawns2[i].kind == 1)
                sem_vis_keep_add(keep, &nKeep, cd->spawns2[i].chara);
    }
    if (p->semChain) {
        for (int i = 0; i < p->semChain->nRows; i++)
            if (p->semChain->rows[i].kind == 5)
                sem_vis_keep_add(keep, &nKeep, p->semChain->rows[i].s);
        int nSegsSel = 0;
        const Sh1SemCChainSeg *segsSel = sem_chain_segs(p->semChain,
                                                        &nSegsSel);
        for (int s = 0; s < nSegsSel; s++) {
            const Sh1SemCDriver *sd =
                sh1_dms_semc_find(segsSel[s].dms);
            if (!sd) continue;
            for (int i = 0; i < sd->nSpawns; i++)
                if (sd->spawns[i].kind == 0 && !sd->spawns[i].rosterShared)
                    sem_vis_keep_add(keep, &nKeep, sd->spawns[i].chara);
            for (int i = 0; i < sd->nSpawns2; i++)
                if (sd->spawns2[i].kind == 1)
                    sem_vis_keep_add(keep, &nKeep, sd->spawns2[i].chara);
        }
    }
    sh1_anm_chara_spawn_pending_boot(keep, nKeep);
}

static void sem_end(Sh1DmsPlayer *p) {
    /* W220: THE LIGHTNING FAMILY SURVIVES THE WALK END — the engine's
     * own law. The master's default clause (the cutscene END stack,
     * map7_s03_3.c:5493-5522) carries NO D_800F4820 clear: the epilogue
     * static family (D_800F4820, armed at the case-5 :7139) keeps
     * rendering through the END stack and INTO the ending screens —
     * the clears live in the LATER fns' own clauses (:7539/:7592 in
     * func_800E787C, :7781 in func_800E86BC, :6624 in func_800E62CC,
     * :5630 in func_800E3D18 — each the ending-family continuation's
     * own case body, none the END stack itself). The old unconditional
     * reset here killed the family exactly at the walk END (t~218 on
     * LAST5): every render past the END drew a dead frame — the
     * finale's frozen tail (the owner's "the majority of the end of
     * the cutscene doesn't play"). The family's port lifecycle (W231,
     * the truth of the two clears): the scene-load map-boot reset —
     * sh1_lightning_reset at sh1_main.c's Map_WorldObjectsInit
     * stand-in (the engine's own boot clear: D_800F4820 = 0 at :8172
     * + func_800D5D24/func_800E16FC at :8174-8175, registered as the
     * overlay's .initWorldObjects, header.c:61 -> func_8005E650,
     * env_effects.c:305-307 -> GameBoot_InGameInit, game_boot.c:297)
     * — plus the next walk's own clauses (the tables' rows when a
     * driver carries one: W231's LAST4 case-0 clear / case-11 arm
     * pair, the k_semLnHooks act-4 rows) — the engine's own two
     * lifecycles. (The pre-W231 wording claimed "the boot's
     * player_init reset" — that call site never existed.) */
    /* W148: the timer_C6 fade state clears with the family (the next
     * fn's own D_800F4820 = 0 + the master's restore — the SubCharacter
     * state is the engine's map-exit reset class) */
    sh1_anm_timer_c6_clear();
    /* W179: the chara-model transparent state clears with the family
     * (the engine's registered model is freed at the map exit — the
     * next arm re-registers at its own load law, draw.c:1124-1196) */
    sh1_anm_transparent_clear();
    if (p->ended) return;
    p->ended = 1;
    sem_animflag_fire(p, -1);   /* W155: the default-clause restore rows */
    sem_sfxpos_fire(p, -1);     /* W155: the default-clause SFX rows */
    /* W181 (S3, sub-bug 3): the default-clause BGM crossfade rows (the
     * chain-master class, law 2 — the master's own crossfade past the
     * finale, fired at the walk END) */
    sem_default_crossfade_rows(p);
    /* W207 (ARROWS): the MASTER-DEFAULT controller-arm rows (law 2, the
     * crossfade precedent): the master's own default
     * (map7_s03_3.c:5493-5522) fires the vial-leg func_800DD9D4(
     * &NPC_CHARA(2)) (:5500) after the vial walk's fn default bumps
     * D_800F4805 past the last case label — the folded step -1 row
     * fires here, at the walk END (control 10 hands straight to 11,
     * incubus.c:760-767 — the control word only, the honest no-map) */
    {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        for (int i = 0; cd && i < cd->nCharaArms; i++) {
            const Sh1SemCCharaArm *r = &cd->charaArms[i];
            if (r->fnGroup != p->semFnIdx || r->step != -1) continue;
            sem_charaarm_fire(p, -1, r);
        }
    }
    /* W175 (the W163-B re-audit): THE DRIVER'S OWN -1 ROWS carry the
     * whole player-write law of the END — nothing else writes. The old
     * `!sem_player_calls(...) && p->semChain -> sem_player_write
     * (p, -1, 53, 1)` fallback applied the ONE ControlUnfreeze(true)
     * site of the endings' master default (map7_s03_3.c:5494 — the
     * whole family has exactly four unfreeze sites: :5494 true,
     * :7599/:7820/:7983 false, func_800E787C/func_800E86BC/
     * func_800E8D20) to the two CHAINED replays' segment ends, where the
     * engine writes NOTHING: the LAST12 chain ends at func_800E4714's
     * default (map7_s03_3.c:6099-6102 — sysStateSteps[0] = 0 +
     * D_800F4805++ ONLY, the master's case 3 continues; the eng
     * FIN_bad trace holds status 99/state 171 through the boundary
     * tick), and the LAST5 chain ends at func_800E3D18's default
     * (map7_s03_3.c:5633-5638 — SysWork_StateSetNext(Gameplay) +
     * D_800F4805 = 0 + Savegame_EventFlagSet(EventFlag_587), NO
     * unfreeze; the eng FIN_last5b window ends on st97/k936 held,
     * state 162). The 53+503 direct idle write IS the law at
     * func_800E3390's own default (:5493-5522) — but no port replay
     * walks it: the standalone entries end at their branch fns' own
     * defaults (the kind-2 rows), and LAST3/LAST4's branch fns
     * (func_800E3F30/func_800E514C) never unfreeze at all. The three
     * verbatim forms, per the armed driver's k_playerControlCalls
     * rows: kind 3 = Player_ControlUnfreeze(true) writes 53 + the
     * 503/Q12(503)/Q12(1.0) idle pose (player.c:305-319); kind 2 =
     * Player_ControlUnfreeze(false) writes NO status (player.c:321 ->
     * Player_ExtraStateSet(None), player.h:508-516) — the SAME-tick
     * normal control idles him naturally (Player_Update's
     * !DisableControl path, player_control.c:896-904 -> status 52,
     * eng NURSE2 tick 693/FIN_endc's last tick st52/a0x680); no row =
     * the driver's default clause unfreezes nothing (NURSE1/
     * KITCHEN1/LAST3/LAST4) — the player KEEPS his cutscene animation
     * (the eng NURSE1/KITCHEN1 windows end on their last case's
     * status). */
    sem_player_calls(p, -1, 0);
    /* --- the ordered restore chain (map7_s03_3.c:5493-5522) ---------- */
    /* 1. Player_ControlUnfreeze — the driver's own -1 row's form
     *    (kind 3 true at DRIVR/HSPTL2/HSPTL6/SIP/SQSU/POOL1 + OPEN's
     *    skip branch; kind 2 false at NURSE2 map7_s01_2.c:531, AMUSE2
     *    map6_s04_2.c:3148, the endings' branch fns; none at all = the
     *    no-unfreeze defaults) + the state hand-back */
    LOG_INFO("[cutscene] the END: %s + SysWork_StateSetNext("
           "SysState_Gameplay) (%s — the port's gameplay return rides "
           "the ended edge)\n",
           sem_player_unfreeze_kind(p) == 3 ? "Player_ControlUnfreeze(true)"
           : sem_player_unfreeze_kind(p) == 2 ? "Player_ControlUnfreeze(false)"
           : "no Player_ControlUnfreeze (the default clause has none — "
             "the player keeps his cutscene animation)",
           sem_player_unfreeze_kind(p) == 3 ? "player.c:295-319, the "
           "driver's own default-clause row"
           : sem_player_unfreeze_kind(p) == 2 ? "player.c:321-324 -> "
           "Player_ExtraStateSet(None), the driver's own default-clause "
           "row"
           : "the engine's own default clause");
    /* 1b. W204-F1: the default clause's Chara_AnimReset rows — the
     *     engine fires them between the unfreeze and the vcam return
     *     (AMUSE1's Chara_AnimReset(&NPC_CHARA(0), false),
     *     map6_s04_2.c:2663->:2666->:2667); the -1 rows ride the SAME
     *     sem_npcanimlock_fire (the Unlocked-flag half — the table's
     *     own W204-F1 note documents the unmodeled controller fields). */
    sem_npcanimlock_fire(p, -1);
    /* 2. vcReturnPreAutoCamWork(true) — :5496: the user flags clear, the
     *     warp flags re-arm, the projection resets (W134-A6's stack, now
     *     at the natural END — the Z-key disarm keeps its own fire) */
    vcam_cutscene_end();
    LOG_INFO("[cutscene] the END: vcReturnPreAutoCamWork(true) — "
           "vcam_cutscene_end (map7_s03_3.c:5496; the W134-A6 exit "
           "stack: the flags + the warp re-arm + the projection "
           "reset)\n");
    /* 2b. W192: the default-clause Chara_Spawn rows — the step==-1
     *     spawn rows fire here (Chara_ProcessLoads' synchronous form +
     *     the first-free-slot spawn, spawn.c:79-121): PARK's
     *     MonsterCybil (map6_s04_2.c:1994-1995) and OPEN's Cheryl
     *     (map0_s00_2.c:221-222) — the post-cutscene actors the
     *     engine's `default:` body spawns before its flag writes (the
     *     PARK :1995 -> :1997 order this placement mirrors). */
    sem_default_spawn_rows(p);
    /* 2c. W203: the ending fn's own `default:` func_800E9490 hides —
     *     the chain's LAST segment, the standalone, and the concat-
     *     final walks END here (the middle chain segments and the
     *     concat boundaries fired theirs at their own hand-offs). */
    sem_default_spawns2_rows(p);
    /* 3. the savegame flag sets — :5508 (the class list's #5: AMUSE2's
     *     EventFlag_451 at map6_s04_2.c:3155; NURSE1's EventFlag_482 at
     *     map7_s01_2.c). W183-E1b: the headless replay now WRITES them
     *     into the in-session event-flag state (g_sh1xEventFlags) — the
     *     E-SPLIT chain's own law: the fn's default-clause END rows are
     *     what the follow-up map events gate on (AQRM fn0's
     *     Savegame_EventFlagSet(EventFlag_305) at map4_s01_2.c:767 arms
     *     nothing itself, but fn1's END row is 306 and the fn1-arming
     *     row [17]'s transitionFlags law writes 306 at ITS arm; PARK
     *     fn0's EventFlag_441 at map6_s04_2.c:1997 is the row [5] Fmv
     *     chain's own required flag). The rows: the compiled
     *     Sh1SemCFlagWrite step==-1 set/clear sites of the ACTIVE fn
     *     group; a driver with none keeps the honest no-row print. */
    {
        const Sh1SemCDriver *cd = sem_cdrv(p);
        int fired = 0;
        for (int i = 0; cd && i < cd->nFlagWrites; i++) {
            const Sh1SemCFlagWrite *r = &cd->flagWrites[i];
            if (r->fnGroup != p->semFnIdx || r->step != -1) continue;
            if (!sem_guard_pass(r->guard))   /* W199b: the same law */
                continue;
            if (r->op == 1)
                sh1x_event_flag_clear(r->flagIdx);
            else
                sh1x_event_flag_set(r->flagIdx);
            fired = 1;
            LOG_INFO("[cutscene] the END: Savegame_EventFlag%s(EventFlag_"
                   "%d) — the driver's own default-clause flag row, "
                   "WRITTEN to the event-flag state (the E-SPLIT "
                   "chain's gate source)\n",
                   r->op == 1 ? "Clear" : "Set", r->flagIdx);
        }
        if (!fired)
            LOG_INFO("[cutscene] the END: Savegame_EventFlagSet(...) — no "
                   "default-clause flag row in this driver (the honest "
                   "no-row form; map7_s03_3.c:5508's own EventFlag_577 "
                   "row class)\n");
    }
    /* 4. the default clause's OWN Event_ScreenFadeCmd rows (W195/W197,
     *     the RC-2 class — the sem_default_fade_rows law above): every
     *     fade row of the armed driver's default clause, in verbatim
     *     row order. A driver with NO default-clause fade row keeps
     *     the single generic retract (the W134 presentation law: the
     *     engine runs no fade code in those defaults — NURSE1
     *     map7_s01_2.c:378-384, PARK map6_s04_2.c:1987-1997, LAST12's
     *     func_800E4714 map7_s03_3.c:6099-6102, AMUSE1 map6_s04_2.c:
     *     2655-2686, the AMUSE2/AMUSE2B one-fn default map6_s04_2.c:
     *     3147-3175 (its Screen_FadeTimestepReset :3149 is the
     *     held-black fade-OUT epilogue, NOT a fade row — the screen
     *     stays black into the gameplay resume by the engine's own
     *     design), UFO5 fn2 (no default at all, map6_s02_2.c:1783) —
     *     and the ended edge's consumer keeps its own state-stabilized
     *     guard). */
    if (!sem_default_fade_rows(p)) {
        /* the generic border retract — Event_ScreenFadeCmd(Start,
         * false, 2, Q12(0.0f), false) :5511 (the letterbox's
         * FadeOutStart) */
        sh1_cutscene_event_fade_cmd(1, 0, 2 /*ScreenBorders*/, 0);
        LOG_INFO("[cutscene] the END: Event_ScreenFadeCmd("
               "ScreenFadeCmd_Start, false, 2, Q12(0.0f), false) — the "
               "border retract (map7_s03_3.c:5511; no default-clause "
               "fade row in this driver — the W134 presentation law)\n");
    }
    /* 5. g_Cutscene_Timer = NO_VALUE — :5513 (the DMS-off sentinel: the
     *     samplers freeze; the AMUSE2 form map6_s04_2.c:2385/:3148+) */
    p->semDmsOff = 1;
    p->timerQ12 = -1;
    LOG_INFO("[cutscene] the END: g_Cutscene_Timer = NO_VALUE "
           "(map7_s03_3.c:5513 — the samplers freeze at the last "
           "sample)\n");
    /* 6. SD_Call(19) — :5517: the dialogue XA stop */
    sh1_audio_dialogue_xa_stop();
    LOG_INFO("[cutscene] the END: SD_Call(19) — the dialogue XA stop "
           "(map7_s03_3.c:5517)\n");
    /* 7. the chara clears — the default-clause slot frees
     *     (Chara_ModelCharaIdClear sites, AMUSE2's :3152-3153).
     *     W192: the fnGroup filter — the same law every -1 family
     *     carries (sem_default_sfx_rows W135-A7: "the fnGroup filter is
     *     the ending fn's OWN clause ... PARK's event-dispatched
     *     group-2 row never fires in the headless walk — its cases
     *     never run either"; sem_default_crossfade_rows W181;
     *     sem_default_spawn_rows W192). The ONE corpus row the filter
     *     exists for: PARK's `Chara_ModelCharaIdClear(&NPC_CHARA(0))`
     *     at map6_s04_2.c:2398 sits in MapEvent_CutsceneCybilDeath's
     *     default (fn group 2 — the EventFlag_470-gated boss-death
     *     event, the table's own trigger row), NOT in the boot fn's:
     *     func_800E1D50's default (:1988-1998) runs NO clear (the
     *     verbatim body: timer NO_VALUE, Unfreeze(false), SetNext,
     *     vcReturnPreAutoCamWork, ProcessLoads, the MonsterCybil
     *     Chara_Spawn :1995, func_800E15FC, the 441 flagSet :1997 —
     *     break). The engine never runs the CybilDeath event inside
     *     the flag-440 replay; the walk must not fire its clear at
     *     the boot fn's END either. All 17 other corpus -1 rows are
     *     their own fn group 0's (AMUSE1/AMUSE2/AMUSE2B/AQSH1/CHRC/
     *     HALLWAY/HSPTL2..6/LOCKER/NURSE1 x2 — 18 in the JSON, 17 in
     *     the compiled table's NURSE1 fn-twin dedupe; the V1 fleet's
     *     census) — the filter passes every one unchanged. */
    for (int i = 0; i < p->semClearsN; i++) {
        const Sh1DmsSemClear *c = &p->semClears[i];
        if (c->step != -1 || c->npc < 0 || c->npc >= SH1_DMS_SEM_SLOTS)
            continue;
        if (c->fnGroup != p->semFnIdx) continue;  /* W192: the ending
                                                   * fn's OWN clause */
        if (c->op == 1) { sem_status_inc(p, -1, c->npc); continue; }
        if (c->op == 2) { sem_status_dec(p, -1, c->npc); continue; }
        LOG_INFO("[cutscene] the END: Chara_ModelCharaIdClear(&NPC_CHARA(%d))"
               " — slot %d freed\n", c->npc, c->npc);
        /* W159: the default-clause clear despawns the instance too
         * (spawn.c:139 + npc_main.c:256-260) */
        if (p->semSlots[c->npc][0]) sh1_anm_chara_slot_despawn(p->semSlots[c->npc]);
        p->semSlots[c->npc][0] = 0;
    }
    /* 7b. W172 (world-env audit): THE DRIVER'S DEFAULT CLAUSE —
     *     `WorldEnv_PresetsSet(idx0, idx1)` (world/effects.c:301-305).
     *     Four corpus drivers switch the env from their default clause
     *     (DWSTWY map3_s02_2.c:371 (2,2); SQSU map4_s01_2.c:1263 and SIP
     *     map6_s01_2.c:557 the nightmare pair (7,4); AQRM
     *     map4_s01_2.c:944 case 9) — the default clause IS the cutscene's
     *     end path, so those swaps happen exactly here in the engine (the
     *     driver's switch falls through to `default:` before the shared
     *     epilogue). Fire the driver's own step==-1 rows; a driver with
     *     none leaves the env as its last case set it (the engine runs no
     *     code). */
    {
        int fired = 0;
        if (p->semEnvPairsN > 0) {
            for (int i = 0; i < p->semEnvPairsN; i++) {
                const Sh1DmsSemEnvPair *r = &p->semEnvPairs[i];
                if (r->step != -1) continue;
                sem_envpair_apply(r->idx0, r->idx1, -1,
                                  "the driver's own default clause");
                fired = 1;
            }
        } else {
            const Sh1SemCDriver *cd = sem_cdrv(p);
            for (int i = 0; cd && i < cd->nEnvPairs; i++) {
                const Sh1SemCEnvPair *r = &cd->envPairs[i];
                if (r->step != -1) continue;
                sem_envpair_apply(r->idx0, r->idx1, -1,
                                  "the driver's own default clause");
                fired = 1;
            }
        }
        if (fired)
            LOG_INFO("[cutscene] the END: the default clause's "
                   "WorldEnv_PresetsSet row fired (world/effects.c:301)\n");
    }

    /* 7b-W219 (the eased WorldEnv transitions): THE DRIVER'S DEFAULT-
     * CLAUSE TRANSITION ARM — DWSTWY's default clause arms its (7,7)
     * eased blend right after the instant (2,2) swap (map3_s02_2.c:
     * 371-372, the engine's own statement order). Fire the driver's
     * own step==-1 rows; a driver with none arms nothing (the engine
     * runs no code). */
    {
        int firedt = 0;
        if (p->semEnvTransitionsN > 0) {
            for (int i = 0; i < p->semEnvTransitionsN; i++) {
                const Sh1DmsSemEnvTransition *r =
                    &p->semEnvTransitions[i];
                if (r->step != -1) continue;
                sem_envtransition_fire_one(r->idx0, r->idx1, r->varId,
                                           r->startQ12, r->endQ12,
                                           r->seedQ12, -1,
                                           "the driver's own default "
                                           "clause");
                firedt = 1;
            }
        } else {
            const Sh1SemCDriver *cd = sem_cdrv(p);
            for (int i = 0; cd && i < cd->nEnvTransitions; i++) {
                const Sh1SemCEnvTransition *r = &cd->envTransitions[i];
                if (r->step != -1) continue;
                sem_envtransition_fire_one(r->idx0, r->idx1, r->varId,
                                           r->startQ12, r->endQ12,
                                           r->seedQ12, -1,
                                           "the driver's own default "
                                           "clause");
                firedt = 1;
            }
        }
        if (firedt)
            LOG_INFO("[cutscene] the END: the default clause's eased "
                     "WorldEnv_TransitionStart row armed "
                     "(world/effects.c:335)\n");
    }

    /* 7c. W179 (AQRM fire audit): THE DRIVER'S DEFAULT-CLAUSE FIRE KILL —
     *     the BACKWARD all-slot clear the AQRM default clause runs
     *     (map4_s01_2.c:1062-1065: `for (i = ARRAY_SIZE(g_Particle_
     *     Buffer) - 1; i >= 0; i--) g_Particle_Buffer[i].field_A = 0;`
     *     — the case-9 kill's own form, run again on the cutscene's end
     *     path). Fire the driver's own step==-1 rows; a driver with none
     *     leaves the family as its last case set it (the engine runs no
     *     code — a killed fire stays killed: free slots never respawn
     *     under any mode). */
    {
        int fired = 0;
        if (p->semFireKillsN > 0) {
            for (int i = 0; i < p->semFireKillsN; i++) {
                const Sh1DmsSemFireKill *r = &p->semFireKills[i];
                if (r->step != -1) continue;
                sem_fire_kill_apply(-1, "the driver's own default clause");
                fired = 1;
            }
        } else {
            const Sh1SemCDriver *cd = sem_cdrv(p);
            for (int i = 0; cd && i < cd->nFireKills; i++) {
                const Sh1SemCFireKill *r = &cd->fireKills[i];
                if (r->step != -1) continue;
                sem_fire_kill_apply(-1, "the driver's own default clause");
                fired = 1;
            }
        }
        if (fired)
            LOG_INFO("[cutscene] the END: the default clause's fire-kill "
                   "row fired (map4_s01_2.c:1062-1065)\n");
    }

    /* 7d. W197 (vfxwire): THE DRIVER'S DEFAULT-CLAUSE SMOKE KILL — the
     *     AMUSE1 default clause's func_800E7944(3) (map6_s04_2.c:2657:
     *     D_800C4414 &= ~(1 << 1) + every 13/14 slot freed — the case-10
     *     kill's own form, run again on the cutscene's end/skip path).
     *     Fire the driver's own step==-1 smokeStage rows; a driver with
     *     none leaves the family as its last case set it. */
    {
        int fired = 0;
        if (p->semSmokeStagesN > 0) {
            for (int i = 0; i < p->semSmokeStagesN; i++) {
                const Sh1DmsSemSmokeStage *r = &p->semSmokeStages[i];
                if (r->step != -1) continue;
                sem_smoke_stage_apply(p, -1, r->dmsChara,
                                      r->offXQ12, r->offYQ12, r->offZQ12,
                                      r->stage,
                                      "the driver's own default clause");
                fired = 1;
            }
        } else {
            const Sh1SemCDriver *cd = sem_cdrv(p);
            for (int i = 0; cd && i < cd->nSmokeStages; i++) {
                const Sh1SemCSmokeStage *r = &cd->smokeStages[i];
                if (r->step != -1) continue;
                sem_smoke_stage_apply(p, -1, r->dmsChara,
                                      r->offXQ12, r->offYQ12, r->offZQ12,
                                      r->stage,
                                      "the driver's own default clause");
                fired = 1;
            }
        }
        if (fired)
            LOG_INFO("[cutscene] the END: the default clause's smoke-kill "
                   "row fired (map6_s04_2.c:2657)\n");
    }

    /* 8. LensFlare_LensFlareEnable() — lens_flare.c:41-44 — as the
     *    DRIVER's own default-clause row, not as a general END law.
     *    W171 (lens-flare audit): the census is explicit — 12 corpus
     *    drivers re-enable from their default clause (AMUSE2
     *    map6_s04_2.c:3164, NURSE2 map7_s01_2.c:539, AQSH1
     *    map4_s01_2.c:641, ...), but AQRM (map4_s01_2.c:856) and
     *    HSPTL4 (map4_s04_2.c:326) DISABLE at case 0 and never enable:
     *    in the engine no code runs at the end of those cutscenes, so
     *    `flare_inhibit_f` simply STAYS true until the next map load's
     *    shLensFlareInit (lens_flare.c:28-35). The old unconditional
     *    enable here forced the flare back on for those two. The master
     *    chain's epilogue carries no Enable either (map7_s03_3.c:5513-
     *    5522: Game_FlashlightAttribsSet() + lightIntensity only) — so
     *    the rows ARE the whole law. */
    {
        int fired = 0;
        if (p->semLensFlaresN > 0) {
            for (int i = 0; i < p->semLensFlaresN; i++) {
                const Sh1DmsSemLensFlare *r = &p->semLensFlares[i];
                if (r->step != -1) continue;
                sem_lensflare_apply(r->set, -1,
                                    "the driver's own default clause");
                fired = 1;
            }
        } else {
            const Sh1SemCDriver *cd = sem_cdrv(p);
            for (int i = 0; cd && i < cd->nLensFlares; i++) {
                const Sh1SemCLensFlare *r = &cd->lensFlares[i];
                if (r->step != -1) continue;
                sem_lensflare_apply(r->set, -1,
                                    "the driver's own default clause");
                fired = 1;
            }
        }
        if (!fired)
            LOG_INFO("[cutscene] the END: no LensFlare row in this "
                   "driver's default clause — flare_inhibit_f is LEFT AS "
                   "THE LAST CASE SET IT (map7_s03_3.c:5513-5522 carries "
                   "no Enable; only a map load's shLensFlareInit resets "
                   "it, lens_flare.c:28-35)\n");
    }
    /* W219 (the W218-A3 flashlight spec): the driver's own DEFAULT-
     * clause Game_TurnFlashlightOn rows (SQSU map4_s01_2.c:1269, SIP
     * map6_s01_2.c:556, NURSE2 map7_s01_2.c:544) — the END-law twin
     * of the step-entry fire (the same step -1 pass the W170/W171
     * families ride; sem_flashlight_fire matches r->step == -1). */
    sem_flashlight_fire(p, -1);
    /* 9. Game_FlashlightAttribsSet() + lightIntensity = Q12(1.0f) —
     *     :5521 (the effects.c:211-218 law: intensity 1.0 + the
     *     flashlight's own light attribs; the port's carrier restore) */
    sh1_cutscene_light_restore();
    LOG_INFO("[cutscene] the END: Game_FlashlightAttribsSet() + "
           "g_SysWork.lightIntensity = Q12(1.0f) (map7_s03_3.c:5521; "
           "the boot light restored through sh1_cutscene_light_restore)\n");
    /* W170 (lightIntensity audit): THE WORLD-LIGHT MULTIPLIER AT THE
     * END. The engine's END law is effects.c:211-218 —
     * Game_FlashlightAttribsSet() writes `g_SysWork.lightIntensity =
     * Q12(1.0f)` before restoring the flashlight's bone pair — and the
     * drivers own default clauses that carry an explicit restoration row
     * (15 corpus drivers: e.g. AMUSE2 map6_s04_2.c:2671, NURSE2's twin
     * :539-542, HIDDEN1 map7_s02_2.c:2057) write their own value at the
     * same moment. Fire the driver's own step==-1 rows first (the
     * verbatim site order: the default clause's body, then the shared
     * epilogue); with no such row the epilogue's Q12(1.0f) is the value
     * (and the pre-cutscene carrier value — the boot snapshot — is what
     * the identity restores to). */
    {
        int restored = 0;
        if (p->semLightIntsN > 0) {
            for (int i = 0; i < p->semLightIntsN; i++) {
                const Sh1DmsSemLightInt *r = &p->semLightInts[i];
                if (r->step != -1) continue;
                sh1_scene_light_intensity_q12_set(r->valueQ12);
                restored = 1;
                LOG_INFO("[cutscene] the END: g_SysWork.lightIntensity = "
                       "%.4f (Q12 %d) — the driver's own default-clause "
                       "restoration row\n",
                       (double)r->valueQ12 / 4096.0, r->valueQ12);
            }
        } else {
            const Sh1SemCDriver *cd = sem_cdrv(p);
            for (int i = 0; cd && i < cd->nLightInts; i++) {
                const Sh1SemCLightInt *r = &cd->lightInts[i];
                if (r->step != -1) continue;
                sh1_scene_light_intensity_q12_set(r->valueQ12);
                restored = 1;
                LOG_INFO("[cutscene] the END: g_SysWork.lightIntensity = "
                       "%.4f (Q12 %d) — the driver's own default-clause "
                       "restoration row\n",
                       (double)r->valueQ12 / 4096.0, r->valueQ12);
            }
        }
        if (!restored) {
            /* no row: the epilogue's own Game_FlashlightAttribsSet value
             * is the pre-cutscene carrier (the boot snapshot) */
            sh1_scene_light_intensity_q12_set(p->semLightIntBootQ12);
            LOG_INFO("[cutscene] the END: g_SysWork.lightIntensity = "
                   "%.4f (Q12 %d) — the boot value (no default-clause "
                   "row; effects.c:211-218's Game_FlashlightAttribsSet "
                   "writes Q12(1.0f) and the carrier snapshotted at "
                   "boot)\n",
                   (double)p->semLightIntBootQ12 / 4096.0,
                   p->semLightIntBootQ12);
        }
    }
    /* 10. func_8003D01C() + Player_WeaponAttackRestore() — :5515-5516
     *     (the held-item hide-flag clear + the weapon-attack restore —
     *     the weapon surface is the W135-A3 lane, print-only here) */
    LOG_INFO("[cutscene] the END: func_8003D01C() + "
           "Player_WeaponAttackRestore() (map7_s03_3.c:5515-5516 — the "
           "weapon surface is the W135-A3 lane; the honest print)\n");
    LOG_INFO("[cutscene] driver walk: the DEFAULT clause — the cutscene "
           "END (step %d)\n", p->semStep);
    /* W135-A1 (PRIMARY FIX): THE END CLAUSE'S UNFREEZE VARIANT is OPEN's
     * OWN direct form, NOT a general one — but the W135 census (a
     * literal `if (skip)` grep) UNDERCOUNTED: skip-derived bools steer
     * END-side effects in at least FOUR more places a literal grep
     * misses (W217-C4, every site opened):
     *   - map1_s02.c:342-367 (func_800DA384 default): `if (isSkipped)`
     *     warps the player (vx = Q12(-18.18f)) + Unfreeze(true) vs the
     *     plain exit;
     *   - map1_s01.c:978-1001 (func_800D87C0 default): the skip gate's
     *     D_800DD598=1 suppresses Player_WeaponAttackRestore();
     *   - map6_s02_2.c:341: `if (!hasSkippedEarly) { func_8003D01C();
     *     Player_WeaponAttackRestore(); }` (a case-body gate);
     *   - map1_s02.c:888-891: `if (!D_800E1FD8) { Player_WeaponAttack
     *     Restore(); }` (a case-body gate).
     * OPEN's own default (map0_s00_2.c:199-215, MapEvent_Cutscene
     * Opening) remains the only DIRECT `if (skip)` steering: `if (skip)
     * { Player_ControlUnfreeze(true); SysWork_StateSetNext(Gameplay);
     * if (Screen_IsFadeFinished()) Event_ScreenFadeCmd(Start, false, 0,
     * Q12(0), false); } else { Player_ControlUnfreeze(false);
     * SysWork_StateSetNext(Gameplay); }`. The plain-END census claim
     * holds for the UNFREEZE surface only (NURSE1 map7_s01_2.c's
     * default carries no unfreeze); the WEAPON-RESTORE surface is
     * skip-steered in the four sites above — this print fires it
     * unconditionally (the weapon surface is the W135-A3 lane; the
     * honest print). The OPEN walk's own sub-machine prints its own
     * variant line (sh1_dms_player_step); this generic sem_end prints
     * the engine's default-clause form WITHOUT the skip steering — the
     * print below is the every-driver truth (the plain SetNext), and
     * the SKIP-variant line appears ONLY on the OPEN path. The TRUE
     * variant resets the player's anim to Idle at kf 503
     * (Player_ControlUnfreeze's setIdle, player.c:295-320) — the port
     * has no player-control freeze to release (the viewer owns no
     * gameplay state); the print is the END law's own form. */
    LOG_INFO("[cutscene] the END: SysWork_StateSetNext(SysState_Gameplay)"
           " — the default clause's own END form%s\n",
           p->semSkipUsed
             ? "; the driver's skip bool latched (the OPEN family's own "
               "unfreeze variant rides its sub-machine print)"
             : "");
}

/* ==================================================================== */
/* W183-E1b: THE E-SPLIT ARM SURFACE — the follow-up map-event fns.      */
/* ==================================================================== */
/* THE DEFECT (W182's E-SPLIT, the measured front 2): the follow-up
 * map-event fns never walk — the walk ends at fn group 0's default
 * clause ("event-dispatched groups never auto-follow", the W134-W2a/3
 * print above) because the ENGINE never auto-follows either: the NEXT
 * fn is armed by the map-event scanner (Event_Update, events_main.c:
 * 14-213 — the TouchObbFacing/Button/requiredFlag chains of
 * map_events.c) firing the s_EventData row whose eventParam indexes
 * g_MapEventFuncs (game_sys_states.c:805-813:
 * g_MapOverlayHdr.mapEventFuncs[g_MapEventParam]()). This surface is
 * the port of THAT arm: the scanner (sh1_worldobj.c's wobj walk, a
 * LATER unity component) calls it on a fired EventCallback row; the
 * eventParam match IS the eventFunc match (the GLB's eventFunc string
 * is mapEventFuncs[eventParam] resolved at parse — same table, same
 * index, sh1_mapdata.c:469-473).
 *
 * THE RE-ARM (the engine's own state transition, expressed on the
 * port's walk): the sequential hand-off's own reset law (fn group N,
 * step 0, the entered latch cleared, the msg/audio cursors re-seeded,
 * the accumulators zeroed) + p->ended = 0 (the W143 stand-down flag —
 * the walk re-enters exactly like a fresh arm) + the ARM-TIME
 * COMPLETE-FLAG law of SysState_EventCallback_Update (game_sys_states.c:
 * 805-810): `if (g_MapEventData->transitionFlags != AreaTransitionFlag_
 * None) Savegame_EventFlagSetAlt(g_MapEventData->completeFlag);` — AQRM's
 * row [17] (UnfreezeWorld) writes EventFlag_306 at the arm, the flag its
 * own fn1 END re-writes at map4_s01_2.c:1071.
 *
 * Refusals (each the engine's own impossibility): no compiled entry /
 * no eventArms row with the eventParam = the row arms no fn of THIS
 * driver (the overlay mismatch class); a walk still mid-flight
 * (p->ended == 0) = the engine's Event_Update never runs outside
 * SysState_Gameplay (game_sys_states.c:197 — the map event walk fires
 * only between cutscenes, never inside one). Returns 1 = armed. */
int sh1_dms_esplit_arm(Sh1DmsPlayer *p, int eventParam,
                       const char *eventFunc) {
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd || !cd->nEventArms) {
        LOG_INFO("[cutscene] the E-SPLIT arm refused: no compiled "
               "eventArm row for the active driver (%s) — the fired "
               "event arms no fn of this driver\n",
               cd ? cd->name : "-");
        return 0;
    }
    const Sh1SemCEventArm *arm = NULL;
    for (int i = 0; i < cd->nEventArms; i++)
        if (cd->eventArms[i].eventParam == eventParam) {
            arm = &cd->eventArms[i];
            break;
        }
    if (!arm) {
        LOG_INFO("[cutscene] the E-SPLIT arm refused: eventParam %d "
               "matches no eventArm row of %s (the overlay's own "
               "g_MapEventFuncs index space)\n", eventParam, cd->name);
        return 0;
    }
    if (!p->ended) {
        LOG_INFO("[cutscene] the E-SPLIT arm refused: the walk is "
               "mid-flight (fn group %d) — the engine's Event_Update "
               "runs only in SysState_Gameplay (game_sys_states.c:197); "
               "the row re-fires after the fn's own END\n",
               p->semFnIdx);
        return 0;
    }
    /* THE RE-ARM — the sequential hand-off's own law (sh1_dms_sem_walk's
     * fn-group concat block) + the ended clear */
    p->ended = 0;
    p->semFnIdx = arm->fnGroup;
    p->semStep = 0;
    memset(p->semEntered, 0, sizeof(p->semEntered));
    memset(p->semS2AGateFired, 0, sizeof(p->semS2AGateFired));
    p->semMsgIdx = -1;
    p->semAudioIdx = 0;
    p->semWaitAcc = p->semFadeAcc = p->semCrossAcc = 0.0;
    p->semHoldAcc = 0.0;
    /* the ARM-TIME completeFlag law (game_sys_states.c:805-810): the
     * EventCallback state writes the row's completeFlag when the row
     * carries transition flags — the arm itself is a completed event
     * for the flags-carrying rows */
    int wroteFlag = 0;
    if (arm->transitionFlags != 0 && arm->completeFlagIdx > 0) {
        sh1x_event_flag_set(arm->completeFlagIdx);
        wroteFlag = 1;
    }
    LOG_INFO("[cutscene] the E-SPLIT ARM: the map event fired -> fn "
           "group %d (eventParam %d%s%s) — the walk re-arms at step 0 "
           "(the engine's own state transition: Event_Update's fire -> "
           "SysState_EventCallback -> the fn's case 0; events_main.c:14-"
           "213 + game_sys_states.c:805-813)%s\n",
           arm->fnGroup, eventParam, eventFunc && eventFunc[0] ? ", " : "",
           eventFunc && eventFunc[0] ? eventFunc : "",
           wroteFlag ? "; the transitionFlags law wrote the row's "
           "completeFlag at the arm (game_sys_states.c:807-810)" : "");
    if (getenv("FOGPOC_CUTTRACE"))
        fprintf(stderr, "[cuttrace] the E-SPLIT arm: fn group %d "
                "(eventParam %d) — the walk re-arms at step 0\n",
                arm->fnGroup, eventParam);
    return 1;
}

/* ---- W135-A1: THE PRE-SWITCH SKIP GATE ----------------------------------
 * The engine's own block order — the driver's first statement, BEFORE
 * the switch, EVERY tick (map7_s01_2.c:223-227; map0_s00_2.c:95-102):
 *   if (Pad_ButtonClickedBind(skip) && steps[0] >= A && steps[0] <= B)
 *       SysWork_StateStepSet(0, N);         (or SysWork_StateStepReset())
 * The walk consumes it at the TOP of sh1_dms_sem_walk — BEFORE the
 * terminal check (the switch's default clause) and BEFORE the step
 * dispatch: the re-pointed step's case body runs in the SAME tick
 * (the switch reads sysStateSteps[0] AFTER the write — the engine
 * never re-enters the pre-switch block within one tick).
 * THE CLICK SOURCE — the engine's Pad_ButtonClickedBind(skip) =
 * Pad_ButtonClicked(Pad_BindingGet(skip)) (joy.h:195-196): the
 * controller-0 CLICKED (edge, debounced) button flags against the
 * skip binding — ControllerFlag_Start in all three default controller
 * configs (settings_reset.c:46/:62/:78 — the START button). The port
 * takes the click from (a) the platform key handler's
 * sh1_dms_skip_click() (sh1_main.c's K_ENTER branch — the START
 * button's keyboard twin, armed cutscene + browser closed) and (b)
 * THE HARNESS SEAM: FOGPOC_CUTSKIP=<step>[,step..] synthesizes the
 * click on the tick the walk's step == <step> (TESTS ONLY — the
 * headless battery has no controller; the windowed mode uses the real
 * key). The latch is ONE-SHOT: a click is one tick's gate evaluation,
 * exactly the engine's debounced clicked flag. */
static int s_semSkipEnvSteps[8];
static int s_semSkipEnvN = -1;   /* -1 = unparsed, 0 = unset */
static unsigned char s_semSkipEnvFired[8];  /* one-shot per listed step */

static void sem_skip_env_parse(void) {
    if (s_semSkipEnvN >= 0) return;
    s_semSkipEnvN = 0;
    const char *e = getenv("FOGPOC_CUTSKIP");
    if (!e || !e[0]) return;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", e);
    for (char *tok = strtok(buf, ","); tok && s_semSkipEnvN < 8;
         tok = strtok(NULL, ","))
        s_semSkipEnvSteps[s_semSkipEnvN++] = atoi(tok);
}

/* the click latch setter — the platform key handler's seam (the START
 * bind; the walk consumes it on its next tick) */
void sh1_dms_skip_click(void) {
    g_cutPlayer.semSkipClick = 1;
}

/* this tick's click: the platform latch OR the FOGPOC_CUTSKIP step hit
 * (the harness seam — one synthesis per listed step); the caller passes
 * the ENGINE-STEP the check sees (the semantics walk's semStep; the OPEN
 * sub-machine's effective state below) */
static int sem_skip_clicked_at(Sh1DmsPlayer *p, int step) {
    sem_skip_env_parse();
    if (s_semSkipEnvN > 0) {
        for (int i = 0; i < s_semSkipEnvN; i++)
            if (s_semSkipEnvSteps[i] == step) {
                /* ONE-SHOT per listed step — the engine's Pad click is
                 * a debounced EDGE (one tick, one gate evaluation; a
                 * held button never re-fires Pad_ButtonClicked). The
                 * seam synthesizes the edge exactly once per step so a
                 * step that survives the gate's window (the OPEN
                 * effective-state mapping holds one est for many ticks)
                 * fires ONE skip, not one per tick. */
                if (s_semSkipEnvFired[i]) return 0;
                s_semSkipEnvFired[i] = 1;
                LOG_INFO("[cutscene] the SKIP click (the FOGPOC_CUTSKIP "
                       "harness seam — the step-%d synthesis; the "
                       "engine's own Pad_ButtonClickedBind(skip), the "
                       "START bind)\n", step);
                return 1;
            }
        return 0;           /* the seam replaces the key when set */
    }
    if (p->semSkipClick) {
        p->semSkipClick = 0;    /* consumed: one tick, one evaluation */
        return 1;
    }
    return 0;
}

static int sem_skip_clicked(Sh1DmsPlayer *p) {
    return sem_skip_clicked_at(p, p->semStep);
}

/* the gate itself — returns 1 when a gate fired (the step re-pointed;
 * the caller's dispatch continues INTO the target's case this tick) */
static int sem_skip_gate(Sh1DmsPlayer *p) {
    if (p->semSkipGatesN <= 0) return 0;
    if (!sem_skip_clicked(p)) return 0;
    int step = p->semStep;
    for (int i = 0; i < p->semSkipGatesN; i++) {
        const Sh1DmsSemSkipGate *g = &p->semSkipGates[i];
        if (g->fnGroup != p->semFnIdx) continue;
        /* the verbatim window: (step > lo if strict else >= lo) &&
         * (step < hi if strict else <= hi) && step != exclA/B */
        if (g->loStrict ? step <= g->stepLo : step < g->stepLo) continue;
        if (g->hiStrict ? step >= g->stepHi : step > g->stepHi) continue;
        if (g->exclA >= 0 && step == g->exclA) continue;
        if (g->exclB >= 0 && step == g->exclB) continue;
        /* the fire: the skip bool latches (OPEN's default-clause
         * steering — map0_s00_2.c:100/:199-215) */
        p->semSkipUsed = 1;
        if (g->kind == 1 || g->target < 0) {
            /* SysWork_StateStepReset() -> steps[0] = NO_VALUE ->
             * the DEFAULT clause (game.h:506-514) — the walk's own
             * terminal check dispatches it THIS tick */
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: the SKIP gate -> SysWork_"
                   "StateStepReset() (the NO_VALUE default-clause "
                   "sentinel — the same-tick END)\n", step);
            p->semStep = -1;
        } else {
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: the SKIP gate -> StateStepSet(0, "
                   "%d)%s — the pre-switch jump (the target case runs "
                   "THIS tick)\n", step, g->target,
                   g->kind == 2 ? " (the raw sysStateSteps[0] = N form)"
                   : "");
            p->semStep = g->target;
        }
        if (g->xaStop) {
            /* the SD_Call(19)/SD_Call(0x13) side — the dialogue XA
             * stops at the gate (SQSU map4_s01_2.c:1148; HIDDEN1
             * map7_s02_2.c:1801-1804) */
            sh1_audio_dialogue_xa_stop();
            if (sh1_dms_step_trace()) printf("[cutscene] step %d: the SKIP gate's SD_Call(19) — "
                   "the dialogue XA stopped\n", step);
        }
        /* SysWork_StateStepSet zeroes sysStateStepData[0]/[1] +
         * sysStateSteps[1]/[2] (game.h:476-503) — the per-gate
         * accumulators reset with the re-point. W217-C1: the RAW form
         * (kind 2 — SQSU's `g_SysWork.sysStateSteps[0] = EventState_
         * Skip`, map4_s01_2.c:1150-1152, the corpus's only kind-2
         * gate) zeroes NOTHING — the fade sub-machine's leg
         * (sysStateSteps[2]) and the wait accumulator survive into
         * the target case. Observable: a skip during SQSU case 12's
         * in-flight 1.0 s fade-Auto (:1243) leaves steps[2] == 1
         * (Wait), so case 14's Auto (EventState_Skip, :1251-1253)
         * takes the Wait leg — it POLLS Screen_IsFadeFinished()
         * (events_util.c:226/:280-291) and the mid-run fade runs out;
         * the old reset re-armed the fire block, re-dispatching a
         * Q12(0)-timestep fade from progress 0 (the fallback-rate
         * restart). Keeping semFadeAcc == -1 (fired) makes the case-14
         * entry take the (d) completion poll (the port's leg-1 model);
         * a skip during cases 2-11 (nothing fired, acc == 0) still
         * fires — the engine's steps[2] == 0 Start leg. The wait/hold
         * accs ride the same law (sysStateSteps[1]/sysStateStepData
         * [1] survive the raw write; SQSU 14 carries no wait/hold
         * rows — inert here, the general law held). */
        if (g->kind != 2) {
            p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
        }
        return 1;
    }
    return 0;
}

static void sh1_dms_sem_walk(Sh1DmsPlayer *p, double dt) {
    int guard = 0;
    /* W134-W2b: the fx family runs on the game clock (the walk's own
     * tick — func_800E9874's frame law); the render bridge consumes
     * the stored dt */
    sh1_lightning_set_dt(dt);
    sh1_audio_dialogue_xa_clock(dt);
    /* W143 (the owner's LAST5 report — "starts ok, then the voicelines
     * skip and the app crashes"): THE STAND-DOWN. The engine's own exit
     * law — the ending fn's `default:` body runs SysWork_StateSetNext(
     * SysState_Gameplay) ONCE (map7_s01_2.c:380-387, the NURSE1 class),
     * and the SysWork state hand-back means the map event machine NEVER
     * TICKS AGAIN. The walk used to keep re-entering every tick after
     * sem_end: the terminal branch re-fired sem_default_sfx_rows' SD_
     * Call(19) (the dialogue XA stop) EVERY TICK, the steptrace/fx
     * clocks kept churning, and the live app burned a whole walk pass
     * per frame forever after every cutscene's end — the "freeze for
     * long periods" family. The K_R restart (cutscene_rewind ->
     * sh1_dms_player_init) and the scrub-back (timer < end clears
     * ended) both re-arm the walk through the SAME flag, so a replay
     * re-enters exactly as before. */
    if (p->ended) return;
    /* W197-1: the split-second-half boot's audio-cursor seed — ONCE per
     * player init (the latch lives HERE, not in sh1_dms_sem_reset: the
     * E-SPLIT re-arm and the scrub-back keep their own cursor laws).
     * Runs before any step dispatch, so the seed is in place before the
     * walk's first fire. */
    if (!p->semAudioSeedDone) {
        p->semAudioSeedDone = 1;
        sem_boot_audio_seed(p);
    }
    /* W215 (glassvis): the glass hold arm — ONE pass per arm (the latch
     * re-arms at every sh1_dms_sem_reset), run before any step dispatch
     * so the module's stand-in stands down before its first sync of
     * every tick path (the walk precedes the family sync per tick) */
    if (!p->semGlassHoldArmed) {
        p->semGlassHoldArmed = 1;
        sem_glass_hold_arm(p);
    }
    /* W187: THE SPAWN-PENDING PASS — every kind-0 row's chara starts
     * despawned: the engine's NPC slot is Chara_None until the driver's
     * own Chara_Spawn writes it (spawn.c:95 — Game_NpcUpdate skips the
     * slot, npc_main.c:256-260, and WorldGfx_CharaDraw never sees it,
     * npc_main.c:362-364). The port's boot stages those charas as LIVE
     * instances (the W97 roster + W130 load-row staging), so without
     * this pass an enemy the engine only shows from its spawn step
     * rendered from frame 0 (AMUSE1's Parasite ~4.6 s early, OPEN's
     * exit-only Cheryl, PARK's end-of-event MonsterCybil). The row's
     * own fire (sh1_anm_chara_slot_spawn — the W170 despawn-undo)
     * makes the instance live, at the engine's exact step. Runs ONCE
     * per arm: the flag is set at every sh1_dms_sem_reset (the boot's
     * attach AND every runtime re-arm), and the boot's instances exist
     * by the first walk tick. The rosterShared union rows are the OTHER
     * window's own (W164-A) — never a pending gate. */
    if (p->semSpawnPending) {
        p->semSpawnPending = 0;
        for (int i = 0; i < p->semSpawnsN; i++)
            if (p->semSpawns[i].kind == 0 &&
                !p->semSpawns[i].rosterShared)
                sh1_anm_chara_spawn_pending(p->semSpawns[i].chara);
    }
    /* W227: THE GENERALIZED BOOT-VISIBILITY PASS — the engine's whole
     * absent-until-slotted law (see sh1_anm.c's
     * sh1_anm_chara_spawn_pending_boot block note): every staged
     * non-player instance starts despawned; the spawn rows' own fires
     * (the W170 slot_spawn despawn-undo at the row's exact step) make
     * the keep-set charas live, and the no-row class (the
     * roster/modelLoad-only charas — LAST5's EndingCybil, the
     * never-slotted class) stays off end-to-end, exactly like the
     * PS1's Chara_None slots. ONCE per player init — the segment
     * hand-offs re-arm semSpawnPending (per-segment re-despawns would
     * kill a chara an earlier segment spawned that the engine keeps
     * alive across the fn boundary until its own despawn row). */
    if (!p->semVisBootDone) {
        p->semVisBootDone = 1;
        sem_spawn_pending_boot_pass(p);
    }
    while (guard++ < 64) {
        /* W152: any gate's advance fired THIS iteration — the tick
         * bottom's falls law decides whether the loop continues (the
         * case falls through) or returns (the case breaks) */
        int advanced = 0;
        sem_leave_step(p);   /* W137: the last case's own tail */
        /* W135-A1: THE PRE-SWITCH SKIP GATE — the engine's own block
         * order: BEFORE the switch, every tick (map7_s01_2.c:223-227
         * precedes the switch). The port's fall-through model (the
         * documented D-12 divergence: the guard loop re-enters within
         * one walk call) makes each loop ITERATION a virtual tick top —
         * the check runs per iteration, BEFORE the step dispatch: the
         * re-pointed step's case body runs THIS iteration (the engine's
         * switch reads sysStateSteps[0] AFTER the pre-switch write;
         * the RESET form's NO_VALUE walks into the terminal/default
         * check below in the same iteration). The click latch is
         * one-shot (one click = one gate evaluation — the engine's
         * debounced Pad clicked flag). */
        sem_skip_gate(p);
        int step = p->semStep;
        /* W148: set on the tick this step's fade row FIRES (the entry
         * block / the post-wait fire below) — the completion poll skips
         * that tick (Auto's sub-machine leg 0 runs the dispatch, leg 1
         * polls on the NEXT tick). */
        int fadeFiredNow = 0;
        if (sh1_dms_split_follow(p, step))
            continue;
        /* W136-T2 (CUTSCENE_LOADER_DESIGN.md §6 item 8 — THE PER-TICK
         * MESSAGE-BODY CONCURRENCY): a driver step's case body runs its
         * MESSAGE DISPLAY and its TIMER ADVANCE and its WAIT in the SAME
         * tick (the engine's own form — NURSE1 case 4, map7_s01_2.c:273-
         * 277: Event_DisplayMapMsgWithAudio(17,...) + Event_CutsceneTimer-
         * Advance(&g_Cutscene_Timer, Q12(10), Q12(0), Q12(20), true,
         * false) + Event_WaitTimer(Q12(0.8f), false) in ONE body) and the
         * body RE-RUNS every tick while a gate blocks it (the re-run law).
         * The message is GLOBAL state (g_SysWork.isMsgStringSet +
         * map_msg.c's statics — cleared ONLY at the FINISH, map_msg.c:
         * 308) and it ticks EXACTLY ONCE per game tick (only a case that
         * calls Gfx_MapMsg_Draw ticks it — a step between two msg-carrying
         * cases leaves the display FROZEN mid-roll, the activeMapMsgIdx
         * carry at map_msg.c:74-77). A gate's SysWork_StateStepIncrement
         * (events_util.c:571-573 / :88-95 / Event_CutsceneTimerAdvance.h:
         * 38-41) NEVER ends the case body — the body's later calls still
         * run that tick and the case's own `break` ends it: the NEXT case
         * body runs NEXT tick. The walk captures the message-liveness at
         * the dispatch top; while a message is live, every FIRING gate
         * below ends the tick at the case's break (the loop-bottom
         * return — NO in-tick re-dispatch: a re-dispatch into a
         * msg-carrying step would tick the message a SECOND time in the
         * same game tick and double-advance the timer). With NO message
         * live, the legacy W122 fast-forward (the documented in-tick
         * re-dispatch — the A1 §6 D-12 class, outside this item's scope)
         * stands for the msg-free drivers. */
        const int msgLive = (p->msg.active != 0);
        /* W134-W2b: the storyboard's IN-STEP timer checkpoints — the
         * engine's case-22 sub-branches (func_800E4714, map7_s03_3.c:
         * 6017-6039: t > 230 -> func_800E1788(2); t > 285 -> (3))
         * fire INSIDE the step as the timer crosses — a step-entry
         * hook cannot express them */
        if (!strcmp(p->semSegDms, "LAST12") && p->semFnIdx == 1 &&
                step == 22) {
            /* W217-C2: the engine's case-22 tests read the timer AFTER
             * this tick's advance (map7_s03_3.c:6015 the advance FIRST,
             * then the :6017 > 230 / :6032 > 285 tests) — this block
             * sits above the walk's (b) advance, so read the
             * post-advance preview (the same law as the msg guard
             * below). Pre-W217 the 285 crossing armed lightning state
             * 3 one tick late (the 230 crossing coincides: case 20's
             * cap 231 floors to 232 on both sides the same tick). */
            double t = (double)sem_timer_after_advance(p, step, dt)
                       / 4096.0;
            /* W234: THE D_800F481B ONE-SHOT LADDER, VERBATIM
             * (map7_s03_3.c:6017-6039; the reset at the master's case-0
             * init :5296 = the sh1_dms_player_init twin, p->semD800F481B).
             * The engine's case-22 sub-branches are NOT bare per-tick
             * rows: the t>230 crossing fires the Alessa Clear (:6020,
             * Model_AnimFlagsClear(&NPC_CHARA(2).model, 2)) + the
             * func_800E1788(2) re-arm (:6022) ONCE (0 -> 1), the pure
             * counter bump at t>260 (:6027-6030, 1 -> 2) arms the t>285
             * func_800E1788(3) fire (:6034-6037, 2 -> 3).  Pre-W234 the
             * port re-fired the Clear row + state 2 every tick of the
             * ~5.5 s step-22 dwell and state 3 every tick past 285
             * (the W227 VIS report's remainder: ~165 re-fires,
             * idempotent while the lightning machine holds its state —
             * but a re-arm of a state the #1299 storm rows had already
             * progressed past is engine-impossible; with the storm
             * landed the latch is LOAD-BEARING).  The engine's three
             * sequential ifs collapse to this else-ladder (the
             * pre-existing W217-C2 form — the 10 DMS-frames/s grid
             * advances ~0.33/tick and cannot jump a rung, so the fire
             * set is identical).  The animFlags row's own fire is
             * suppressed at sem_animflag_fire once the latch stands. */
            if (t > 285.0) {
                if (p->semD800F481B == 2) {
                    sh1_lightning_state_set(3);
                    p->semD800F481B = 3;
                    if (getenv("FOGPOC_CUTTRACE"))
                        fprintf(stderr, "[cuttrace] step 22 lightning state 3 "
                                "(t=%.2f, post-advance)\n", t);
                }
            } else if (t > 260.0) {
                if (p->semD800F481B == 1)
                    p->semD800F481B = 2;   /* :6027-6030 — the pure bump */
            } else if (t > 230.0) {
                if (p->semD800F481B == 0) {
                    const char *alessa = sem_animflag_target(p, 2);
                    if (alessa)
                        sh1_anm_npc_set_visible(alessa, 0);
                    sh1_lightning_state_set(2);
                    p->semD800F481B = 1;
                    if (getenv("FOGPOC_CUTTRACE")) {
                        fprintf(stderr, "[cuttrace] step 22 lightning state 2 "
                                "(t=%.2f, post-advance)\n", t);
                        fprintf(stderr, "[cuttrace] step 22: NPC2 Model_"
                                "AnimFlagsClear(%s, AnimFlag_Visible) — "
                                "the D_800F481B one-shot (:6020, fired "
                                "once)\n",
                                alessa ? alessa : "(no target)");
                    }
                }
            }
        }
        {
            static int s_stepTraceOn = -1;
            if (s_stepTraceOn < 0)
                s_stepTraceOn = getenv("FOGPOC_STEPTRACE") ? 1 : 0;
            if (s_stepTraceOn)
                /* W128-C: `step=` is the FIRST field — the E2E gates'
                 * regex (\[steptrace\] step=(\d+), cutscene_clock_gate.py
                 * :805/:852 + cutscene_dialogue_test.py:142) parses it
                 * straight off the tag; the fn-group index rides second
                 * (the W127/F3 field, kept for the multi-fn hand-off
                 * traces). */
                fprintf(stderr, "[steptrace] step=%d fn=%d timer=%0.2f "
                        "msgIdx=%d audioIdx=%d\n", step, p->semFnIdx,
                        (double)p->timerQ12 / 4096.0, p->semMsgIdx,
                        p->semAudioIdx);
        }
        /* the terminal forms: the stepReset marker (SysWork_StateStep-
         * Reset -> NO_VALUE -> default, game.h:506-514) or the walk
         * past the CURRENT fn group's last known step (the honest
         * bound — THE DEFAULT CLAUSE, the walk's END marker: the engine
         * runs the TRAILING states to it and the END fires THERE, never
         * at the last timer cap — A1 §6 D-5; the legacy non-semantics
         * walk keeps its own cap law below, sh1_dms.c's `ended` latch
         * note).
         * W189: THE CAP-GATED RESET IS EXCLUDED — HALLWAY case 10's
         * SysWork_StateStepReset() sits INSIDE the timer_C6 cap test
         * (map7_s02_2.c:2194-2204): the case body RAMPs both ghosts'
         * timer_C6 at 0.25/s and only the cap crossing (raw > Q12(1.0))
         * runs the reset (-> NO_VALUE -> default). The naive form ended
         * the cutscene on step 10's FIRST tick — the ~120-tick fade
         * never ran, both ghosts SNAPPED to their final pose. The gated
         * row lets the step dispatch its body every tick; the W169
         * cap-crossing path in the timer_C6 block (firesStepReset)
         * sets semStep = -1 when the RAW value crosses — the END fires
         * the NEXT tick, exactly the engine's own order (the reset runs
         * INSIDE the case body, the switch re-dispatches on the next
         * tick).
         * W134-W2a/1: under THE CHAIN, the segment's fn-group END hands
         * to the NEXT SEGMENT (the master's D_800F4805++ boot chain — the
         * compiled segment order: LAST12 fg1 -> LAST5 fg0 -> LAST5 fg1);
         * the LAST segment's END fires the MASTER's DEFAULT rows (the
         * chain's state -1 one-shots: the timer = NO_VALUE sentinel + the
         * machine's = 0 reset) THEN the cutscene END — the A6 §6.3 root
         * cause 1 chain, walked end to end.
         * W134-W2a/3: THE DISPATCH FIELD — a fn group whose compiled
         * dispatch class is "event" (the g_MapEventFuncs row — A1 §6
         * D-2a: PARK's 4 fns are 4 SEPARATE map events, each its own
         * trigger/complete flag pair; the engine NEVER auto-follows one
         * with the next) is NOT concatenated: the walk runs fn group 0
         * only and ENDS with the loud print. "sequential" groups (the
         * master's called sub-drivers) chain as today (W127/F3: the timer
         * + the slot table carry over, the entered latch + the audioIdx
         * reset; the LAST group's END = the cutscene END). */
        if (step < 0 ||
            step > (p->semFnIdx < SH1_DMS_SEM_FNS ?
                    p->semMaxStep[p->semFnIdx] : 0) ||
            (sem_step_in(p, p->semStepReset, p->semStepResetN, step) &&
             !sem_step_gated(p, p->semStepReset, p->semStepResetN, step) &&
             !sem_exit_call(p, step, 2, 0, ""))) {   /* W137: UFO5 case 11
                                 * resets when its wait ends, not before */
            if (p->semChain) {
                /* the chain segment hand-off: the sub-driver's own
                 * default-clause machineSet ("++" — the D_800F4805 bump)
                 * fires first, then the next segment's rows. W136-T4: the
                 * embed's own machine rows serve FIRST (the GLB-alone
                 * law); under the chain the compiled loader's reset has
                 * freed them, so the compiled route stands */
                if (p->semMachinesN > 0) {
                    for (int i = 0; i < p->semMachinesN; i++)
                        if (p->semMachines[i].fnGroup == p->semFnIdx &&
                            p->semMachines[i].step == -1)
                            LOG_INFO("[cutscene] fn group %d END: D_800F4805"
                                   "++ (the sub-driver's default bump — "
                                   "the master advances to state %d)\n",
                                   p->semFnIdx, p->semSeg + 2);
                } else {
                    const Sh1SemCDriver *cd = sem_cdrv(p);
                    for (int i = 0; cd && i < cd->nMachines; i++)
                        if (cd->machines[i].fnGroup == p->semFnIdx &&
                            cd->machines[i].step == -1)
                            LOG_INFO("[cutscene] fn group %d END: D_800F4805"
                                   "++ (the sub-driver's default bump — "
                                   "the master advances to state %d)\n",
                                   p->semFnIdx, p->semSeg + 2);
                }
                /* W135-A7 (PR #580): the sub-driver's default-clause SD_Call rows */
                sem_default_sfx_rows(p);
                /* W207 (ENDSNOW): the sub-driver's default-clause weather
                 * rows (RSU's terminal instant-rain pair) */
                sem_weather_default_rows(p);
                /* W203: the sub-driver's own `default:` HIDE rows —
                 * func_800E9490 fires in the sub-fn's default body
                 * BEFORE the master advances (LAST5 fn0's Dahlia hide
                 * at map7_s03_3.c:7066 — she is gone before the farewell
                 * segment arms; the engine's own `D_800F4805++;
                 * func_800E9490(...)` order this placement mirrors) */
                sem_default_spawns2_rows(p);
                /* W195/W197 (RC-2): the sub-driver's own default-clause
                 * FADE rows fire at the segment boundary too — the engine
                 * runs the sub-fn's REAL switch default before the master
                 * advances (UFO5 fn0's else-branch retract,
                 * map6_s02_2.c:561: EventFlag_469 FALSE is the headless
                 * flags-FALSE default, the W155 guard law). No generic
                 * fallback at the boundary: a segment with no -1 fade
                 * row runs no fade code in the engine. The LAST segment
                 * does NOT fire here — its own default rows ride sem_end
                 * below (the master's restore stack + the cutscene END),
                 * exactly like sem_default_sfx_rows' single fire. */
                int nSegsSel = 0;
                sem_chain_segs(p->semChain, &nSegsSel);
                if (p->semSeg + 1 < nSegsSel)
                    sem_default_fade_rows(p);
                /* W212 (ARROWS-B2): the law-2 master-default controller-
                 * arm rows fire at the SEGMENT BOUNDARY too — the engine
                 * runs the sub-fn's default (its D_800F4805++ bumps the
                 * master to a label-miss state, e.g. the no-vial case-3
                 * walk's state 4) and the MASTER's own default fires the
                 * NEXT TICK: the poison leg's func_800DFB74(&NPC_CHARA(4))
                 * (map7_s03_3.c:5505, the MonsterIncubator control 2)
                 * lands BETWEEN the LAST5 primary (fg0, the 0..68
                 * timeline) and the continuation (fg1, 69..301 — a later
                 * map event, func_800E3D18 case 1). The row rides the
                 * ENDING segment's fn group (the extractor's false-leg
                 * fold); the LAST segment's rows stay with the sem_end
                 * fold below (the vial leg's single-fn LAST3 walk — its
                 * walk END *is* its primary's default). */
                if (p->semSeg + 1 < nSegsSel) {
                    const Sh1SemCDriver *cdb = sem_cdrv(p);
                    for (int i = 0; cdb && i < cdb->nCharaArms; i++) {
                        const Sh1SemCCharaArm *r = &cdb->charaArms[i];
                        if (r->fnGroup != p->semFnIdx || r->step != -1)
                            continue;
                        sem_charaarm_fire(p, -1, r);
                    }
                }
                /* W234 (the W226 call-site restore): THE MASTER'S OWN
                 * DEFAULT-CLAUSE FADES fire at the CHAIN-SEGMENT hand-off
                 * too — the fn's own `default:` bumps D_800F4805 (fn0's
                 * `D_800F4805++` at map7_s03_3.c:7066) onto the MASTER's
                 * state (3->4), whose switch has NO case 4 (map7_s03_3.c:
                 * 5268) — the tick falls straight into the MASTER's own
                 * `default:` clause, whose :5510 Event_ScreenFadeCmd(
                 * ScreenFadeCmd_Start, false, 0, Q12(0.0f), false) is the
                 * BLACK FADE-IN that clears the ending fn's own fade-OUT
                 * (its case-7 Auto, :7059) before the next segment arms
                 * (the LAST5 fg0->fg1 boundary — the measured ~38 s
                 * black over the god-birth storm this restores). The
                 * call sat ONLY on the NON-chain fn-group concat path
                 * (the fn-group hand-off at the sem_chain_default_fades
                 * call site below, :12655-class) — dead code under
                 * LAST5's chain walk (the fg0->fg1 boundary routes
                 * through THIS hand-off), so the fade-IN never fired.
                 * sem_chain_default_fades' OWN master-state gate (the
                 * current fn is a chain seg AND the next fn group is
                 * the FOLLOWING seg of the SAME driver) restricts the
                 * fire to exactly this boundary class: the LAST segment
                 * (at+1 >= nSegs) and the LAST12 fn1->fn0 master-case
                 * hops (no master default between) never fire it. */
                sem_chain_default_fades(p);
                p->semSeg++;
                if (p->semSeg < nSegsSel) {
                    const Sh1SemCChainSeg *seg =
                        &sem_chain_segs(p->semChain, &nSegsSel)[p->semSeg];
                    const Sh1SemCDriver *segd = sh1_dms_semc_find(seg->dms);
                    if (segd) {
                        const Sh1SemCChain *ch = p->semChain;
                        int segNo = p->semSeg;
                        sh1_dms_sem_load_compiled(p, segd);
                        p->semChain = ch;  /* the reset clears it */
                        p->semSeg = segNo;
                        p->semSegDrv = segd;
                        /* W134-W2b: the ACTIVE segment's DMS base follows
                         * the hand-off (the lightning hooks + the
                         * steptrace read it — only the container re-arm
                         * updated it before, leaving the post-swap
                         * segments on the stale name) */
                        snprintf(p->semSegDms, sizeof(p->semSegDms),
                                 "%s", seg->dms);
                        p->semFnIdx = seg->fnGroup;
                        p->semStep = 0;
                        p->semMsgIdx = -1;
                        p->semAudioIdx = 0;
                        memset(p->semEntered, 0, sizeof(p->semEntered));
    memset(p->semS2AGateFired, 0, sizeof(p->semS2AGateFired));
                        p->semWaitAcc = p->semFadeAcc = p->semCrossAcc = 0.0;
                        p->semHoldAcc = 0.0;
                        /* W207 (the spawnmap/twin salvage): NO intermediate-
                         * master-state window here. The WIP this branch
                         * salvaged fired the master's case-5..8 rows (the
                         * NPC all-despawn :5381-5384, the vial BOS / no-vial
                         * MAR staging spawns :5415/:5453, the boss timers
                         * :5429/:5467, THE TWIN SWAP :5454) at this
                         * hand-off on the theory that the engine "walks its
                         * master states 4..8" between func_800E70F0's
                         * default (fn0's `D_800F4805++` at map7_s03_3.c:
                         * 7064) and the flag-577 follow-on event (the
                         * god-birth gate at :8215) — THE THEORY IS
                         * FALSE: func_800E3390's switch (map7_s03_3.c:5268)
                         * has NO case 4, so the state-4 tick falls straight
                         * into the DEFAULT clause (:5493 — the event END:
                         * unfreeze, SysState_Gameplay, the no-vial
                         * func_800E9498() at :5504 + func_800DFB74 :5505,
                         * EventFlag_577 :5508, D_800F4805 = 0 :5520). The
                         * only route to the case-5..8 bodies is the PAD-SKIP
                         * guard (:5260-5266, D_800F4805 = 5 from states
                         * 1..3), which the headless replay never takes. The
                         * case-5..8 chain rows therefore stay DEAD DATA
                         * (exactly their state on main) — the fight the
                         * :5504/:5505 pair stages is gameplay, outside the
                         * walk's scope, and the MAR SetState rows that DO
                         * follow (func_800E7380's :7099) consult the twin
                         * AFTER the engine's own func_800E94AC restore at
                         * :7096 (the embed row below fires it in the
                         * engine's source order). */
                        continue;
                    }
                    LOG_WARN("[cutscene] the chain's segment %s has "
                            "no compiled entry — the chain ends here (the "
                            "loud reject)\n", seg->dms);
                }
                /* the LAST segment's END: the master's DEFAULT rows (the
                 * state -1 one-shots — the restore) then the cutscene END.
                 * W207 (the spawnmap/twin salvage): the guard classes ride
                 * sem_guard_pass (the same law the boot uses) — the no-vial
                 * default's guarded -1 rows fire too (the func_800E9498
                 * re-arm at map7_s03_3.c:5504 — the engine's own
                 * default-clause no-vial else, the clause the state-4 tick
                 * reaches after fn0's `D_800F4805++`; the walk's END
                 * placement is the chain's existing default-row model —
                 * corpus-neutral: nothing consumes the twin past the walk,
                 * the engine's fight runs under SysState_Gameplay). */
                for (int i = 0; i < p->semChain->nRows; i++) {
                    const Sh1SemCChainRow *r = &p->semChain->rows[i];
                    if (r->step == -1 && sem_guard_pass(r->guard))
                        sem_chain_row_fire(p, r);
                }
                sem_end(p);
                return;
            }
            /* W135-A4: THE CONTAINER-SWAP HAND-OFF (A1 §6 D-1) — before
             * the END forms: the walk's current entry carries a mid-walk
             * dmsLoads row whose file has its own compiled entry with rows
             * starting PAST the row's step (the AMUSE2 case-43 AMUSE2B
             * swap — the engine's ONE fn func_800E3EF4 walking 0-66 over
             * the swapped FS_BUFFER_14, map6_s04_2.c:3018). The walk
             * continues into the successor's rows; only when no successor
             * qualifies does the END fire. */
            if (sh1_dms_swap_handoff(p, step))
                continue;
            /* W135-A7: the default-clause SD_Call rows — every path out
             * of this terminal (the disp==1 END, the fn-group concat
             * hand-off, the final END) is the engine's `default:` clause
             * of the ending fn; the swap hand-off above is NOT (the
             * ONE-fn continuation has no default between its segments) */
            sem_default_sfx_rows(p);
            /* W207 (ENDSNOW): the default-clause weather rows — RSU's
             * terminal instant-rain pair (map6_s00.c:303-304), the same
             * -1 sentinel class as the sfx rows above */
            sem_weather_default_rows(p);
            /* W134-W2a/3: the event-dispatched groups are NOT
             * concatenated — the loud print + the END here.
             * W195R: the check keys on the walk's OWN per-group
             * dispatch class (semFnDisp — the compiled loader copies
             * k_semCDrivers' disp[], the embed loader reads the embed
             * fnGroups' "dispatch" field; an OLD embed without the
             * field stays 0 = sequential, the pre-W195 behavior) so
             * BOTH arm paths carry the law. disp 2 = THE EVENT-CHAIN
             * CLASS: the chainLink's hand-off rides the MAP_EVENTS
             * Tick scan GATED ON ITS SAVEGAME FLAG (UFO5's
             * EventFlag_469 — set at map6_s02_2.c:415-421 only under
             * the four UFO-sighting flags 456-459; MAP_EVENTS[10]
             * requiredFlag 469, map_events.c:93-101 -> func_800D0500,
             * whose :954 EventFlag_588 -> MAP_EVENTS[8] ->
             * func_800D32D0). The headless replay holds every savegame
             * flag FALSE (the W127 standing law — the same law that
             * keeps the case-10 10->12 jump guard-6 dead and walks the
             * engine's own else branch 10 -> 11, map6_s02_2.c:512-519),
             * so the chain hand-off NEVER fires and the walk ends at
             * THIS group's own default clause — the engine's own
             * measured reference (driver_cadence.json UFO5.0: 624
             * ticks, steps {2..11, -1} — no 12/13). The flag-TRUE
             * branch stays reachable: the gate reads the NEXT group's
             * eventArms requiredFlag through the in-session event-flag
             * state (the same law the worldobj scanner enforces at
             * events_main.c:80-83 — a set flag walks the concat
             * hand-off below, exactly the engine's Tick re-arm), and
             * the FOGPOC_SEMCHAIN_FOLLOW=1 seam forces it for tests
             * (the embed path carries no eventArms — the seam is its
             * only gate). The W181 compile (disp 0 = sequential)
             * chained the walk into the UFO-ending slideshow +
             * aftermath — the measured 2810-tick over-walk vs the
             * engine's 624 (fn1 carries NO timer rows, so the timer
             * parks at fn0's step-6 cap 30.0 through the whole
             * slideshow). */
            if (p->semFnIdx < SH1_DMS_SEM_FNS &&
                    p->semFnDisp[p->semFnIdx] != 0 &&
                    p->semFnIdx + 1 < p->semFnGroups) {
                int follow = 0;
                if (p->semFnDisp[p->semFnIdx] == 2) {
                    if (p->semC) {
                        for (int i = 0; i < p->semC->nEventArms; i++) {
                            const Sh1SemCEventArm *ea =
                                &p->semC->eventArms[i];
                            if (ea->fnGroup == p->semFnIdx + 1 &&
                                ea->requiredFlagIdx > 0 &&
                                sh1x_event_flag_get(
                                    ea->requiredFlagIdx)) {
                                follow = 1;
                                break;
                            }
                        }
                    }
                    const char *scf = getenv("FOGPOC_SEMCHAIN_FOLLOW");
                    if (scf && atoi(scf))
                        follow = 1;   /* the TEST seam: the flag-TRUE
                                       * engine path, forced */
                }
                if (!follow) {
                    if (p->semFnDisp[p->semFnIdx] == 2) {
                        LOG_INFO("[cutscene] fn group %d END — the event-chain hand-off to groups %d..%d needs the chainLink's savegame flag "
                             "(the headless flags-FALSE law — MAP_EVENTS' requiredFlag gate); the walk ends at fn group %d's own END\n",
                               p->semFnIdx, p->semFnIdx + 1,
                               p->semFnGroups - 1, p->semFnIdx);
                        if (sh1_log_verbose())
                        LOG_INFO("  (the Tick-event boot, map_events.c:93-101 — UFO5's EventFlag_469 is set at map6_s02_2.c:415-421 only "
                               "under the four UFO-sighting flags; the engine's own flags-false run walks fn group 0 only: "
                               "driver_cadence.json UFO5.0 = 624 ticks, steps {2..11, -1})\n");
                    } else {
                        LOG_INFO("[cutscene] fn group %d END — event-dispatched groups %d..%d never auto-follow; the walk ends at fn group 0's own END\n",
                               p->semFnIdx, p->semFnIdx + 1, p->semFnGroups - 1);
                        if (sh1_log_verbose())
                        LOG_INFO("  (the g_MapEventFuncs row, A1 §6 D-2a — their own trigger/complete flag pairs; "
                               "the engine re-enters them as separate map events)\n");
                    }
                    sem_end(p);
                    return;
                }
                /* follow == 1: the flag gate PASSED — the hand-off runs
                 * the sequential concat block below (the engine's own
                 * Tick re-arm into the next fn) */
            }
            if (p->semFnIdx + 1 < p->semFnGroups) {
                /* W195/W197 (RC-2): the ending fn's OWN default clause fires
                 * at the group boundary too — the sequential sub-drivers
                 * are the engine's own per-fn map events (UFO5's three
                 * MAP_EVENTS[8] chain fns), each ending in its own
                 * `default:` body before the next event arms (UFO5 fn0
                 * func_800CFC34's else-branch retract, map6_s02_2.c:561
                 * — EventFlag_469 FALSE is the headless flags-FALSE
                 * default, the W155 guard law). No generic fallback at
                 * the boundary: a fn with no -1 fade row runs no fade
                 * code in the engine. */
                sem_default_fade_rows(p);
                /* W203: the ending fn's own default-clause HIDE rows —
                 * the same law the chain hand-off fires (the sequential
                 * sub-drivers are separate map events, each ending in
                 * its own `default:` body before the next arms) */
                sem_default_spawns2_rows(p);
                /* W222b: the MASTER's own default-clause fades — the
                 * engine's between-fns machine: the ending fn's default
                 * bumps D_800F4805 onto the master's default clause
                 * (no case 4 exists), whose :5510 fade-IN clears the
                 * fn's own fade-out before the next fn arms. The LAST5
                 * chain's fn0->fn1 boundary is the visible case (the
                 * 39 s black over the god-birth storm). */
                sem_chain_default_fades(p);
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] fn group %d END — the "
                            "sequential hand-off to group %d step 0\n",
                            p->semFnIdx, p->semFnIdx + 1);
                p->semFnIdx++;
                p->semStep = 0;
                memset(p->semEntered, 0, sizeof(p->semEntered));
    memset(p->semS2AGateFired, 0, sizeof(p->semS2AGateFired));
                p->semMsgIdx = -1;
                p->semAudioIdx = 0;
                p->semWaitAcc = p->semFadeAcc = p->semCrossAcc = 0.0;
                p->semHoldAcc = 0.0;
                continue;
            }
            sem_end(p);
            return;
        }
        sem_enter_step(p);
        /* W127: THE STATE-STEP JUMP LAW — an UNCONDITIONAL SysWork_State-
         * StepSet(0, N) case body re-points sysStateSteps[0] on the FIRST
         * tick the case runs and BREAKS (NURSE2 case 16 -> 19,
         * map7_s01_2.c:511-513: `SysWork_StateStepSet(0, 19); break;` —
         * cases 17/18 NEVER run in the engine). The walk applies the
         * re-point and ENDS THE TICK (return, not continue: the engine's
         * switch re-dispatches on the NEXT tick — the one-tick law of
         * the stepInc fall-throughs does not apply, the case body broke).
         * A target < 0 (NO_VALUE / AQRM case 29's SysWork_StateStepSet(0,
         * -1), HIDDEN1 case 8's NO_VALUE) walks into the DEFAULT clause
         * on the next tick — the terminal check's own step < 0 form. */
        for (int i = 0; i < p->semJumpsN; i++) {
            if (p->semJumps[i].fnGroup != p->semFnIdx) continue;
            if (p->semJumps[i].step != step) continue;
            /* W155: a GUARDED StateStepSet (the savegame-flag branch pair)
             * fires only under its branch law — the headless flags-FALSE
             * default takes the ELSE branch (guard class 2), the TRUE
             * branch (class 1) is rejected. LAST4 case 33,
             * map7_s03_3.c:6838-6856: `if (EventFlag_449) {...
             * StateStepIncrement} else { SysWork_StateStepSet(0, 38); }` —
             * the default walk jumps 33 -> 38 (cases 34-37 never run). */
            /* W183-F4: THE POST-COMPLETION GUARD — a GUARDED stepSet at a
             * step that ALSO carries a message row sits behind the
             * engine's `g_SysWork.sysStateSteps[0] != N` test INSIDE the
             * case body, AFTER the Event_DisplayMapMsg call (GARAGE1
             * case 6, map5_s03_2.c:374-381): the `!= N` component reads
             * "the message helper has already advanced the step" — the
             * plain form's Event_SysStateStepIncrement on SelectEntry0
             * (events_util.c:185-206 + game.h:448-468) — so the jump
             * NEVER fires at the entry tick (the step IS N there, the
             * guard's first component FALSE); it fires on the message's
             * FINISH tick, after the msg gate's own advance (the
             * deferred hook at sem_msg_completion_jump below — the
             * corpus's only such row is GARAGE1 case 6). */
            if (p->semJumps[i].guard != 0 && sem_msg_at(p, step))
                continue;   /* deferred to the message's completion tick */
            if (p->semJumps[i].guard >= 5)
                continue;   /* W156-D: the counter rows fire in the walk's
                             * counter stage — the threshold needs the
                             * step's own hold, not the entry tick */
            if (!sem_guard_pass(p->semJumps[i].guard)) continue;
            if (getenv("FOGPOC_CUTTRACE"))
                fprintf(stderr, "[cuttrace] step %d: StateStepSet -> %d "
                        "(the JUMP law — row %d/%d fg=%d)\n",
                        step, p->semJumps[i].target, i, p->semJumpsN,
                        p->semJumps[i].fnGroup);
            p->semStep = p->semJumps[i].target;
            p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
            return;   /* the engine's tick ends at the case's own break */
        }
        /* W148: THE FADE FIRE — the engine's case body runs its
         * Event_ScreenFadeCmd(Start/Auto, ...) call every tick the case
         * holds: the Start dispatch arms Screen_FadeStart /
         * CutsceneBorder_Fade* (+ the type-3 flag, events_util.c:230-271)
         * and Auto's sub-machine leg 0 IS that dispatch. The walk arms it
         * ONCE per step entry (semFadeAcc is zeroed by every advance's
         * reset — the entry edge; the corpus has ZERO jumps onto fade
         * rows, so a re-entered fade step re-fires exactly like the
         * engine's body re-run), EXCEPT at a step carrying a wait row:
         * those sites put the call AFTER Event_WaitTimer behind the
         * `steps[0] != N` guard (HSPTL3 case 21, map3_s04_2.c:407-411;
         * UFO5 case 12, map6_s02_2.c:535-540) — the fire lands on the
         * wait's completion tick in (c) below (the engine fires it right
         * after the increment). Wait-form rows never fire: their branch
         * only polls (events_util.c:272-291).
         * W231: THE MULTI-ROW LAW — a case body may carry TWO
         * Event_ScreenFadeCmd calls (the corpus's two, the loader's
         * content-deduped fade tables): PARK fn group 2 case 2,
         * map6_s04_2.c:2331-2335 —
         *     Event_ScreenFadeCmd(Auto, false, 0, Q12(0.0f)) at :2332
         *     (the fade-IN) then Event_ScreenFadeCmd(Start, true, 2,
         *     Q12(0.0f)) at :2333 (the CybilDeath letterbox ARM — the
         *     border tab carries only part-1 case-0's arm, so this
         *     mid-clip re-arm is the row itself); and AMUSE2B case 61,
         *     map6_s04_2.c:3118-3121 —
         *     Event_ScreenFadeCmd(Start, true, 0, Q12(0.5f)) at :3119
         *     (the fade-to-black) then Event_ScreenFadeCmd(Start, false,
         *     2, Q12(0.0f)) at :3120 (the border RETRACT — the engine
         *     drops the letterbox mid-clip, ~1.6 s before the cases-62+
         *     window the generic END retract used to cover). The engine's
         * body runs EVERY row at the step in source order, so the walk
         * fires the whole batch at the entry edge. The loader preserves
         * the JSON's source order (both loaders append in array order;
         * the generator appends in cite order — k_semCFades carries
         * PARK's two (2, fg2) rows and AMUSE2B's two (61, fg0) rows in
         * the decomp's own statement order, verified). The semFadeAcc ==
         * 0.0 "not fired this entry" marker gates the BATCH (set after
         * it — a re-entered step re-fires ALL rows, the engine's own
         * body re-run); the per-row timerGuardQ12 test rides each row
         * (the guard applies to each row equally — the corpus's only
         * guarded fade site, ENDC case 12, is a sole row, so a
         * partially-blocked batch cannot arise). */
        {
            if (p->semFadeAcc == 0.0 /* not fired this entry */ &&
                !sem_wait_at(p, step)) {
                int firedAny = 0;
                for (int i = 0; i < p->semFadesN; i++) {
                    const Sh1DmsSemFade *ff = &p->semFades[i];
                    if (ff->fnGroup != p->semFnIdx || ff->step != step)
                        continue;
                    if (ff->cmd == 1 /*ScreenFadeCmd_Wait*/)
                        continue;   /* the poll form never fires */
                    if (ff->timerGuardQ12 >= 0 &&
                        /* W217-C2: the engine's guarded fade tests the
                         * timer AFTER this tick's advance — ENDC case 12
                         * advances first (map7_s03_3.c:7965) then guards
                         * the fire on `> Q12(375.0f)` (:7966-7969). The
                         * pre-advance read fired the fade one tick late.
                         * The post-advance preview (the same law as the
                         * msg guard). */
                        sem_timer_after_advance(p, step, dt) <=
                        ff->timerGuardQ12)
                        continue;   /* the guard has not crossed yet */
                    if (getenv("FOGPOC_CUTTRACE"))
                        fprintf(stderr, "[cuttrace] step %d: fade fire "
                                "cmd=%d out=%d type=%d tsQ12=%d (the "
                                "census row's Event_ScreenFadeCmd)\n",
                                step, ff->cmd, ff->fadeOut, ff->fadeType,
                                ff->timestepQ12);
                    sh1_cutscene_event_fade_cmd(1, ff->fadeOut,
                                                ff->fadeType,
                                                ff->timestepQ12);
                    firedAny = 1;
                }
                if (firedAny) {
                    p->semFadeAcc = -1.0;   /* the fired-this-entry marker */
                    fadeFiredNow = 1;
                }
            }
        }
        /* W152-stepInc-move: the immediate fall-through
         * (SysWork_StateStepIncrement(0)) no longer runs HERE — the
         * engine's case body runs its gate effects FIRST and the
         * trailing increment LAST (map6_s04_2.c:2954-2965 func_800E3EF4
         * case 33: Event_DisplayMapMsgWithAudio(51,...) at :2955 ...
         * SysWork_StateStepIncrement(0) at :2963, then the fall into
         * case 34). The block moved to just before the W152 tick-
         * boundary block below, after the (a)-(f) gates. */
        /* W159-F2: THE TIMER-GUARDED SFX ROWS — the engine's case body
         * tests `g_Cutscene_Timer` BEFORE its trailing
         * Event_CutsceneTimerAdvance (AMUSE1 case 13, map6_s04_2.c:2559-
         * 2568: the 1624 play while timer < Q12(202.0f), else
         * Sd_SfxStop(1624)), so the test runs here, ahead of the gates.
         * The row fires once when its guard passes (the stop is
         * idempotent, so the engine's per-tick re-run needs no re-fire). */
        for (int i = 0; i < p->semSfxN; i++) {
            Sh1DmsSemSfx *s = &p->semSfx[i];
            if (!s->pend || s->fnGroup != p->semFnIdx || s->step != step)
                continue;
            int pass = (s->tgOp == 1) ? p->timerQ12 >= s->tgQ12
                     : (s->tgOp == 2) ? p->timerQ12 <  s->tgQ12
                     : (s->tgOp == 3) ? p->timerQ12 >  s->tgQ12
                     : (s->tgOp == 4) ? p->timerQ12 <= s->tgQ12 : 0;
            if (!pass) continue;
            s->pend = 0;
            if (sh1_dms_step_trace())
                printf("[cutscene] step %d: timer-guarded %s(%d) fires "
                       "(timer %d, guard op %d Q12 %d)\n", step,
                       s->form == 1 ? "Sd_SfxStop"
                       : s->form == 2 ? "Sfx_WithFlagsPlay" : "SD_Call",
                       s->sfxId, p->timerQ12, s->tgOp, s->tgQ12);
            sem_sfx_dispatch(s->form, s->sfxId);
        }
        /* the gates — the engine's case-body order                       */
        /* (a) the MESSAGE (Event_DisplayMapMsgWithAudio — events_util.c:
         * 564-576): the display blocks the step; each Finish fires the
         * next audioCmd (W127/F9: INCLUDING the read-past adjacent
         * entries); SelectEntry0 advances */
        const Sh1DmsSemMsg *m = sem_msg_at(p, step);
        /* W161-F3: the message's own guard — the INIT (the message not
         * yet live) waits until the post-advance timer reaches it. The
         * guard is monotonic (the timer only rises here), so a live
         * message needs no re-test. */
        if (m && m->hasTimerGe && p->semMsgIdx != m->msgIdx &&
            sem_timer_after_advance(p, step, dt) < m->timerGeQ12)
            m = NULL;
        if (m && m->nPages > 0) {
            if (p->semMsgIdx != m->msgIdx) {
                if (sh1_dms_step_trace())
                    printf("[cutscene] msg %d start: step %d timer Q12 %d\n",
                           m->msgIdx, step, (int)sem_timer_after_advance(p, step, dt));
                /* the INIT — Gfx_MapMsg_Draw's first call returns Finish
                 * (map_msg.c:96-120) -> the FIRST audioCmd fires         */
                p->semMsgIdx = m->msgIdx;
                p->semMsgHoldTicks = 0;   /* W195R: the page window's own
                                          * counter (the emulator's hold
                                          * resets per message INIT,
                                          * scene.inc:42's `else hold = 0`
                                          * on the isMsgStringSet-false
                                          * gap between two messages) */
                sh1_mapmsg_start(&p->msg, m->pages[0]);
                /* W181-S2: the WithAudio form's flag — the engine arms
                 * BgmStatusFlag_VoiceDialog at EVERY Event_DisplayMapMsg-
                 * WithAudio call (events_util.c:568; cleared per MainLoop
                 * top, game_main.c:196, re-armed by the re-running case
                 * body) — the page's XA-load hold (map_msg.c:122-139) and
                 * the FINISH/chain SD_Call(19) gates (:183-186/:277-280)
                 * both key on it. The walk's row carries the form: the
                 * extractor's `plain` marks the Event_DisplayMapMsg rows
                 * (no VoiceDialog, no hold, no page stops). */
                p->msg.voiceDialog = !m->plain;
                if (m->nPages > 1) {
                    /* the V54 chain — the successor pages as a POINTER
                     * list (the pages are 2-D storage, NOT a pointer
                     * array: marshal them) */
                    const char *chain[SH1_DMS_SEM_PAGES - 1];
                    for (int g = 1; g < m->nPages; g++)
                        chain[g - 1] = m->pages[g];
                    sh1_mapmsg_set_chain(&p->msg, chain, m->nPages - 1);
                }
                sem_fire_next(p, m);
                LOG_DBG("[cutscene] msg %d starts at step %d (%d page(s), "
                       "%d line(s) left)\n", m->msgIdx, step, m->nPages,
                       m->nAudio + m->nAdj - (p->semAudioIdx - 1 > 0 ?
                                   p->semAudioIdx - 1 : 0));
                /* W136-T2: NO return — the engine's INIT tick runs the
                 * WHOLE case body: the first Gfx_MapMsg_Draw call returns
                 * MapMsgState_Finish (map_msg.c:96-120) and the body
                 * CONTINUES — NURSE1 case 4's Event_CutsceneTimerAdvance
                 * + Event_WaitTimer execute on THIS tick (map7_s01_2.c:
                 * 273-277) while the display itself begins NEXT tick (the
                 * isMsgStringSet false->true init; the TRUE case starts on
                 * the SECOND call — the two-tick lead the walk keeps by
                 * NOT calling sh1_mapmsg_tick on this tick, map_msg.c:
                 * 79-120). The old `return` stole the timer/wait tick on
                 * every message start — the A1 §6 D-4 divergence ("the
                 * message-init tick steals the timer/wait tick"). */
            } else {
                /* the per-tick TRUE case (map_msg.c:122-301): the body's
                 * re-run — the message ticks EXACTLY ONCE per game tick
                 * here, and only on the ticks whose case calls
                 * Gfx_MapMsg_Draw (a chained or re-dispatched case body
                 * in the SAME tick must never tick it twice — the
                 * W136-T2 re-run-cadence law) */
                int prevChain = p->msg.chainIdx;
                int fin = sh1_mapmsg_tick(&p->msg, dt);
                if (p->msg.chainIdx > prevChain && !p->msg.chainIdle) {
                    /* a PAGE advanced (map_msg.c:229-283): SD_Call(19) stops
                     * the line + the Finish return fires the NEXT audioCmd
                     * — W181-S2: the engine gates the stop on VoiceDialog
                     * (map_msg.c:277-280 — the WithAudio form only; a
                     * plain row's advance never stops a line)
                     * — W187-A F2: a ~J2 (VoiceStream) successor's advance
                     * returns Idle BEFORE the stop and the Finish fire
                     * (map_msg.c:271-275) — chainIdle holds the single XA
                     * stream through the page (the videotape class) */
                    if (!m->plain) sh1_audio_dialogue_xa_stop();
                    sem_fire_next(p, m);
                }
                if (fin) {
                    /* SelectEntry0 — the message ENDS; the step advances    */
                    if (!m->plain)
                        sh1_audio_dialogue_xa_stop();  /* map_msg.c:183-186: the FINISH branch's
                                                    * SD_Call(19) — the engine's own
                                                    * VoiceDialog gate (a plain row never
                                                    * stops the line) — the line stop */
                    p->semMsgIdx = -1;
                    p->semStep = step + 1;         /* SysWork_StateStepIncrement(0) —
                                                    * events_util.c:571-573 */
                    /* W183-F4: the engine's own body order — the plain
                     * form's SelectEntry0 advance just moved the step
                     * past N, so the `steps[0] != N`-guarded StateStepSet
                     * behind the message call fires on THIS tick
                     * (GARAGE1 case 6: the 6 -> 8 skip — the message
                     * completed first, exactly the engine's own law) */
                    sem_msg_completion_jump(p, step);
                    p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                    advanced = 1;                  /* W152 */
                    /* W136-T2: NO continue — the SysWork_StateStep-
                     * Increment(0) (game.h:448-468) is a SIDE EFFECT, not
                     * the body's end: the case's remaining calls still run
                     * on the FINISH tick (NURSE1 case 4's Event_CutsceneTimer-
                     * Advance + Event_WaitTimer, map7_s01_2.c:275-276 — the
                     * SelectEntry0 increment at events_util.c:571-573 does
                     * NOT break the case) and the case's own `break` ends
                     * the tick — the next case body runs NEXT tick.
                     * semWaitAcc = 0 mirrors the increment's own
                     * stepData[1] = 0 (game.h:454); the (c) wait below then
                     * re-adds dt, exactly the engine's Event_WaitTimer
                     * order. The old `continue` re-dispatched the next
                     * case in-tick and skipped the timer/wait of the
                     * FINISHING case. */
                }
                /* W103-A: the INPUT-GATED page — the ~J-less form. The page
                 * never arms the display timer (text_draw.c:802-841 arms it
                 * only inside the ~J parse), so the engine's auto-finish
                 * (map_msg.c:163-184 `audioType != None && mapMsgTimer == 0`)
                 * can never fire: the page waits for the CONTROLLER (the
                 * skip/enter paths, map_msg.c:178-227). The headless replay
                 * has no controller — the walk replays the REFERENCE
                 * BATTERY'S OWN INPUT LAW (cutscene-emulator scene.inc:42,
                 * all.py's E_YES=1 run — the law the cadence tables were
                 * measured under): a voiceless page is confirmed on its
                 * 30th DISPLAY tick (the `hold && hold % 30 == 0` X click
                 * — see semMsgHoldTicks' own banner; W195R replaced the
                 * old 1.0-second accumulator, which was the 30-tick law
                 * ONLY on the 2.0-vb cadence rungs — on the 1-vb rungs
                 * (GARAGE1 steps 5/6/8) it held the pages 2x the
                 * reference). The click takes the SAME transition the
                 * engine's Enter path takes (W200-F1: under the engine's
                 * TWO-PHASE input law, map_msg.c:165-300 — a pre-latch
                 * take only fast-forwards the rollout (:286-292) and the
                 * unskippable flag gates the transition (:178-179); see
                 * the take body): the '\0' form chains — map_msg.c:229-
                 * 236 — with the SD_Call(19)+ next-audioCmd the Finish
                 * return fires; the ~E form finishes — :178-187 ->
                 * SelectEntry0. Without this, GARAGE1's plain item texts
                 * (msg 54 @step 1, msg 24 @6, msg 26 @7 — map5_s03_2.c:
                 * 348/:374/:385) froze the walk at step 1 forever (the
                 * E2E: 30 s of steptrace stuck at step 0..1, no END). */
                /* W136-T2: displayLength > 0 — the W103-A take starts at
                 * the FIRST DISPLAY tick, never the INIT tick (a ~J page's
                 * walk arms timerQ12 on the first display tick, so the
                 * take only ever runs for the ~J-less input-gated pages —
                 * the pre-W136 behavior preserved exactly) */
                if (p->msg.active && p->msg.timerQ12 < 0 &&
                    p->msg.displayLength > 0) {
                    p->semMsgHoldTicks++;   /* the emulator's hold — one
                                            * tick of a voiceless page */
                    if (p->semMsgHoldTicks >= 30) {
                        p->semMsgHoldTicks = 0;
                        /* W200-F1: the engine's TWO-PHASE input law
                         * (map_msg.c:165-300) — the take IS the skip
                         * input: pre-latch (the rolloutState gate,
                         * :165-166) it only fast-forwards the rollout
                         * (:286-292 — return 2, the hold continues;
                         * the counter was already reset so the next
                         * 30-tick window re-takes — msg 26's 65-glyph
                         * page: the flood at tick 30, the take at 60),
                         * and the unskippable flag (map_msg.h:4 —
                         * ~J0/~J2) gates the transition OFF (:178-179/
                         * :229-230 — return 2 again; only the timer's
                         * zero, the tick's auto path above, ends
                         * those). */
                        int r = sh1_mapmsg_input_advance(&p->msg);
                        if (r == 1) {
                            /* the chained form — the Finish return: stop the
                             * line + fire the NEXT audioCmd (the plain rows
                             * carry none — nAudio 0 — the guards hold);
                             * W181-S2: the stop is VoiceDialog-gated
                             * (map_msg.c:277-280);
                             * W187-A F2: the ~J2 (VoiceStream) successor's
                             * advance is the Idle class (map_msg.c:271-275)
                             * — no stop, no fire, the stream keeps playing */
                            if (!m->plain && !p->msg.chainIdle) {
                                sh1_audio_dialogue_xa_stop();
                                sem_fire_next(p, m);
                            }
                        } else if (r == 0) {
                            /* SelectEntry0 — the message ENDS             */
                            if (!m->plain)
                                sh1_audio_dialogue_xa_stop();  /* map_msg.c:183-186 (the
                                                    * VoiceDialog gate) */
                            p->semMsgIdx = -1;
                            p->semStep = step + 1;
                            /* W183-F4: the same post-completion law as
                             * the timer-armed FINISH above (the engine's
                             * skip path lands the same SelectEntry0) */
                            sem_msg_completion_jump(p, step);
                            p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                            advanced = 1;          /* W152 */
                            /* W136-T2: the same SelectEntry0 law as the
                             * timer-armed FINISH above — NO continue: the
                             * body's remaining calls still run this tick and
                             * the case's `break` ends it (events_util.c:
                             * 571-573 + the NURSE1 case-4 body order,
                             * map7_s01_2.c:273-277) */
                        }
                        /* r == 2: NO action — the hold continues (phase 1
                         * fast-forwarded the rollout / phase 2's
                         * unskippable flag); semMsgHoldTicks was already
                         * reset, so the next 30-tick window re-takes */
                    }
                }
            } /* else: the per-tick TRUE case */
            /* the message still displaying: the step HOLDS (the case's
             * other gates run concurrently in the engine — the timer
             * advances WITH the message; the WAIT can also fire)        */
        }
        /* (b0) W187: THE ANIM-TIME TIMER — KITCHEN1's own clock law
         * (g_Cutscene_Timer = PLAYER_CHARA().model.anim.time -
         * Q12(Player_AnimGetSomething()), map7_s02_2.c:1489/:1512/:1551/
         * :1561): the hero's OWN animation drives the cutscene timeline
         * (the DMS samples ride it — the per-tick feed's own
         * `g_Cutscene_Timer >= Q12(0.0f)` gate :1581). The case-4 form
         * sits inside `if (PLAYER_CHARA().model.anim.status & 1)` (:1487
         * — the ACTIVE bit): while the current status is the blend-in
         * half the write is SKIPPED (the timer holds). The engine's cap
         * test runs on the SAME tick's written value — the advance, the
         * optional clamp re-write and the optional SD_Call (case 7's
         * Sfx_XaAudio635 :1553-1555, BEFORE the increment) fire inside
         * the cap-if. */
        const Sh1DmsSemAnimTimer *at = sem_animtimer_at(p, step);
        if (at) {
            int32_t clockQ12 = 0;
            int activeBit = 0;
            /* W233: the instanced clock first; when NO player instance
             * is staged, the SYNTHESIZED clock from the walk's own
             * seeded status (p->semPlStatus — the k_playerStateMap fc48
             * write class) before falling to the never-stall hold. The
             * engine's player always exists; the headless census walk's
             * stand-in is the seeded status's own HARRY_BASE_ANIM_INFOS
             * row (the anm seam's law block, sh1_anm.c
             * sh1_anm_player_clock_synth_q12). */
            extern int sh1_anm_player_clock_synth_q12(int status, double dt,
                                                      int32_t *outClockQ12,
                                                      int *outActiveBit);
            int haveClock = sh1_anm_player_anim_clock_q12(&clockQ12,
                                                          &activeBit);
            int synthClock = 0;
            if (!haveClock)
                synthClock = sh1_anm_player_clock_synth_q12(
                    p->semPlStatus, dt, &clockQ12, &activeBit);
            if (!haveClock && !synthClock) {
                /* no staged player instance AND no seeded map-status
                 * row (the viewer's no-chara boot) — the documented
                 * never-stall hold (the nominal 1.0 s of the rowless
                 * class) keeps the walk alive */
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    advanced = 1;  /* W152 */
                }
            } else if (p->semPlNew) {
                /* W187-T2: the seeded status has NOT landed on the instance
                 * yet (a pending sem_player_write). In the engine the
                 * func_B8 write runs on the SetState's OWN tick —
                 * GameState_InGame_Update's order: the driver body
                 * (SysState_EventCallback_Update, game_sys_states.c:
                 * 805-814) THEN Player_Update -> func_B8 + Player_
                 * AnimUpdate (:157-161) — so case 4 NEVER reads before
                 * the row resolved. The port's write applies on the anm
                 * poll (sh1_dms_player_step_status, "before the
                 * animation update"), and the walk's own in-tick
                 * re-dispatch (the D-12 guard loop) can reach the case
                 * before that poll: the read below would compute the
                 * clock against the PRE-cutscene status (a garbage DMS
                 * sample for a frame). HOLD — the timer keeps the
                 * SetState's case-3 write (Q12(0)); the next tick reads
                 * the landed status exactly as the engine does. */
            } else if (!at->activeGate || activeBit) {
                p->timerQ12 = clockQ12;
                p->semDmsOff = 0;   /* the write ends any off-window */
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] step %d: the anim clock "
                            "writes %.3f (the hero's own anim kf past the "
                            "row start)\n", step,
                            (double)p->timerQ12 / 4096.0);
                if (at->capQ12 >= 0 && p->timerQ12 > at->capQ12) {
                    if (at->clampToEnd) {
                        p->timerQ12 = at->capQ12;
                        if (getenv("FOGPOC_CUTTRACE"))
                            fprintf(stderr, "[cuttrace] step %d: the anim "
                                    "clock clamps to %.3f (the cap-if's "
                                    "own re-write, map7_s02_2.c:1492 form)\n",
                                    step,
                                    (double)p->timerQ12 / 4096.0);
                    }
                    if (at->sfxId >= 0) {
                        if (sh1_dms_step_trace())
                            printf("[cutscene] step %d: SD_Call(%d) — the "
                                   "anim-clock cap crossing (inside the "
                                   "cap-if, before the increment)\n",
                                   step, at->sfxId);
                        sem_sfx_dispatch(0, at->sfxId);
                    }
                    p->semStep = step + 1;
                    p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                    advanced = 1;  /* W152 */  /* W136-T2: the break law */
                }
            }
        }
        /* (b2) W217-F2: the STANDALONE MAX lift — a case body whose
         * FIRST statement is `g_Cutscene_Timer = MAX(g_Cutscene_Timer,
         * Q12(v))` and carries NO hand-MIN (CAFE2 case 10,
         * map0_s01_events.c:651 — the corpus's one site: case 9's MIN
         * caps at 52.0, case 10 lifts to 53.0 at its entry tick, and
         * the case-11 SetState at :659 fires at 53 — the anim layer's
         * at=53 row, PR #1061). The engine re-runs the MAX every tick
         * the case holds (a no-op once lifted): the same
         * write-only-if-lower, applied at the case top — BEFORE the
         * (b) advance, verbatim the engine's statement order. */
        const Sh1DmsSemTimerMax *mx = sem_timer_max_at(p, step);
        if (mx && p->timerQ12 < mx->floorQ12)
            p->timerQ12 = mx->floorQ12;
        /* (b) the TIMER (Event_CutsceneTimerAdvance — the VERBATIM law,
         * Event_CutsceneTimerAdvance.h:17-43) */
        const Sh1DmsSemTimer *t = sem_timer_at(p, step);
        if (t) {
            if (getenv("FOGPOC_TIMDBG"))
                fprintf(stderr, "[timdbg] step %d: timer %0.2f row(from %d "
                        "rate %d cap %d clamp %d auto %d)\n", step,
                        (double)p->timerQ12 / 4096.0, t->fromQ12,
                        t->rateQ12, t->capQ12, t->clamp, t->autoAdv);
            if (t->handMin) {
                /* W156: THE HAND-WRITTEN MIN ADVANCE — verbatim, the
                 * three map0/map1 drivers' inline form (CAFE2
                 * map0_s01_events.c:619-622, OPEN map0_s00_2.c:142-145,
                 * LOCKER map1_s01.c:906-909):
                 *   g_Cutscene_Timer = MIN(g_Cutscene_Timer +
                 *       Q12_MULT_PRECISE(g_DeltaTime, Q12(rate)),
                 *       Q12(cap));
                 *   if (g_Cutscene_Timer >= Q12(cap))
                 *       SysWork_StateStepIncrement(0);
                 * Differences from the Event_CutsceneTimerAdvance law
                 * below: NO from-clamp-up (the timer advances from
                 * wherever the prior case left it) and the >= test
                 * fires the SAME tick the MIN clamp lands on the cap
                 * (Event form: strict >, one tick later). The paired
                 * guarded stepInc rows were dropped at extraction (the
                 * timer row owns the advance); advance-less rows (OPEN
                 * cases 7-9, LOCKER cases 5/12) only move the timer
                 * under their msg/wait gates.
                 * W170: the paired MAX floor — LOCKER cases 9/11/12/13
                 * write `g_Cutscene_Timer = MAX(g_Cutscene_Timer,
                 * Q12(floor))` AFTER the MIN/if pair (map1_s01.c:912
                 * floor 16, :928 floor 34, :935/:945 floor 49 — the
                 * only four of the 19 handMin sites carrying one; the
                 * W156 extraction dropped them, stretching case 9
                 * from (33-16)/18 = 0.944 s to (33-8)/18 = 1.389 s
                 * and delaying the timer >= 16 CAT gate
                 * (map1_s01.c:1011) by the same 0.44 s). The floor
                 * applies in the engine's statement order — after
                 * the MIN assign and the >=cap advance test, every
                 * tick the case holds. W214 (V1-verified): at the cap
                 * the MAX-floor check below is a no-op, but the OLD
                 * local `continue` here skipped far more — the per-tick
                 * families, the remaining gates and the W152 bottom
                 * block — re-dispatching the NEXT case body in the same
                 * walk call. The engine's handMin cases all end in
                 * their own `break` (map0_s00_2.c:141-147 OPEN case 4,
                 * map1_s01.c:905-913 LOCKER case 9, map0_s01_events.c
                 * :618-724 CAFE2 x7): one case per MainLoop iteration.
                 * `advanced = 1` hands the tick boundary to the bottom
                 * block — the corpus's 15 autoAdv handMin steps are all
                 * falls-0 (driver_semantics.json), so the block's
                 * `return` IS the engine's `break`. */
                int32_t nt = p->timerQ12 +
                    DMS_Q12_MULT_PRECISE(DMS_DT_Q12(dt), t->rateQ12);
                p->timerQ12 = nt < t->capQ12 ? nt : t->capQ12;
                if (t->autoAdv && p->timerQ12 >= t->capQ12) {
                    p->semStep = step + 1;
                    p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                    advanced = 1;   /* W214: the W152 falls law — the
                                     * handMin cases are falls-0 (their
                                     * own `break` ends the tick); no
                                     * in-tick re-dispatch */
                }
                if (t->floorQ12 >= 0 && p->timerQ12 < t->floorQ12)
                    p->timerQ12 = t->floorQ12;
            } else if (p->timerQ12 < t->fromQ12) {
                p->timerQ12 = t->fromQ12;   /* the clamp-up: no advance  */
            } else {
                p->timerQ12 += DMS_Q12_MULT_PRECISE(DMS_DT_Q12(dt),
                                                    t->rateQ12);
                if (p->timerQ12 > t->capQ12) {
                    if (t->clamp) p->timerQ12 = t->capQ12;
                    if (t->autoAdv) {
                        p->semStep = step + 1;
                        p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                        advanced = 1;  /* W152 */
                        /* W136-T2: a message is live — the autoAdvance's
                         * increment (Event_CutsceneTimerAdvance.h:38-41)
                         * ends the tick at the case's break: the remaining
                         * body gates below still run, the message keeps
                         * displaying (it ticks exactly once per game tick
                         * at the case that calls Gfx_MapMsg_Draw), and the
                         * next case body runs NEXT tick. The in-tick
                         * re-dispatch would double-tick the message at a
                         * chained msg-carrying step. */
                    }
                }
            }
        }
        /* (b1.45) W181 (blood audit): THE PER-TICK BLOOD RE-FIRES — the
         * engine's case body runs EVERY tick the step holds, in its own
         * statement order AFTER Event_CutsceneTimerAdvance: the AMUSE1
         * case-2 helper func_800E73B4(g_Cutscene_Timer)
         * (map6_s04_2.c:2491-2494) re-fires the splash while the
         * ADVANCED timer is strictly inside (Q12(6.0), Q12(8.0))
         * (:3888), and the LAST3 case-49 accumulator (+= g_DeltaTime,
         * fire at > Q12(0.3), -= Q12(0.2), -= Rng(0, Q12(0.1)-1),
         * map7_s03_3.c:6457-6468) re-fires on its own clock. The live
         * emitter-follow target rides the same pass (the engine
         * re-reads the claimed NPC's position every tick — the
         * per-tick bone-matrix recompute inside the (6.0, 8.0) window,
         * map6_s04_2.c:3885-3892: Vw_CoordHierarchyMatrixCompute(
         * &playerBoneCoords[HarryBone_RightHand], ...) each tick). */
        sem_blood_tick(p, step, dt);
        /* (b1.46) W219 (the eased WorldEnv transitions): THE CARRIER
         * ADVANCE — the case body's own `VAR += Q12_MULT_FLOAT_PRECISE(
         * g_DeltaTime, N)` write, in the same per-tick slot as the
         * blood family (the engine's statement order inside the case
         * body, after the timer advance). */
        sem_envtransition_tick(p, step, dt);

        /* (b1.45b) W208 (glass-crash): THE PER-TICK SFX COOLDOWN — the
         * DRIVR clock's countdown field re-reads every tick the cooldown
         * case holds (the engine's own statement order AFTER the timer
         * advance, map7_s01_2.c:1691-1704), in the same per-tick slot
         * as the blood family. */
        sem_sfxpos_tick(p, step, dt);
        /* (b1.45b) W220 (HSPTL2's time-gated doors): THE STEPDATA
         * TIME-GATED FIRE — the offsetQ12 rows fire offsetQ12 into
         * the step on the case's own accumulator (the D_800D2738
         * latch), in the same per-tick slot as the cooldown family. */
        sem_sfxpos_offset_tick(p, step, dt);

        /* (b1.45b) W231 (the sfx falloff-law audit): THE PER-TICK
         * FALLOFF STREAM — the case bodies' Sfx_WithFalloffAndPitchPlay
         * re-runs EVERY tick the step holds, in the engine's own
         * statement order AFTER Event_CutsceneTimerAdvance and BEFORE
         * the smoke stage call (map6_s04_2.c:2531-2535 case 9: the
         * advance :2532, the falloff :2533, the smoke :2534 — placed
         * between the sfxpos cooldown and the smoke tick to mirror
         * it). The per-tick OVERWRITE of the case-8 sfxPoses key-on:
         * the falloff law (sfx.c:250-296) replaces the key-on volume
         * on the FIRST tick already (case 8 falls into case 9 the same
         * tick, map6_s04_2.c:2529 — no break), and the 202 stop row
         * (the W159-F2 twin) owns the voice past the case-13 window. */
        sem_falloff_tick(p, step, dt);

        /* (b1.45b) W197 (vfxwire): THE PER-TICK SMOKE RE-ANCHOR — the
         * stage-2 rows of the case-7/9 timer-advance steps re-run every
         * tick the step holds (the engine's own case body order,
         * map6_s04_2.c:2519-2522/:2531-2535). */
        sem_smoke_tick(p, step);

        /* (b1.45b) W207 (ENDSNOW): THE PER-TICK WEATHER WINDOW — the
         * END drivers' pre-switch `>= N` SystemUpdate arm re-fires
         * every tick from the gate step (map7_s03_3.c:7263-7266 ENDAA
         * `>= 31` / :7670-7673 ENDBA `>= 8`), arg3 = (step != gate):
         * the re-init at the entry tick, the draw arm every later tick
         * — on the endings map this row is the weather's ONLY tick
         * source (game_sys_states.c:166-169 skips the automatic call
         * on MapIdx_MAP7_S03). */
        sem_weather_tick(p, step);

        /* (b1.45b) W203-B/W201: THE SAUCER-HUM ENVELOPE — the UFO
         * drivers' fn-TOP Sd_SfxAttributesUpdate block (the five-driver
         * rows: the map4_s05.c:323-390 UFO2 law verbatim + the four
         * siblings; the fn-TOP block runs BEFORE the switch — placed
         * before sem_ufo_tick's same-slot call). */
        sem_hum_tick(p, step, dt);

        /* (b1.45b) W206 (lightcon): THE ORBIT ADVANCE + POSE — the
         * func_800E636C per-tick twin + the AMUSE1 post-switch steps
         * 22..27 pose block (map6_s04_2.c:2682-2698); the LIGH block
         * is NO_VALUE-dead there (case 21 sets g_Cutscene_Timer =
         * NO_VALUE :2617), so the orbit is the ONLY light writer of
         * the finale. */
        sem_lightorbit_tick(p, step, dt);

        /* (b1.45b) W199: THE PER-FRAME SAUCER LOOP — the UFO drivers'
         * case bodies call Particle_UfoSpawn EVERY game frame the step
         * holds (steps 6/7/8/9 + UFO5's post-switch tail), placed in
         * the same per-iteration slot as the blood family (after the
         * timer advance, matching the engine's statement order — the
         * spawn follows Event_CutsceneTimerAdvance at map1_s03.c:1522-
         * 1523, the msg call at :1527-1528). */
        sem_ufo_tick(p, step, dt);

        /* (b1.46) W189: THE AUDIO-GATE SPAWNS2 POLL — the class-3 rows
         * (LAST3 case 36's EndingDahlia load, ENDAA case 13's
         * BloodyIncubator slotSpawn) sit inside `if
         * (Sd_AudioStreamingCheck() == AudioStreamingState_None)` blocks
         * the engine RE-TESTS every tick the step holds
         * (map7_s03_3.c:6368-6372: the gate also owns the step's own
         * increment — the audioGate hold). The entry latch must not own
         * them: fire on the FIRST tick the gate PASSES, once per visit
         * (the engine's own first-passing tick), indexed into the
         * ACTIVE row list (embed rows / compiled rows — the parallel
         * latch clears with semEntered). */
        {
            const int agStep = step;
            if (agStep >= 0 && agStep < SH1_DMS_SEM_STEPS) {
                if (p->semSpawn2sN > 0) {
                    for (int i = 0; i < p->semSpawn2sN; i++) {
                        const Sh1DmsSemSpawn2 *s = &p->semSpawn2s[i];
                        if (s->fnGroup != p->semFnIdx ||
                            s->step != agStep || s->guard != 3) continue;
                        if (p->semS2AGateFired[i]) continue;
                        if (!sem_guard_pass(3)) continue;
                        p->semS2AGateFired[i] = 1;
                        sem_spawn2_fire(p, agStep, s->kind, s->slot,
                                        s->chara,
                                        s->swapStem[0] ? s->swapStem
                                                      : NULL);
                    }
                } else {
                    const Sh1SemCDriver *cd = sem_cdrv(p);
                    for (int i = 0; cd && i < cd->nSpawns2 &&
                             i < SH1_DMS_SEM_A7ROWS; i++) {
                        const Sh1SemCSpawn2 *s = &cd->spawns2[i];
                        if (s->fnGroup != p->semFnIdx ||
                            s->step != agStep || s->guard != 3) continue;
                        if (p->semS2AGateFired[i]) continue;
                        if (!sem_guard_pass(3)) continue;
                        p->semS2AGateFired[i] = 1;
                        sem_spawn2_fire(p, agStep, s->kind, s->slot,
                                        s->chara, s->swapStem);
                    }
                }
            }
        }
        /* (b1.5) W148: THE timer_C6 RAMP — the engine's own case-body
         * order (Event_CutsceneTimerAdvance THEN the ramp, map7_s03_3.c:
         * 7145-7151): the per-tick SubCharacter fade factor. The chara
         * draw consumes it (WorldGfx_CharaDraw's `timer` arg, draw.c:
         * 1250-1292 — the chara dims to (1 - timer) * worldTintColor
         * while timer != 0, the world tint restoring after the draw);
         * the ramp is the driver's own per-tick write so it rides the
         * timer block's fall-through point, EVERY tick the step holds. */
        for (int i = 0; i < p->semTimerC6N; i++) {
            const Sh1DmsSemTimerC6 *tc = &p->semTimerC6[i];
            if (tc->fnGroup != p->semFnIdx || tc->step != step) continue;
            if (tc->npc < 0 || tc->npc >= SH1_DMS_SEM_SLOTS) continue;
            int32_t prev = p->semNpcC6[tc->npc];
            if (tc->op == 0)
                p->semNpcC6[tc->npc] +=
                    DMS_Q12_MULT_PRECISE(DMS_DT_Q12(dt), tc->rateQ12);
            else if (tc->op == 1)
                p->semNpcC6[tc->npc] -=
                    DMS_Q12_MULT_PRECISE(DMS_DT_Q12(dt), tc->rateQ12);
            else
                p->semNpcC6[tc->npc] = tc->valueQ12;
            /* W169: the PRE-clamp raw value — the decomp's own
             * `if (timer_C6 > Q12(cap))` test runs on the RAW (post-add,
             * pre-clamp) value, BEFORE the clamp (HALLWAY case 10,
             * map7_s02_2.c:2195-2203: the ramp crosses the cap and the
             * step resets to NO_VALUE -> the default/END clause). */
            int32_t raw = p->semNpcC6[tc->npc];
            if (tc->capQ12 >= 0 && p->semNpcC6[tc->npc] > tc->capQ12)
                p->semNpcC6[tc->npc] = tc->capQ12;
            if (tc->floorQ12 >= 0 && p->semNpcC6[tc->npc] < tc->floorQ12)
                p->semNpcC6[tc->npc] = tc->floorQ12;
            /* W169: THE timer_C6-CAP-GATED STEP RESET — the engine's
             * own SysWork_StateStepReset INSIDE the `if (timer_C6 >
             * cap)` block (HALLWAY case 10). Fires on the RAW value's
             * strict > (matching the decomp exactly), sets the step to
             * NO_VALUE so the END fires next tick (SysWork_StateStep-
             * Reset -> steps[0] = NO_VALUE -> the default clause).
             * Idempotent: once semStep = -1 the END fires next tick. */
            if (tc->firesStepReset && tc->capQ12 >= 0 && raw > tc->capQ12) {
                p->semStep = -1;   /* NO_VALUE -> the END */
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] step %d: timer_C6 npc%d "
                            "cap crossed (raw %0.3f > %0.3f) — the "
                            "cap-gated step reset (SysWork_StateStepReset)\n",
                            step, tc->npc, (double)raw / 4096.0,
                            (double)tc->capQ12 / 4096.0);
            }
            /* the draw-consume hand-off: the slot's live chara's ANM
             * instances carry the factor (npc_main.c:364 passes the
             * SubCharacter's own timer_C6 at EVERY draw) */
            const char *c6chara = sem_slot_chara(p, tc->npc);
            if (c6chara)
                sh1_anm_npc_timer_c6(c6chara, p->semNpcC6[tc->npc]);
            if ((prev == 0 && p->semNpcC6[tc->npc] != 0) ||
                    (tc->capQ12 >= 0 && prev < tc->capQ12 &&
                     p->semNpcC6[tc->npc] >= tc->capQ12) ||
                    (tc->floorQ12 >= 0 && prev > tc->floorQ12 &&
                     p->semNpcC6[tc->npc] <= tc->floorQ12))
                LOG_DBG("[cutscene] step %d: NPC_CHARA(%d).timer_C6 %s -> "
                       "%0.3f %s (chara.h:160; the WorldGfx_CharaDraw dim "
                       "law draw.c:1250-1292 — the SubCharacter fades to "
                       "black; %s)\n", step, tc->npc,
                       tc->op == 2 ? "= Q12" : (tc->op ? "-= rate*dt" :
                       "+= rate*dt"),
                       (double)p->semNpcC6[tc->npc] / 4096.0,
                       tc->capQ12 >= 0 ? "cap armed" :
                       (tc->floorQ12 >= 0 ? "floor armed" : "uncapped"),
                       tc->op == 2 ? "the direct Q12(x) write" :
                       "the Q12_MULT_FLOAT_PRECISE(g_DeltaTime, rate) ramp");
            if (getenv("FOGPOC_CUTTRACE"))
                fprintf(stderr, "[cuttrace] step %d: timer_C6 npc%d = "
                        "%0.3f (op %d, rate %0.3f/s)\n", step, tc->npc,
                        (double)p->semNpcC6[tc->npc] / 4096.0, tc->op,
                        (double)tc->rateQ12 / 4096.0);
        }
        /* (b2) the CAPPED-NON-AUTO TIMER fallback — the engine's own
         * await-anim gates (Event_CharaAnimPlayToEnd — events_util.c:
         * 110-128: the step advances when the chara's anim playback
         * reaches End). W127/F8: the await rows ARE extracted now — the
         * (b3) gate below owns the verbatim form; this nominal-1.0 s
         * hold stays ONLY for the steps whose await row is missing (the
         * honest approximation, documented) with no other gate. */
        if (t && !t->autoAdv && p->timerQ12 >= t->capQ12) {
            int otherGate = 0;
            if (sem_msg_at(p, step) || sem_wait_at(p, step) ||
                sem_fade_at(p, step) || sem_agate_at(p, step) ||
                sem_await_at(p, step))
                otherGate = 1;
            /* W224: the counter rows too — the (f) rowless block's own
             * law ("the counter row owns the hold — the rowless
             * fallback must never race the threshold", :12921-12929)
             * applies IDENTICALLY here: a counter step whose timer row
             * is already at its cap must hold for the W156-D threshold,
             * not the nominal 1.0 s. LATENT on the shipped corpus (the
             * one capped-timer + counter site, HSPTL2 case 8, enters
             * the step at timer ~30 < cap 39 — its msg pages' XA
             * clamp never applies: the msg audioCmds ids 4319/4279
             * carry no registered payload, so the pages hold their
             * authored ~J0(1.5)/~J0(2.6) and the timer never caps
             * before step 8; the W222 clamp machinery makes the race
             * reachable the moment a payload registration covers the
             * ids, or via a hostile embed) — the guard is the (f)
             * parity, same class as the lensFlaresN reset. */
            for (int i = 0; i < p->semJumpsN && !otherGate; i++)
                if (p->semJumps[i].guard >= 5 &&
                    p->semJumps[i].fnGroup == p->semFnIdx &&
                    p->semJumps[i].step == step)
                    otherGate = 1;
            if (!otherGate) {
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    advanced = 1;  /* W152 */  /* W136-T2: the break law */
                }
            }
        }
        /* (b3) W127/F8: THE AWAIT-ANIM GATE — Event_CharaAnimPlayToEnd /
         * CharaAnimCmd_AwaitAnimEnd (events_util.c:715-731/:110-133):
         * the step advances ONLY when the chara's anim playback reaches
         * End (chara_util.c:87-192 — the chara's OWN anim-info row for
         * the current status; PlayOnce => End iff keyframeIdx ==
         * endKeyframeIdx). The playtoend form already fired its SetState
         * at the step's entry. An UNRESOLVABLE chara (no staged actor /
         * no anim table) rides the never-stall nominal 1.0 s hold (the
         * documented approximation — the engine's own chara would end). */
        const Sh1DmsSemAwait *aw = sem_await_at(p, step);
        if (aw) {
            int pb = -1;              /* 1 = End, 0 = active, -1 = no chara */
            if (!strcmp(aw->target, "PLAYER")) {
                /* W137: sub-step 0 only sets the state (events_util.c:719-722) */
                pb = p->semPlNew ? 0 : sh1_anm_player_playback_end();
            } else if (!strncmp(aw->target, "NPC", 3)) {
                const char *chara = sem_slot_chara(
                    p, atoi(aw->target + 3));
                if (chara)
                    pb = sh1_anm_npc_playback_end(chara);
            }
            if (pb == 1) {
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] step %d: the await-anim "
                            "gate passes (playback End) — advance\n", step);
                p->semStep = step + 1;
                p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                advanced = 1;  /* W152 */  /* W136-T2: the break law */
            }
            if (pb < 0) {             /* never-stall: no chara to end */
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    advanced = 1;  /* W152 */  /* W136-T2: the break law */
                }
            }
        }
        /* (b4) W175: THE PLAYBACK-END-GATED PLAYER SetState — the armed
         * row's fire (func_800E4714 case 3, map7_s03_3.c:5890-5896: the
         * case body polls Player_AnimPlaybackStateGet() EVERY tick and
         * fires at the FIRST End tick — the one-shot Prev-latch armed
         * at case 0 :5864). A step change cancels the pending row: the
         * engine's poll runs only inside its own case. The semPlNew
         * guard mirrors the await gate's own (a status write pending
         * application this tick reads as Active, sh1_dms.c:6331). */
        if (p->semPlGateOn) {
            if (p->semStep != p->semPlGateStep) {
                p->semPlGateOn = 0;   /* the walk left the gated case */
            } else if (!p->semPlNew && sh1_anm_player_playback_end()) {
                if (sh1_dms_step_trace())
                    printf("[cutscene] step %d: the playback-end gate "
                           "PASSES (Player_AnimPlaybackStateGet() == "
                           "End) — PLAYER SetState %d fires\n",
                           p->semPlGateStep, p->semPlGateState);
                sem_setstate_apply(p, p->semPlGateStep, "PLAYER",
                                   p->semPlGateState);
                p->semPlGateOn = 0;
            }
        }
        /* (c) the WAIT (Event_WaitTimer — events_util.c:87-95: the
         * accumulator + the strict > test; incSubStep=FALSE advances the
         * MAIN step) */
        const Sh1DmsSemWait *w = sem_wait_at(p, step);
        if (w) {
            /* W137: in the engine's own units — sysStateStepData[1] +=
             * g_DeltaTimeRaw (136 a tick), `delay < elapsed` against the
             * truncated Q12 delay. Seconds ran every hold a tick short. */
            p->semWaitAcc += (double)DMS_DT_Q12(dt);
            if (p->semWaitAcc > floor(w->seconds * 4096.0 + 1e-3)) {
                p->semStep = step + 1;
                p->semWaitAcc = 0.0; p->semFadeAcc = p->semHoldAcc = 0.0;
                /* W190: the gated lock/unlock rows ride the crossing via
                 * sem_leave_step (the any-advance choke point — the top of
                 * this loop's next iteration or the post-walk leave fires
                 * them on this same tick; see sem_leave_step's own note).
                 */
                /* W148: the guard-site fire — the increment made
                 * steps[0] != N, so the body's guarded Start/Auto call
                 * runs on THIS tick (HSPTL3 21 / UFO5 12); the entry
                 * block skipped it while the wait was pending.
                 * W231: the same multi-row batch law as the entry fire
                 * above — EVERY non-Wait row at the step fires, in
                 * source order (no corpus step carries both a wait and
                 * two fades; the law is uniform with the entry block). */
                {
                    int firedAny = 0;
                    for (int i = 0; i < p->semFadesN; i++) {
                        const Sh1DmsSemFade *fw = &p->semFades[i];
                        if (fw->fnGroup != p->semFnIdx || fw->step != step)
                            continue;
                        if (fw->cmd == 1 /*ScreenFadeCmd_Wait*/)
                            continue;   /* the poll form never fires */
                        if (fw->timerGuardQ12 >= 0 &&
                            p->timerQ12 <= fw->timerGuardQ12)
                            continue;   /* the guard has not crossed yet */
                        if (getenv("FOGPOC_CUTTRACE"))
                            fprintf(stderr, "[cuttrace] step %d: fade fire "
                                    "(post-wait) cmd=%d out=%d type=%d "
                                    "tsQ12=%d\n", step, fw->cmd,
                                    fw->fadeOut, fw->fadeType,
                                    fw->timestepQ12);
                        sh1_cutscene_event_fade_cmd(1, fw->fadeOut,
                                                    fw->fadeType,
                                                    fw->timestepQ12);
                        firedAny = 1;
                    }
                    if (firedAny) {
                        p->semFadeAcc = -1.0;
                        fadeFiredNow = 1;
                    }
                }
                advanced = 1;  /* W152 */
                /* W136-T2: a message is live — Event_WaitTimer's
                 * increment (events_util.c:88-95) fired INSIDE the case
                 * body; the body's remaining calls below still run and
                 * the case's own `break` ends the tick (NURSE1 case 4's
                 * form, map7_s01_2.c:273-277): the message KEEPS
                 * displaying — the next case body (step 5's stepInc
                 * fall-through into step 6) runs NEXT tick and ticks the
                 * message exactly ONCE there. The old in-tick re-dispatch
                 * (4 -> 5 -> 6 within one walk call) ticked the message a
                 * SECOND time in the same game tick — the double-tick
                 * (displayLength +4, mapMsgTimer -2*dt, the timer row
                 * double-advancing) — the re-run law's own violation. */
            }
        }
        /* (d) the FADE COMPLETION (Event_ScreenFadeCmd — events_util.c:
         * 215-291). W148: the walk completes on the LIVE machine state
         * the engine polls — Wait-form: the case body's own call;
         * Auto-form: the sub-machine's leg 1 (sysStateSteps[2] == 1);
         * Start-form: only a sole-gate site reaches this poll (the
         * engine's direct Start NEVER advances MAIN — every other
         * Start row's step is owned by its stepInc/wait/msg/timer; the
         * poll here is the CAFE2 case-21 class, whose body falls into
         * the default clause, map0_s01_events.c:729-737). The fire tick
         * is skipped (Auto's leg 0 runs the dispatch; leg 1 polls on
         * the NEXT tick). A wait row at the step owns the hold (the
         * guard sites — the fire + advance ride (c)). fadeType 0/1
         * polls Screen_IsFadeNone/IsFadeFinished (the fadeOut pairing),
         * 2/3 the border None/Shown (events_util.c:276-291) — NEVER the
         * timestep-as-duration: fade.c:66-79 makes the timestep the
         * Q12-units/SECOND speed (duration = 1/timestep s; 0 = the
         * load-dependent Q12(3.0) default = 1/3 s — the pre-W148
         * `semFadeAcc >= timestepF` read it as seconds). W128-C: the
         * timer guard still gates the row (ENDC case 12,
         * map7_s03_3.c:7965-7971: the engine walks the 124->400 row
         * ~11.7 s BEFORE the guarded call arms past Q12(375.0f)).
         * W231: this poll KEEPS the FIRST row only (sem_fade_at) —
         * BOTH multi-fade steps (PARK fn2 case 2, AMUSE2B case 61)
         * carry their own SysWork_StateStepIncrement, which advances
         * the step the SAME tick the batch fires, so this poll never
         * sees them (fadeFiredNow also skips the fire tick itself); a
         * multi-row step that HELD would need the Wait-form row's own
         * poll law, which the corpus does not have. */
        const Sh1DmsSemFade *f = sem_fade_at(p, step);
        if (f && (f->timerGuardQ12 < 0 ||
                  p->timerQ12 > f->timerGuardQ12) &&
            !sem_wait_at(p, step) && !fadeFiredNow) {
            int done;
            if (f->fadeType < 2 /*ScreenFadeType_ScreenBorders*/)
                done = f->fadeOut ? sh1_screen_is_fade_finished()
                                  : sh1_screen_is_fade_none();
            else {
                /* e_CutsceneBorderState (cutscene_border.h:5-17, verbatim
                 * — the raster's own copy, sh1_raster.c:1623-1634; the
                 * unity order puts sh1_dms.c first, so the raw values):
                 * None = 1, Shown = Active+5 = 21 — the Wait branch's
                 * border pairing (events_util.c:283-288). */
                int st = sh1_cutscene_border_state();
                done = f->fadeOut ? (st == 21 /*Shown*/)
                                  : (st == 1 /*None*/);
            }
            if (done) {
                p->semStep = step + 1;
                p->semWaitAcc = 0.0; p->semFadeAcc = p->semHoldAcc = 0.0;
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] step %d: fade complete "
                            "(the live-state poll) — advance\n", step);
                advanced = 1;  /* W152 */
                /* W136-T2: the break law — the ScreenFadeCmd Wait-form's
                 * increment (events_util.c:276-291) ends the tick at the
                 * case's break while a message is live */
            }
        }
        /* (d2) W127: THE AUDIO-STREAMING GATE (Sd_AudioStreamingCheck —
         * the CD-XA drive state the drivers hold their exit steps on).
         * VERBATIM forms (the class pair the extraction derives):
         *   none     — the step advances when NO dialogue line streams
         *              (NURSE2 case 14, map7_s01_2.c:500 `if (streaming
         *              != None) break;` — the Lisa line plays OUT under
         *              the hold; AMUSE2 43 / ENDAA 13 / LAST3 31+36);
         *   playing  — the step advances when a line IS streaming (the
         *              LAST12 17/18 wait-for-start,
         *              map7_s03_3.c:5974/:5983; LAST3 32). The fire is
         *              synchronous in the PoC so the wait-for-start
         *              resolves on the fire's own next tick; a DATA-ONLY
         *              fire (no staged payload) never streams — the
         *              gate's never-stall law (the nominal 1.0 s hold)
         *              covers the engine's always-present CD. */
        const Sh1DmsSemAudioGate *ag = sem_agate_at(p, step);
        if (ag) {
            /* W166: THE EXACT LADDER — sh1_audio_dialogue_xa_check is
             * Sd_AudioStreamingCheck's twin (sd_call.c:151-186, the
             * xaAudioIdx/task-pool timeline: the sync set at the fire
             * :840, the stop Cleanup's clear :1127, EnableAudio's
             * re-set :968). The three gate classes are the
             * extraction's ADVANCE conditions, NOT one per engine
             * compare form — the SAME `!= XaPlaying` compare feeds
             * cls-2 AND cls-1 rows (the corpus census: `== None` x9,
             * `!= None` x9 — both advance when the drive idles; the
             * `== XaPlaying` COMPARE sites x4 — but only
             * map7_s03_3.c:5974/:5983 (LAST12 cases 17/18, the
             * wait-for-start rows) are step gates: map7_s01_2.c:2253
             * sits inside Map_WorldObjectsUpdate (:2209 — a
             * per-frame world-objects update, NOT a cutscene driver)
             * and map1_s04.c:263 is the sound test's elapsed-time
             * read (func_800CCA2C :198, `D_800CD774 == 2 && ==
             * XaPlaying` -> D_800CD770 += dt) — neither holds a
             * step, neither has an audioGate row; the `!= XaPlaying`
             * COMPARE sites x5 — but only ONE is the cls-2 ADVANCE
             * (LAST3 case 31, map7_s03_3.c:6319-6323 `if (!=
             * XaPlaying) increment`; the extraction's sole
             * notXaPlaying row): at three more the `!=` compare is
             * the BREAK condition and the step advances when ==
             * XaPlaying — LAST3 case 32 (:6326-6333 `if (!=
             * XaPlaying) { TimerAdvance; break; } increment`) and
             * UFO5 cases 7/18 (map6_s02_2.c:694-699/:776-782 `if
             * (!= XaPlaying) break; increment`) — the cls-1 rows,
             * extracted `playing`; the fifth (map1_s04.c:257-260)
             * is not a step gate at all — a `D_800CD774 = 2` state
             * write gated on `!= XaPlaying`, no audioGate row):
             *   cls 0 (none):         advance when the check == None
             *   cls 1 (playing):      advance when == XaPlaying
             *   cls 2 (notXaPlaying): advance when != XaPlaying (passes
             *                        at the stop Cleanup tick — the fire's
             *                        sync window CLOSES there, not at the
             *                        fire's own tick) */
            int chk = sh1_audio_dialogue_xa_check();
            int open = (ag->cls == 0) ? (chk == SH1_XA_CHK_NONE)
                    : (ag->cls == 1) ? (chk == SH1_XA_CHK_PLAYING)
                    :                   (chk != SH1_XA_CHK_PLAYING);
            if (open) {
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cutscene] step %d: the audio gate "
                            "opens (cls %d, check %d) — advance\n",
                            step, ag->cls, chk);
                p->semStep = step + 1;
                p->semWaitAcc = 0.0;
                p->semFadeAcc = p->semHoldAcc = 0.0;
                advanced = 1;      /* W152 */
            } else if (ag->cls == 1) {
                /* the wait-for-start's never-stall: a DATA-ONLY fire
                 * (no staged payload) never streams — the engine's
                 * always-present CD is not modelled; the nominal 1.0 s
                 * cap stays. */
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    advanced = 1;  /* W152 */
                }
            }
        }
        /* (e) the CROSSFADE (Bgm_CrossfadeToTrack — bgm_utils.c:24-64:
         * the sub-machine walks its own cases 0->1->2->3 — case 0
         * (the not-active branch: StepSet(1,3)) or the mute+SD_Call(23)
         * then Sd_BgmSet chain — the MAIN step advances at case 3
         * (`SysWork_StateStepIncrement(0)`, bgm_utils.c:62-64) after
         * the ~3 SUB-STEP TICKS; the practical duration is 4 DISPATCH
         * TICKS — W127/F8 replaced the old nominal 1.0 s hold with the
         * engine's own tick count; W214 re-keyed the counter to walk
         * TICKS (1 VSync each), not 4/30 s wall seconds). */
        if (sem_cross_in(p, step)) {
            /* W214 (V1-verified): the engine's crossfade is a TICK-COUNT
             * law — Bgm_CrossfadeToTrack (bgm_utils.c:24-64) is a
             * one-sub-step-per-call machine: a real track change walks
             * cases 0->1->2->3 = 4 separate EventCallback dispatches = 4
             * MainLoop iterations = 4 x 1 VSync in the cutscene domain
             * (game_main.c:258-263; the interval=2 grid is Gameplay-only,
             * game_sys_states.c:90). The old 4.0/30.0 wall constant was
             * EIGHT nominal 1-vblank ticks — 2x the engine's hold on the
             * live path (the W181 dump path's ~2 vb/tick cadence masked
             * it). The gate runs exactly once per walk call, so counting
             * iterations == counting ticks; the existing reset sites
             * (advance, the segment/fn hand-offs, sem_reset, scrub) all
             * re-arm the counter. (Case 2 can stall past 4 while a MIDI
             * channel task drains and the entry gate holds during XA
             * streaming — 4 is the full-path floor, the nominal law.) */
            p->semCrossAcc += 1.0;
            if (p->semCrossAcc >= 4.0) {
                p->semStep = step + 1;
                p->semWaitAcc = p->semFadeAcc = p->semCrossAcc = p->semHoldAcc = 0.0;
    p->semCountAcc = 0.0; p->semCountStep = -1; p->semCountFn = -1;
                advanced = 1;  /* W152 */  /* W136-T2: the break law */
            }
        }
        /* (f0) W156-D: THE COUNTER STAGE — the bespoke static the
         * guard tests accrues g_DeltaTime INSIDE the case body every
         * tick, and the branch fires at the guard's Q12 threshold:
         * HSPTL2 case 8, map3_s06_2.c:224-231
         * `D_800D2734 += g_DeltaTime; if (D_800D2734 > Q12(2.0f) &&
         * steps[0] == 8) SysWork_StateStepSet(0, 9);` (the accrual is
         * the case's own — the walk had NO advance at 8 and the timer
         * row at the step defeated the rowless fallback: the cutscene
         * stalled forever); UFO5 case 10, map6_s02_2.c:514-521 — the
         * accrual rides the post-switch block map6_s02_2.c:572-576
         * (steps 10/12/13)
         * and the flags-FALSE default takes the flag469-else branch to
         * 11 after the 8.0 s hold. The accrual runs in the engine's raw
         * Q12 dt (the same DMS_DT_Q12 law the waits run), the test is
         * the engine's strict >, and the fire is the W127 jump law
         * (the re-point + the accumulator resets + the tick ends at the
         * case's own break). The accumulator re-arms on the (step, fn)
         * pair — the corpus's counter steps are linear, never
         * re-entered. */
        for (int i = 0; i < p->semJumpsN; i++) {
            if (p->semJumps[i].guard != 5) continue;
            if (p->semJumps[i].fnGroup != p->semFnIdx) continue;
            if (p->semJumps[i].step != step) continue;
            if (p->semCountStep != step || p->semCountFn != p->semFnIdx) {
                p->semCountStep = step;
                p->semCountFn = p->semFnIdx;
                p->semCountAcc = 0.0;
            }
            p->semCountAcc += (double)DMS_DT_Q12(dt);
            if (p->semCountAcc > (double)p->semJumps[i].holdQ12) {
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] step %d: the counter "
                            "crossed %d (Q12) -> StateStepSet -> %d "
                            "(W156-D — the bespoke static's own "
                            "threshold)\n", step,
                            p->semJumps[i].holdQ12,
                            p->semJumps[i].target);
                p->semStep = p->semJumps[i].target;
                p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                p->semCountStep = -1; p->semCountFn = -1;
                return;   /* the engine's tick ends at the case's break */
            }
            break;   /* one counter row per step owns the hold */
        }
        /* (f) the ROWLESS step — no gate of any extracted kind: the
         * engine's own bespoke condition (CAFE's case 12 `if (timer ==
         * Q12(48.0f) && D_800DE251 == 2) StateStepSet(0, 13)` — a
         * conditional jump on an UN-EXTRACTED flag) advances it; the
         * extraction carries no row for it (the W123 follow-up: the
         * conditional-set + the shared-body row attribution — the CAFE
         * 11/12/13 shared timer row currently attributes to 13 only).
         * The documented fallback: a nominal 1.0 s hold then the
         * advance — the walk never stalls (the old form held forever:
         * CAFE/LAST3's rowsless steps froze the timeline and the XA
         * rows past them never fired). */
        {
            int anyRow = 0;
            for (int i = 0; i < p->semMsgsN && !anyRow; i++)
                if (p->semMsgs[i].fnGroup == p->semFnIdx &&
                    p->semMsgs[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semTimersN && !anyRow; i++)
                if (p->semTimers[i].fnGroup == p->semFnIdx &&
                    p->semTimers[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semAnimTimersN && !anyRow; i++)
                if (p->semAnimTimers[i].fnGroup == p->semFnIdx &&
                    p->semAnimTimers[i].step == step) anyRow = 1;
                /* W187: an animTimer row owns its step's hold — the
                 * rowless 1.0 s fallback must never race the clock */
            for (int i = 0; i < p->semWaitsN && !anyRow; i++)
                if (p->semWaits[i].fnGroup == p->semFnIdx &&
                    p->semWaits[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semFadesN && !anyRow; i++)
                if (p->semFades[i].fnGroup == p->semFnIdx &&
                    p->semFades[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semStatesN && !anyRow; i++)
                if (p->semStates[i].fnGroup == p->semFnIdx &&
                    p->semStates[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semSpawnsN && !anyRow; i++)
                if (!p->semSpawns[i].rosterShared &&
                    p->semSpawns[i].fnGroup == p->semFnIdx &&
                    p->semSpawns[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semSfxN && !anyRow; i++)
                if (p->semSfx[i].fnGroup == p->semFnIdx &&
                    p->semSfx[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semAwaitsN && !anyRow; i++)
                if (p->semAwaits[i].fnGroup == p->semFnIdx &&
                    p->semAwaits[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semTimerC6N && !anyRow; i++)
                if (p->semTimerC6[i].fnGroup == p->semFnIdx &&
                    p->semTimerC6[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semTimerSetsN && !anyRow; i++)
                if (p->semTimerSets[i].fnGroup == p->semFnIdx &&
                    p->semTimerSets[i].step == step) anyRow = 1;
            if (p->semAGatesN > 0 && sem_agate_at(p, step))
                anyRow = 1;    /* W127: the audio gate owns the hold */
            for (int i = 0; i < p->semJumpsN && !anyRow; i++)
                if (p->semJumps[i].guard >= 5 &&
                    p->semJumps[i].fnGroup == p->semFnIdx &&
                    p->semJumps[i].step == step)
                    anyRow = 1;    /* W156-D: the counter row owns the
                                    * hold — the rowless fallback must
                                    * never race the threshold (UFO5
                                    * case 10 is otherwise rowless and
                                    * the 1.0 s fallback would fire
                                    * 7 s early) */
            if (!anyRow &&
                sem_step_in(p, p->semStepInc, p->semStepIncN, step))
                anyRow = 1;    /* W152-stepInc-move: a stepInc case body
                                * is the increment itself — not rowless */
            if (!anyRow && !sem_cross_in(p, step)) {
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    advanced = 1;  /* W152 */  /* W136-T2: the break law */
                }
            }
        }
        /* W148: THE E7380 TAIL FEED — the engine's OWN fn tail (map7_s03_
         * 3.c:7196-7220): `if (D_800F4820 != 0) { func_800D7EF0(); if
         * (D_800F4820) { ptr = D_800ED8B0[g_SysWork.sysStateSteps[0]];
         * ... } }` runs EVERY TICK after the case body, indexing the
         * god-fx dolly row by the CURRENT step (rows 6-11 carry the
         * overlay — D_800CC5C8). The old port armed the family ONCE at
         * the case-5 hook and g_lnEpilogueStep stayed 5 forever: the
         * rows 6-11 (the god's birth static) NEVER walked. The feed:
         * LAST5 fn1 (func_800E7380) at steps >= 5 (D_800F4820 armed at
         * case 5 :7139, never cleared inside the fn) hands the CURRENT
         * step to the lightning module's own tail every tick (W231:
         * this call is the ONE setter of the module's dolly feed gate
         * g_lnDollyFeedOn — the E7380-tail-only law; the E62CC arm
         * path arms the family WITHOUT the feed). Past the walk END
         * the family SURVIVES (the W220 law — sem_end resets nothing);
         * the engine's own stand-downs are the LATER fns' clauses
         * (func_800E3D18 case 2, map7_s03_3.c:5615-5637:
         * D_800F4820 = 0 (:5630) + Sd_SfxStop(Sfx_Unk1688/1689/1690)
         * + the default's SysState_Gameplay/flag 587 (the fn1
         * default's D_800F4805++ is what hands the master there; the
         * END-family interleaved machines carry their own stand-downs
         * at :7539/:7592/:7781 — func_800E787C's case 31/default and
         * func_800E86BC's, the ENDAB/ENDBB boots' own, never LAST5's)
         * — plus W231's LAST4 case-0 clear + the map-boot reset. */
        if (!strcmp(p->semSegDms, "LAST5") && p->semFnIdx == 1 &&
                p->semStep >= 5) {
            sh1_lightning_epilogue(1, p->semStep);
            if (p->semEpiStep != p->semStep) {
                p->semEpiStep = p->semStep;
                LOG_DBG("[cutscene] step %d: D_800ED8B0[%d] — the god-fx "
                       "dolly row walks the epilogue static family "
                       "(map7_s03_3.c:7196-7220: D_800F4820 != 0 -> the "
                       "per-step row; rows 6-11 carry D_800CC5C8)\n",
                       p->semStep, p->semStep);
            }
        }
        /* W233 (W227's blueprint): THE E62CC STORM FEED — the LAST5
         * epilogue feed's mirror: func_800E62CC's own tail
         * (map7_s03_3.c:6935-7006 — the D_800F4824 weather machine, the
         * D_800F4830 bolt gate, the D_800ED7E0[step] row walk) runs EVERY
         * TICK after the case body while D_800F4820 != 0, reading the
         * LIVE step + the cutscene timer; the port's tail lives in
         * sh1_lightning.c (ln_storm_tail) and consumes this pure state
         * store once per lightning tick (double-calls on falls-ticks are
         * harmless). Steps < 11 need no feed (the gate is off — the
         * case-0 act-4 clear holds it until the case-11 arm). The
         * stand-down is the walk END's sh1_lightning_reset (the engine
         * never clears D_800F4820 inside E62CC — the W220 law). The
         * one-tick arm skew (the feed sits before the W152 stepInc
         * block, so the arm tick stores step 11) is documented in the
         * sh1_lightning.c W233 note. */
        if (!strcmp(p->semSegDms, "LAST4") && p->semFnIdx == 0 &&
                p->semStep >= 11) {
            sh1_lightning_storm(1, p->semStep, p->timerQ12);
        }
        /* W152-stepInc-move: the immediate fall-through
         * (SysWork_StateStepIncrement(0)) — the TRAILING statement of
         * the engine's case body, after every gate above (the decomp's
         * case order: msg/effects ... increment, e.g. map6_s04_2.c:
         * 2954-2965 case 33 msg at :2955, increment at :2963, fall
         * into case 34). W127: a step carrying an AUDIO GATE owns its
         * own advance (`if (Sd_AudioStreamingCheck() != None) break;
         * SysWork_StateStepIncrement(0);` — NURSE2 case 14,
         * map7_s01_2.c:500-505): the increment is GATED, the guard
         * stays. No local `continue` — the W152 tick-boundary block
         * below applies the fall/break law (falls-1: the next case
         * runs THIS tick; falls-0: the case's own break ends it). */
        if (!sem_agate_at(p, step) &&
            sem_step_in(p, p->semStepInc, p->semStepIncN, step)) {
            p->semStep = step + 1;
            p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
            advanced = 1;      /* W152 — the bottom block applies the
                                * fall/break law */
        }
        /* W152: THE TICK-BOUNDARY LAW — the advance fired by any gate
         * above ends the tick here UNLESS the case leaves the switch by
         * FALL-THROUGH: the engine's switch runs the next sequential
         * case body in the SAME tick (no `break` = the fall), so a
         * falls-1 step CONTINUES the loop. A falls-0 case (its own
         * `break`) ends the tick — with a message live that is the
         * W136-T2 law (the body ran its full per-tick law — msg + timer
         * + wait in the ONE tick, map7_s01_2.c:273-277 — and the next
         * case body runs on the NEXT walk call); with no message the
         * gates below (b)-(f) still ran this tick. A missing falls row
         * falls back to the old msgLive rule (the conservative
         * default). */
        if (advanced) {
            int falls = sem_falls_at(p, step);
            /* W224: the falls<0 leg is the OLD `if (!msgLive) continue;`
             * law VERBATIM (the W136-T2 break law the eight firing gates
             * carried before W152 folded them into this boundary: no
             * message live -> the fast-forward re-dispatch; a message
             * live -> the case's own break ends the tick — the in-tick
             * re-dispatch would double-tick the message at a chained
             * msg-carrying step, map7_s01_2.c:273-277). The W152 fold
             * wrote `msgLive` — the inverted leg: a live message
             * re-dispatched and a quiet tick returned, backwards on
             * both sides. Reached only on the falls-absent route (an
             * old-vintage pre-W152 GLB embed, the documented supported
             * class at :5114 — the compiled corpus is 100% falls-
             * covered and the current embeds carry the family). */
            int contOnAdv = (falls < 0) ? !msgLive : falls;
            if (contOnAdv) continue;
        }
        /* no gate completed this tick — the step HOLDS (the engine's
         * steady state: the case runs its per-tick effects).
         * W136-T2: this return is ALSO the case's own `break` — a tick on
         * which a gate FIRED while a message is live ends HERE: the body
         * ran its full per-tick law (msg + timer + wait in the ONE tick,
         * map7_s01_2.c:273-277) and the NEXT case body runs on the NEXT
         * walk call (the engine's switch re-dispatch on the incremented
         * steps[0], game.h:448-468). */
        return;
    }
    /* the guard: a >64-step chain in one tick (a hostile embed) — treat
     * as the end (the honest bound) */
    sem_end(p);
}

/* one game tick (dt seconds — 1/30 in lockstep; 0 = hold, the paused/scrub
 * path): the engine's own accumulation + the MIN(timer, end) clamp. */
static void sh1_dms_player_step(Sh1DmsPlayer *p, double dt) {
    if (dt <= 0.0) return;                 /* Anim_TimestepGet: unlocked only */
    int32_t dtQ12 = DMS_DT_Q12(dt);
    /* W116-DIAG (the W115-B BLISA diagnosis): the per-tick timer trace —
     * the last row before a --shot's render is the frame the shot actually
     * sampled (the A/B gate's window arithmetic rides on it). */
    {
        static int s_timTraceOn = -1;
        if (s_timTraceOn < 0)
            s_timTraceOn = getenv("FOGPOC_TIMTRACE") ? 1 : 0;
        if (s_timTraceOn)
            fprintf(stderr, "[TIM] before=%0.3f tabRow=%d glbRow=%d\n",
                    (double)p->timerQ12 / 4096.0, p->tabRow, p->glbRow);
    }
    /* W101/A1-F1 (MAJOR): the timeline END is the LAST keyframe index
     * (totalFrames - 1), never totalFrames — the engine's own exit law
     * (map0_s00_2.c:162's Q12(72.0) on OPEN's 73 frames; CAFE's last
     * table row caps at 308 = 309 - 1). The old totalFrames cap left
     * the whole final window (end-1, end) inside the sampler's Ending
     * state, whose alpha law is Q12_FRACT(time) + Q12(1.0) (dms.c:247)
     * — alpha up to 2.0: every bone's matrix elements extrapolate a
     * FULL keyframe-step PAST the final keyframe (limbs overshooting
     * opposite the final pose), then snap back to it at the ended
     * tick. The engine never samples there — the drivers cap the timer
     * at the last index and hold alpha exactly 1.0. */
    int32_t end = DMS_Q12(p->dms.totalFrames > 0 ? p->dms.totalFrames - 1 : 0);
    int32_t rate = p->rateQ12, cap = end;
    int32_t dEnd = end;    /* the END the `ended` flag keys on          */
    int      tabWalk = 0;   /* the W101 table schedule owns the timer */
    /* W122-A4: THE DRIVER-SEMANTICS WALK — when the embed carries the
     * W122 fields (msgs/charaStates/timerSteps/...), the walk OWNS the
     * step machine + the timer + the `ended` flag (the engine's own
     * switch replay, message-gated — the audioCmds dialogue fires on each
     * message Finish). The walk fires the anim statuses at their steps too
     * (sem_setstate_apply). The old timer-row walks
     * (the compiled driver / the GLB rows / the generated tables) stand
     * down — they are the no-semantics fallback. */
    int semWalk = (p->semMsgsN > 0 || p->semTimersN > 0 ||
                   p->semAnimTimersN > 0 || p->semStatesN > 0);
    if (semWalk) {
        sh1_dms_sem_walk(p, dt);
        if (!p->ended)
            sem_leave_step(p);   /* a body that broke after advancing */
        /* W128-C: THE GLB ROW CURSOR under the semantics walk — the walk
         * owns the timer law now, but the [TIM] audit trace's glbRow
         * (the dms_timer_law gate's row lens) must still name the row the
         * walk is IN: the semantics row at the CURRENT step (the same
         * (from, cap, rate) triples the embed's rows[] were generated
         * from — tools/gen_cutscene_drivers.py's consecutive-duplicates
         * collapse). The cursor advances MONOTONELY (a backward step —
         * the viewer's scrub — re-derives it from scratch): the first
         * embed row at-or-past the cursor matching the walk row's own
         * triple (NURSE2's three (101,152) twins: the walk's 9/11/13
         * rows walk the cursor 4 -> 5 -> 6, never back to 4). A step
         * with no timer row leaves the cursor (the tab walk's own
         * between-rows hold). */
        if (p->glbRows && p->glbRowCount > 0) {
            const Sh1DmsSemTimer *t = NULL;
            for (int i = 0; i < p->semTimersN; i++)
                if (p->semTimers[i].fnGroup == p->semFnIdx &&
                    p->semTimers[i].step == p->semStep) {
                    t = &p->semTimers[i];
                    break;
                }
            if (t) {
                int c = p->glbRow;
                if (c < 0 || c >= p->glbRowCount) c = 0;
                int found = -1;
                for (int i = c; i < p->glbRowCount; i++)
                    if (p->glbRows[i].fromQ12 == t->fromQ12 &&
                        p->glbRows[i].capQ12 == t->capQ12 &&
                        p->glbRows[i].rateQ12 == t->rateQ12) {
                        found = i;
                        break;
                    }
                if (found < 0) {
                    /* the scrub's backward re-derive (a fresh scan) */
                    for (int i = 0; i < p->glbRowCount; i++)
                        if (p->glbRows[i].fromQ12 == t->fromQ12 &&
                            p->glbRows[i].capQ12 == t->capQ12 &&
                            p->glbRows[i].rateQ12 == t->rateQ12) {
                            found = i;
                            break;
                        }
                }
                if (found >= 0) p->glbRow = found;
            }
        }
        /* W123/E1-b: NO totalFrames clamp under the semantics walk —
         * the engine's timer law (Event_CutsceneTimerAdvance.h) has NO
         * DMS-length bound: the driver's own (startTime, endTime) rows
         * own the timeline and the DMS camera playback is INDEPENDENT
         * (a short-camera DMS — PARK's 19 frames vs its driver's 100+
         * timer units — must not kill the walk: the W122 form clamped
         * the timer at totalFrames-1 and the walk never left step 0,
         * the charaStates/sfxCalls at the later steps never fired).
         * The walk's own timerSteps + the stepReset END own the bound.
         * W134-W2a/2: the negative clamp now keys on the NO_VALUE
         * sentinel — a RAW "NO_VALUE" timerSet (semDmsOff) leaves the
         * timer at -1 (the DMS-off window, A1 §6 D-10: the per-tick body
         * gates on g_Cutscene_Timer >= 0, map0_s00_2.c:227 — the
         * samplers freeze at the last sample, NEVER floored to 0); any
         * other negative (a hostile scrub) still floors. */
        if (p->timerQ12 < 0 && !p->semDmsOff) p->timerQ12 = 0;
        p->semDmsOff = (p->timerQ12 < 0);   /* any negative = the off
                                              * window; a >= 0 value (a
                                              * floor clamp-up, a later
                                              * timerSet) ends it */
    } else if (p->driver) {
        /* W96/B3-F2: the ported event-step rate schedule — the driver's
         * own PER-STEP law (map0_s00_2.c:142 `MIN(timer + dt*Q12(10.0),
         * Q12(22.0))`, :154 cap 26.0, :162-177 cap 72.0): the row is
         * re-derived from the timer every tick (scrub-safe, monotone
         * forward), and the cap is the ROW'S OWN — the engine's MIN
         * clamps at EACH step boundary exactly, not at the script's final
         * cap (the old last-row-cap form overshot each boundary by up to
         * one tick's increment and left a permanent timer offset). */
        int row = sh1_dms_driver_row(p, p->timerQ12);
        if (row >= 0) {
            rate = p->driver->rates[row].rateQ12;
            cap  = p->driver->rates[row].capQ12;
            if (cap > end) cap = end;
            p->driverRow = row;
        }
        /* B3-F1 + W99-F2: the END of a driver cutscene — the engine's
         * own exit walk (map0_s00_2.c:178-235): `if (g_Cutscene_Timer >=
         * Q12(72.0f)) SysWork_StateStepIncrement(0)` walks into the
         * TRAILING states 11-13 — WaitTimer(1.5) + DisplayMapMsg(19) +
         * WaitTimer(1.0) — BEFORE the default-step release (timer =
         * NO_VALUE + the letterbox FadeOut + the light restore). The old
         * form fired `ended` the tick the timer clamped at 72: the
         * letterbox retract + the light restore landed ~2.5-3 s EARLY
         * and the terminal message never displayed. With the W99
         * sub-machine (below), dEnd gates the TIMER clamp only; `ended`
         * fires from the phase walk. */
        dEnd = p->driver->rates[p->driver->rateCount - 1].capQ12;
        if (dEnd > end) dEnd = end;
    } else if (p->glbRows) {
        /* W114-R2 + W118-P0: the GLB-EMBEDDED table schedule — the room
         * GLB's own rows walked with the IDENTICAL verbatim law of the
         * compiled branch (the same source data, the same
         * Event_CutsceneTimerAdvance clampToEnd/autoAdvance flags + the
         * concurrent Event_WaitTimer exit via sh1_dms_tab_law's overlay
         * — keyed on the file's base name, one overlay serves both
         * walks); the cursor is glbRow, the rate ladder scale applies
         * the same, and the LAST row's cap is the exit. */
        char base[64];
        dms_base_name(p->dms.path, base, sizeof(base));
        sh1_dms_tab_row_step(p, p->glbRows, p->glbRowCount, &p->glbRow,
                             base, dt, dtQ12);
        dEnd = p->glbRows[p->glbRowCount - 1].capQ12;
        if (dEnd > end) dEnd = end;
        tabWalk = 1;
    } else if (p->tabIdx >= 0) {
        /* W101 + W118-P0: the generated table schedule — the file's OWN
         * decomp-proven rows (room_cutscene_table.json's rates, one row
         * per distinct timer law in state-machine order), walked by the
         * VERBATIM per-row law (sh1_dms_tab_row_step: the floor
         * clamp-up without an advance that tick, the advance, the cap
         * with clampToEnd/autoAdvance flags, and the concurrent
         * Event_WaitTimer exit — the overlay carries the engine's own
         * per-case flags; the standing (clamp, advance) default for the
         * files without overlay rows, exactly the pre-W118 behavior for
         * the contiguous-row and the re-assignment classes). The LAST
         * row's cap is the driver's own exit point (CAFE 308
         * = totalFrames-1, the A1-F1 law). */
        const Sh1DmsTabFile *tf = &k_dmsTabFiles[p->tabIdx];
        char base[64];
        dms_base_name(p->dms.path, base, sizeof(base));
        sh1_dms_tab_row_step(p, &k_dmsTabRows[tf->first], tf->count,
                             &p->tabRow, base, dt, dtQ12);
        dEnd = k_dmsTabRows[tf->first + tf->count - 1].capQ12;
        if (dEnd > end) dEnd = end;
        tabWalk = 1;
    }
    /* W101: the runtime rate ladder's SCALE on the active law (the old
     * rateQ12 ladder write was a silent no-op under any attached driver
     * or table — the row rate overrode it every tick; A1-F3/A2-F3).
     * W122-A4: under the semantics walk the timer advanced INSIDE the
     * walk (the per-step verbatim law) — this block stands down. */
    if (!tabWalk && !semWalk) {
        rate = DMS_Q12_MULT_PRECISE(rate, p->rateScaleQ12);
        p->timerQ12 += DMS_Q12_MULT_PRECISE(dtQ12, rate);
        if (p->timerQ12 >= cap) p->timerQ12 = cap;
        if (p->timerQ12 >= dEnd) p->timerQ12 = dEnd;
    }
    if (p->timerQ12 < 0 && !p->semDmsOff) p->timerQ12 = 0;
    p->semDmsOff = (p->timerQ12 < 0);   /* the sentinel's window law */

    /* W118-P1a: the driver's NPC SetState rows — the LAST row whose
     * atQ12 <= timer is the ACTIVE state (the engine's case body runs
     * once at its state step; the edge-triggered CHANGE fires the write
     * — Model_AnimStatusSet's own one-shot stateStep==0 guard, model.h:
     * 146-150). A backward timer (the viewer's scrub) re-arms the
     * latch so a replay re-fires the earlier row (the engine is linear
     * — no scrub; the PoC viewer's documented semantics).
     * W123/E1: under the semantics walk this table STANDS DOWN — the
     * walk fires the charaStates through the controller map (the SAME
     * statuses, the same one-shot law); both firing would double-write
     * the same status (harmless today, but the walk is the sole
     * authority — the same law as the audio's double-fire fix). The
     * table remains the NO-SEMANTICS fallback (the pre-W122 embeds). */
    if (!semWalk) {
        char base[64];
        dms_base_name(p->dms.path, base, sizeof(base));
        const Sh1DmsNpcSetState *npcRows = NULL;
        int npcCount = 0, npcFirst = 0;
        for (int i = 0; k_dmsNpcSetStateFiles[i].file; i++)
            if (!strcmp(k_dmsNpcSetStateFiles[i].file, base)) {
                /* W134-W2a/5: the generated table — the rows ride the
                 * flat pool (first/count), each {atQ12, npc, state}
                 * with the RAW control state; the slot resolves through
                 * the roster's own n-th non-player entry + the state
                 * through the controller tables below */
                npcFirst = k_dmsNpcSetStateFiles[i].first;
                npcRows = &k_dmsNpcSetStateRows[npcFirst];
                npcCount = k_dmsNpcSetStateFiles[i].count;
                break;
            }
        if (npcRows) {
            if (p->timerQ12 < p->lastTimerQ12) p->npcAnimRow = -1;
            p->lastTimerQ12 = p->timerQ12;
            int row = -1;
            for (int i = 0; i < npcCount; i++)
                if (p->timerQ12 >= npcRows[i].atQ12) row = i;
            if (row >= 0 && row != p->npcAnimRow) {
                /* the slot -> chara resolution (the roster's n-th
                 * non-player entry — the pre-W127 fallback law) + the
                 * raw control state -> the packed ANIM_STATUS through
                 * the controller map (k_npcStateMap FIRST, then the
                 * W130 enemy supplement — sem_setstate_apply's twin) */
                const char *chara = NULL;
                {
                    char roster[17][5];
                    int n = sh1_dms_chara_roster(p, roster, 16);
                    int npcSeen = -1;
                    for (int r = 0; r < n && npcSeen < npcRows[row].npc;
                         r++) {
                        const char *c = sh1_anm_dms_chara_name(roster[r]);
                        if (!c || !strcmp(c, "Harry")) continue;
                        npcSeen++;
                        if (npcSeen == npcRows[row].npc) chara = c;
                    }
                }
                int mapped = -1;
                const char *cite = NULL;
                if (chara) {
                    for (int t = 0; t < K_NPC_STATE_MAP_N; t++)
                        if (!strcmp(k_npcStateMap[t].chara, chara) &&
                            k_npcStateMap[t].control == npcRows[row].state) {
                            mapped = k_npcStateMap[t].status;
                            cite = k_npcStateMap[t].cite;
                            break;
                        }
                    if (mapped < 0)
                        for (int t = 0; t < K_NPC_ENEMY_STATE_MAP_N; t++)
                            if (!strcmp(k_npcEnemyStateMap[t].chara, chara) &&
                                k_npcEnemyStateMap[t].control ==
                                npcRows[row].state) {
                                mapped = k_npcEnemyStateMap[t].status;
                                cite = k_npcEnemyStateMap[t].cite;
                                break;
                            }
                }
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] NPC anim row %d fires at "
                            "timer=%0.2f -> NPC%d SetState %d (chara %s, "
                            "status %d)\n", row,
                            (double)p->timerQ12 / 4096.0, npcRows[row].npc,
                            npcRows[row].state, chara ? chara : "?",
                            mapped);
                if (sh1_dms_step_trace()) printf("[cutscene] t=%.2f: NPC%d SetState %d (the "
                       "generated npcSetState row — %s%s%s)\n",
                       (double)p->timerQ12 / 4096.0, npcRows[row].npc,
                       npcRows[row].state,
                       chara ? chara : "no attributed chara",
                       mapped >= 0 ? "; the controller map fires [" :
                       (chara ? "; NO controller map row (the honest "
                        "no-map)" : ""),
                       mapped >= 0 ? (cite ? cite : "") : "");
                if (mapped >= 0 && chara)
                    sh1_anm_npc_set_status_seed(chara, mapped, npc_state_map_seed_from(chara, npcRows[row].state));
                else if (chara)
                    LOG_WARN("[cutscene] NPC%d (%s) SetState %d: no "
                            "controller-map row (k_npcStateMap + the W130 "
                            "supplement) — the print-only law\n",
                            npcRows[row].npc, chara, npcRows[row].state);
                p->npcAnimRow = row;
            }
        }
    }

    /* W99-F2: the OPENING sub-state machine (map0_s00_2.c's EventStates
     * 7..13 — the message-gated walk + the terminal holds). Runs only
     * for drivers that carry the schedule (msgState7 != NULL); the
     * timer law above is UNCHANGED by it (the engine's states 7-10 all
     * run the same MIN(timer + dt*4, 72) line — the rate rows are the
     * exact timer law; the sub-machine only gates the terminal
     * release + the message windows). dt > 0 (checked at entry).
     * W122-A4: under the semantics walk the sub-machine STANDS DOWN —
     * the walk replays the same message-gated states from the embed's
     * own rows (the no-semantics fallback keeps this compiled form). */
    if (!semWalk && p->driver && p->driver->msgState7) {
        const Sh1DmsDriver *dr = p->driver;
        /* W183-F5 (front 5 of the W182 sweep): THE TRACE SURFACE. The
         * W99 sub-machine IS a driver-semantics-class walk — it replays
         * the engine's own EventStates machine (map0_s00_2.c:104-235,
         * the switch over sysStateSteps[0]) — but the FOGPOC_STEPTRACE
         * emission lived ONLY inside sh1_dms_sem_walk (sh1_dms.c's loop
         * top), so the one driver the generator skips (OPEN — the
         * hand-written s_openDriver sub-machine here) had ZERO steptrace
         * rows: the sweep measured an empty surface for a walk that
         * completes. The row below is the same per-tick surface the
         * semantics walk emits, on this walk's own axes:
         *   step  — the engine's sysStateSteps[0] as the tick dispatches
         *           it (the est mapping: phase 0 -> the standing timer
         *           row 4/6/7, phases 7..13 -> themselves; -1 on the SKIP
         *           tick, the SysWork_StateStepReset NO_VALUE sentinel
         *           that dispatches the DEFAULT clause the same tick);
         *   fn    — 0 (the single fn; the no-semantics walk has no
         *           fn-group axis);
         *   msgIdx — the ACTIVE message's row (semMsgIdx, the same
         *           field's documented meaning; the sub-machine's
         *           DisplayMapMsg rows are MAP0_S00 map_msgs.inc 15/16/
         *           19 — set at the phase entries below, cleared at the
         *           message-finish advance, the statics-clear law
         *           map_msg.c:308);
         *   audioIdx — -1 (the plain Event_DisplayMapMsg(false, ...)
         *           form carries no audioCmds cursor, map0_s00_2.c:163/
         *           :173/:189; the W157 census: OPEN's lone Sd_SfxPlay
         *           site :116 is the unported direct row class).
         * The post-END silence mirrors the semantics walk (the ended
         * return at its top): wasEnded latches the tick-top liveness so
         * the release tick prints its final row and the ticks after the
         * latched end print nothing (the walk is over — the [cuttrace]
         * surface below keeps its per-tick form for the deep audits). */
        const int wasEnded = p->ended;
        /* W135-A1: OPEN's SKIP GATE — map0_s00_2.c:95-102: `if (Pad_
         * ButtonClickedBind(skip) && steps[0] >= EventState_3 &&
         * steps[0] < EventState_13) { skip = true; SysWork_State-
         * StepReset(); }` — the RESET form: steps[0] = NO_VALUE ->
         * the switch's DEFAULT clause (game.h:506-514) runs the same
         * tick (the sub-machine's phase 99 = the default-step
         * release). The port's OPEN walk models the engine's states
         * 2..13 (the rate rows 4/6/7-10 + the phase machine 7..13):
         * the effective state maps phase 0 -> the standing timer row
         * (4 at t<22, 6 at t<26, 7 past), phases 7..13 -> their own
         * engine numbers, 99 -> 13 (out of the window). semSkipUsed
         * latches the skip bool the DEFAULT clause's unfreeze variant
         * reads (map0_s00_2.c:199-215 — the sem_end print + the test
         * seam). */
        int est;
        {
            est = (p->drvPhase >= 7 && p->drvPhase <= 13) ?
                      p->drvPhase :
                      (p->drvPhase == 99 ? 13 :
                       (p->timerQ12 < DMS_Q12(22.0) ? 4 :
                        (p->timerQ12 < DMS_Q12(26.0) ? 6 : 7)));
            if (sem_skip_clicked_at(p, est) && est >= 3 && est < 13) {
                LOG_INFO("[cutscene] the OPEN walk's effective state %d: the SKIP gate -> skip=true -> SysWork_StateStepReset()\n", est);
                if (sh1_log_verbose())
                LOG_INFO("  (the NO_VALUE default-clause sentinel, map0_s00_2.c:95-102)\n");
                /* the DEFAULT clause the same tick — the unfreeze
                 * VARIANT the skip bool steers (map0_s00_2.c:199-215):
                 * Unfreeze(true) + the early ScreenFadeCmd when the
                 * fade finished (the engine's own skip path) */
                LOG_INFO("[cutscene] the END: Player_ControlUnfreeze(true) + SysWork_StateSetNext(SysState_Gameplay); Screen_IsFadeFinished() -> the early ScreenFadeCmd (the SKIP variant)\n");
                if (sh1_log_verbose())
                LOG_INFO("  (map0_s00_2.c:202 — the Idle reset; player.c:295-320 stands the actor up at kf 503)\n");
                p->semSkipUsed = 1;
                p->drvPhase = 99;        /* the default-step release */
                p->phaseWait = 0.0;
                p->ended = 1;             /* timer = NO_VALUE + the
                                           * border retract + the light
                                           * restore (the ended
                                           * consumers) */
                /* W192: the default clause's OWN Chara_Spawn — the
                 * engine's `default:` body fires ProcessLoads + the
                 * Cheryl spawn AFTER the skip/natural if-else, on BOTH
                 * paths (map0_s00_2.c:221-222: the call sits outside
                 * the if(skip)/else — the SKIP variant spawns her
                 * too). The -1 rows the attach staged fire here. */
                sem_default_spawn_rows(p);
            }
        }
        /* W183-F5: the per-tick steptrace row (the comment block above).
         * A drvPhase of 99 HERE is freshly set by the SKIP gate this
         * tick (a pre-existing 99 has wasEnded latched) — the engine's
         * steps[0] = NO_VALUE = -1 for exactly that tick. */
        {
            static int s_stepTraceOn = -1;
            if (s_stepTraceOn < 0)
                s_stepTraceOn = getenv("FOGPOC_STEPTRACE") ? 1 : 0;
            if (s_stepTraceOn && !wasEnded)
                fprintf(stderr, "[steptrace] step=%d fn=0 timer=%0.2f "
                        "msgIdx=%d audioIdx=-1\n",
                        (p->drvPhase == 99) ? -1 : est,
                        (double)p->timerQ12 / 4096.0, p->semMsgIdx);
        }
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] t=%0.3f timer=%0.2f phase=%d wait=%0.2f "
                    "msg(active=%d len=%d timerQ=%d roll=%d fin=%d) ended=%d\n",
                    (double)p->timerQ12 / 4096.0 * (p->driverRow >= 0 ?
                        (double)p->driver->rates[p->driverRow].rateQ12 / 4096.0 : 1.0),
                    (double)p->timerQ12 / 4096.0, p->drvPhase, p->phaseWait,
                    p->msg.active, p->msg.displayLength, p->msg.timerQ12,
                    p->msg.rolloutDone, p->msg.finished, p->ended);
        if (p->timerQ12 < DMS_Q12(26.0)) {
            /* pre-state-7: a backward scrub re-derives the phase (the
             * engine is linear — no scrub; this is the PoC's viewer
             * semantics, documented).
             * W192: the !ended GUARD — the engine's skip at steps 3..12
             * (map0_s00_2.c:95-102) runs the default clause ONCE:
             * SysWork_StateStepReset -> NO_VALUE -> `default:` the next
             * tick -> SysWork_StateSetNext(Gameplay) ends the event FOR
             * GOOD (the map-event machine never ticks it again). The
             * port's skip at est 4/6 (timer < 26) sets drvPhase 99 +
             * ended, but the timer is still < 26 — WITHOUT this guard
             * the re-derive below UNDID the latch the same tick (99 ->
             * 0), the sub-machine re-ran states 7..13, and the natural
             * END fired sem_default_spawn_rows a SECOND time (two
             * sh1_anm_chara_slot_spawn_at calls, the actor in BOTH
             * NPC0 and NPC1 — the V2 fleet's find). The scrub path
             * clears `ended` itself (sh1_dms_scrub: `if (timer < end)
             * ended = 0`) before its own phase re-derive, so the guard
             * never blocks a scrubbed-back replay. */
            if (!p->ended && p->drvPhase != 0) {
                p->drvPhase = 0;
                p->phaseWait = 0.0;
                sh1_mapmsg_clear();
            }
        } else switch (p->drvPhase) {
        case 0: case 7: {
            /* state 7 entry (timer first >= 26): start msg 15 */
            if (p->drvPhase == 0) {
                p->drvPhase = 7;
                sh1_mapmsg_start(&p->msg, dr->msgState7);
                LOG_DBG("[cutscene] msg %d starts at step %d (1 page(s), "
                        "the OPEN sub-machine's own DisplayMapMsg row)",
                        15, 7);
                p->semMsgIdx = 15;   /* W183-F5: MAP0_S00 map_msgs.inc
                                      * row 15 — the state's own
                                      * DisplayMapMsg row (the trace
                                      * surface's msgIdx, map0_s00_2.c:
                                      * 163) */
                /* A2-F5: the engine's Gfx_MapMsg_Draw init tick does not
                 * advance the display (map_msg.c:81-120) — the phases
                 * 8->9 / 11->12 entries only start, ticking from the
                 * NEXT tick; msg 15 was the lone same-tick start+tick
                 * (a one-tick lead on its 2.5-s window). */
                break;
            }
            /* Event_DisplayMapMsg(15) per tick: advances on the > Idle
             * return (the message FINISHED — events_util.c:185-196) */
            if (sh1_mapmsg_tick(&p->msg, dt)) {
                p->drvPhase = 8;      /* state 8: WaitTimer(0.8) */
                p->phaseWait = 0.0;
                p->semMsgIdx = -1;  /* W183-F5: the finish cleared the
                                    * display (map_msg.c:308's statics
                                    * — the trace surface's -1) */
            }
            break;
        }
        case 8:
            /* Event_WaitTimer(Q12(0.8)): accumulates g_DeltaTimeRaw,
             * advances when delay < accum (events_util.c:88-95) */
            p->phaseWait += dt;
            if (p->phaseWait > dr->waitState8) {
                p->drvPhase = 9;      /* state 9: DisplayMapMsg(16) */
                sh1_mapmsg_start(&p->msg, dr->msgState9);
                LOG_DBG("[cutscene] msg %d starts at step %d (1 page(s), "
                        "the OPEN sub-machine's own DisplayMapMsg row)",
                        16, 9);
                p->semMsgIdx = 16;   /* W183-F5: msg 16 — the state's
                                      * own row (map0_s00_2.c:173; the
                                      * V54 chain to 17/18 stays the
                                      * mapmsg module's own statics,
                                      * map_msg.c:229-283 — the driver's
                                      * state stays 9 until 18's ~E
                                      * finishes; the trace names the
                                      * driver's own DisplayMapMsg row) */
                /* V54: msg 16's '\0'-chain — the engine's Gfx_MapMsg_Draw
                 * advances to msgs 17/18 itself (map_msg.c:229-283); the
                 * driver state stays in 9 until 18's ~E finishes */
                if (dr->msgState9ChainN > 0)
                    sh1_mapmsg_set_chain(&p->msg, dr->msgState9Chain,
                                         dr->msgState9ChainN);
            }
            break;
        case 9:
            if (sh1_mapmsg_tick(&p->msg, dt)) {
                p->drvPhase = 10;     /* state 10: the timer runs to 72 */
                p->semMsgIdx = -1;  /* W183-F5: 18's ~E finished — the
                                    * display cleared (map_msg.c:308) */
            }
            break;
        case 10:
            /* state 10: `if (g_Cutscene_Timer >= Q12(72.0f)) increment`
             * (map0_s00_2.c:178-180) — the clamp above already pinned
             * the timer at dEnd == 72 */
            if (p->timerQ12 >= dEnd) {
                p->drvPhase = 11;     /* state 11: WaitTimer(1.5) */
                p->phaseWait = 0.0;
            }
            break;
        case 11:
            p->phaseWait += dt;
            if (p->phaseWait > dr->waitState11) {
                p->drvPhase = 12;     /* state 12: DisplayMapMsg(19) */
                sh1_mapmsg_start(&p->msg, dr->msgState12);
                LOG_DBG("[cutscene] msg %d starts at step %d (1 page(s), "
                        "the OPEN sub-machine's own DisplayMapMsg row)",
                        19, 12);
                p->semMsgIdx = 19;   /* W183-F5: msg 19 — the terminal
                                      * message's row (map0_s00_2.c:189) */
            }
            break;
        case 12:
            if (sh1_mapmsg_tick(&p->msg, dt)) {
                p->drvPhase = 13;     /* state 13: WaitTimer(1.0) */
                p->phaseWait = 0.0;
                p->semMsgIdx = -1;  /* W183-F5: msg 19 finished — the
                                    * display cleared (map_msg.c:308) */
            }
            break;
        case 13:
            p->phaseWait += dt;
            if (p->phaseWait > dr->waitState13) {
                p->drvPhase = 99;     /* the default step: the release */
                p->ended = 1;         /* timer = NO_VALUE + the border
                                       * fade + the light restore (the
                                       * engine's default: — the PoC's
                                       * ended consumers) */
                /* W183-F5: THE NATURAL END'S OWN MARKER — the release
                 * used to latch silently (the skip variant above had
                 * prints, the walk-over surface had nothing: the sweep
                 * saw rows-less walks with no END either). The engine's
                 * default clause (map0_s00_2.c:196-222): steps[0] walked
                 * 13 -> 14 (Event_WaitTimer's expiry increment, the
                 * first unlabeled step = the DEFAULT) ->
                 *   g_Cutscene_Timer = NO_VALUE (:197); Player_Control
                 *   Unfreeze(false) (:213); SysWork_StateSetNext(Game-
                 *   play) (:214); Event_ScreenFadeCmd(Start, false, 2,
                 *   Q12(0)) (:217); vcReturnPreAutoCamWork(true) (:218);
                 *   Chara_ProcessLoads (:221) + Chara_Spawn(Chara_Cheryl,
                 *   ...) (:222) — the port's
                 * ended consumers carry the timer/border/light sides;
                 * the print is the E2E's END evidence. */
                LOG_INFO("[cutscene] the END: the OPEN sub-machine's default clause — Player_"
                       "ControlUnfreeze(false) + SysWork_StateSetNext(SysState_Gameplay) + "
                       "Event_ScreenFadeCmd(Start, false, 2, Q12(0)) + vcReturnPreAutoCamWork(true) "
                       "(the natural branch, map0_s00_2.c:213-214 + the shared tail :217-222; steps[0] walked 13 -> 14 = the default; "
                       "the ended consumers carry the timer/border/light sides)\n");
                /* W214: the STANDARD END marker — the census's END_RE and
                 * every E2E greps the generic walk's own line; the OPEN
                 * sub-machine printed only its specialized form, so the
                 * all-cutscene census classed a walk that ENDS as
                 * NEVER_ENDS (a harness pattern miss, not a walk
                 * defect). The generic line follows verbatim. */
                LOG_INFO("[cutscene] driver walk: the DEFAULT clause — "
                         "the cutscene END (step %d)\n", 13);
                /* W192: the default clause's OWN Chara_Spawn — the
                 * shared tail's own call (map0_s00_2.c:221-222,
                 * Chara_ProcessLoads + Chara_Spawn(Chara_Cheryl, 0,
                 * Q12(-29.5), Q12(128.7), Q12(-0.3125), 1) — the print
                 * above has cited the pair since W183; the fire itself
                 * was missing). The -1 rows the attach staged fire
                 * here, exactly once (the drvPhase-99 latch guards the
                 * re-entry). */
                sem_default_spawn_rows(p);
            }
            break;
        default: /* 99 — the released end: the latch holds */
            p->ended = 1;
            break;
        }
    } else {
        /* the no-sub-machine drivers (and the single-rate fallback):
         * the W98/B3-F1 law — `ended` at the driver's final cap.
         * W122-A4/W134-W2a/4 — THE END LAW (A1 §6 D-5): under the
         * semantics walk the END is the WALK's own (the DEFAULT clause
         * at the stepReset/END marker — the engine runs the TRAILING
         * states to it: OPEN's states 11-13 run WaitTimer(1.5) + msg 19
         * + WaitTimer(1.0) AFTER the final cap 72, map0_s00_2.c:178-
         * 194; NURSE2's 19 -> default restore block, map7_s01_2.c:530+;
         * the LAST5 epilogue's cases 8-12 walk past the 301 cap into
         * its own default, map7_s03_3.c:7193+) — the walk NEVER fires
         * `ended` at the last timer cap. This old timer-cap latch is
         * the LEGACY NON-SEMANTICS path's own law (the pre-W122 embeds
         * + the loose single-rate boots — the tabRow walk has no
         * step machine, the cap IS its end); it stands documented. */
        if (!semWalk && p->timerQ12 >= dEnd) p->ended = 1;
    }
}

/* the wall-clock total of the armed player: the schedule's own sum
 * (sum over rows of (cap-from)/rate) when a driver is attached — the
 * opening's 2.2 + 0.5 + 11.5 = 14.2 s — else totalFrames/rate (the
 * single-rate semantics: "rate playback frames per SECOND", NOT the
 * 30-fps-scaled misprint the arm used to emit). */
double sh1_dms_player_wall_total(const Sh1DmsPlayer *p) {
    if (p->driver) {
        double t = 0.0;
        for (int i = 0; i < p->driver->rateCount; i++) {
            double span = (double)(p->driver->rates[i].capQ12 -
                                   p->driver->rates[i].fromQ12) / 4096.0;
            double r    = (double)p->driver->rates[i].rateQ12 / 4096.0;
            t += (r > 0.0) ? span / r : 0.0;
        }
        return t;
    }
    if (p->glbRows || p->tabIdx >= 0) {
        /* W118-P0: the table schedule's LAW-AWARE sum — a wait-gated row
         * (sh1_dms_tab_law) contributes its wait seconds (the state
         * exits at the expiry, NOT at the cap), and the rows after it
         * run from the timer the wait left them at: NURSE2's engine law
         * is 4.3 + 1.5 + 1.6 + 2.3 + 0.3 + 3.8 + 1.0 = ~14.8 s of
         * timer law (~15.2 s with the terminal fade/waits), where the
         * old flat (cap-from)/rate sum printed 24.0 s — the wait row
         * (101 -> 152) counted its full 5.1 s cap. The floor clamp-ups
         * (one tick per row gap) and the terminal holds are excluded
         * exactly like the old sum's own ticks (a diagnostic print). */
        const Sh1DmsTabRow *rows = p->glbRows ? p->glbRows :
            &k_dmsTabRows[k_dmsTabFiles[p->tabIdx].first];
        int rowCount = p->glbRows ? p->glbRowCount :
            k_dmsTabFiles[p->tabIdx].count;
        char base[64];
        dms_base_name(p->dms.path, base, sizeof(base));
        double t = 0.0, timer = 0.0;
        for (int i = 0; i < rowCount; i++) {
            const Sh1DmsTabRow *r = &rows[i];
            const Sh1DmsTabLaw *law = sh1_dms_tab_law(base, i);
            double rate = (double)r->rateQ12 / 4096.0;
            double from = (double)r->fromQ12 / 4096.0;
            double cap  = (double)r->capQ12 / 4096.0;
            if (law && law->waitSeconds > 0.0f) {
                if (timer < from) timer = from;
                timer += (double)law->waitSeconds * rate;
                t += (double)law->waitSeconds;
                continue;
            }
            if (timer < from) timer = from;
            if (cap < timer) cap = timer;   /* the re-assignment cut */
            if (rate > 0.0) {
                t += (cap - timer) / rate;
                timer = cap;
            }
        }
        return t;
    }
    double r = (double)p->rateQ12 / 4096.0;
    return (r > 0.0) ? (double)(p->dms.totalFrames > 0 ?
                                p->dms.totalFrames - 1 : 0) / r : 0.0;
}

/* ==================================================================== */
/* W135-A2 (A5 D5/D6/D4): THE PER-TICK CAMERA LAW — the driver's own     */
/* camera source, resolved per tick in the engine's order:               */
/*   (A) the ACTIVE fn's case body (the scripted camera rows — the        */
/*       constants latch at the step entry, the engine's cam_tgt_pos/     */
/*       watch_tgt_pos writes) runs FIRST;                               */
/*   (B) the fn's POST-SWITCH DMS-feed tail runs after the switch        */
/*       (map0_s00_2.c:226-233): `if (g_Cutscene_Timer >= Q12(0.0f))    */
/*       { Dms_CharacterTransformGet...; vcChangeProjectionValue(Dms_      */
/*       CameraTargetsGet(...)); vcUserCamTarget/vcUserWatchTarget        */
/*       (warp=true) }` — on the feed's ticks the DMS sample OVERWRITES  */
/*       the case body's targets (the LAST write wins — the tail block   */
/*       runs after the switch on the same tick);                        */
/*   (C) the bone-camera shots (the case body's Vc_SetLookAtMatFrom-     */
/*       BoneCoord, vc_main.c:149-162) arm vcWork.updateLookAtMat —      */
/*       vcSetDataToVwSystem's updateLookAtMat branch (vc_main.c:2901-   */
/*       2905) then pushes the lookAtMat DIRECTLY, bypassing the whole   */
/*       base/ofs cam path for those ticks (the DMS targets still       */
/*       write; the VIEW is the bone mat);                               */
/*   (D) the fnGroups WITHOUT a feed tail (PARK's fnGroup 3,             */
/*       func_800E2724) NEVER sample the DMS — the scripted camera is    */
/*       the whole camera (and the projection write never runs).         */
/* The accessors below resolve exactly this per tick.                    */
/* ==================================================================== */

/** The driver's camera targets for THIS tick — the (A)-(D) law. Returns:
 *  1 = the DMS feed ran (the fnGroup carries the tail AND the timer >=
 *      0 — NOT the NO_VALUE off-window): pos/look = the DMS sample with
 *      the camShift rows applied (the UFO3 -20 m X family,
 *      map5_s01.c:1048-1049), *projOut = the lerped projectionDistance
 *      (the feed's vcChangeProjectionValue argument);
 *  2 = the SCRIPTED camera owns the tick (a fnGroup without the feed, or
 *      the DMS-off window while a camSet row is armed — the engine's
 *      hold law, A5 §4: the user targets stay armed, nothing moves
 *      them): pos/look = the latched constants, *projOut = -1 (the feed
 *      did NOT run — the standing projection owns, the caller skips the
 *      write);
 *  0 = neither (no latched camera, no feed tick — e.g. the off-window
 *      before any camSet row fired): the caller holds its last compose. */
/* ==================================================================== */
/* W155/W181: THE CUTSCENE TICK LAW — the engine's OWN per-frame dt      */
/* ladder.                                                               */
/*                                                                       */
/* THE DEAD STATE (the W155 premise, retired): GameState_MapEvent is    */
/* NEVER ENTERED on the retail disc — NO Game_StateSetNext(GameState_    */
/* MapEvent) call site exists anywhere in the decomp src/ (only the     */
/* state table game_main.c:56 and the demo classifier demo.c:238        */
/* reference it); its Update's g_IntervalVBlanks = 1 write               */
/* (game_sys_states.c:1028-1035) is therefore unreachable. The REAL    */
/* cutscene path is InGame + SysState_EventCallback:                    */
/* SysState_EventCallback_Update restores g_DeltaTime = g_DeltaTimeCpy */
/* (the last Gameplay dt) and dispatches g_MapOverlayHdr.mapEventFuncs[] */
/* (game_sys_states.c:805-813) — a NON-Gameplay sysState, so the       */
/* MainLoop present waits ONE VSync per iteration (game_main.c:258-263: */
/* the non-Gameplay branch's single VSync(SyncMode_Wait)) and           */
/* g_IntervalVBlanks is NOT consulted there (the interval wait at       */
/* :274-279 is the Gameplay branch's own; Gameplay keeps interval=2,    */
/* game_sys_states.c:90). The cutscene tick's MINIMUM is therefore ONE  */
/* vblank, and its ACTUAL value is the engine's load-following law:     */
/* vCount = MIN(GsGetVcount(), H_BLANKS_PER_FRAME_MIN=1052) ->          */
/* g_DeltaTime = Q12_MULT(vCount, H_BLANKS_Q12_TO_SEC_SCALE=1063) >> 12  */
/* (game_main.c:127-136/:287-295) — the hblanks the frame ACTUALLY took */
/* (263/vblank), capped at 4 vblanks: k=1->68, 2->136, 3->204, >=4->273 */
/* Q12 (the V_BLANKS_MAX cap, game_main.c:136/:284) — one MainLoop      */
/* iteration per presented frame, the tick-count-keyed laws advancing   */
/* ONCE per update. Gameplay's interval=2 grid (136 Q12) owns the map   */
/* paths untouched.                                                     */
/* ==================================================================== */
double sh1_dms_cutscene_tick_dt(int vblanks)
{
    if (vblanks < 1) vblanks = 1;
    if (vblanks > 4) vblanks = 4;   /* V_BLANKS_MAX (game_main.c:136) */
    return (double)((vblanks * 263 * 1063) >> 12) / 4096.0;
}

/* the cutscene grid's NOMINAL tick (the 1-vblank minimum frame — the
 * LIVE-presentation window's own grid; the dump/shot walks ride the
 * per-step cadence walk below instead). The map sessions' 30.00 Hz
 * grid feeds the Q12 laws the engine's truncated 136 per tick (1/30 s =
 * 136.53 Q12 — the engine's own 0.4% under-run is not modeled on the
 * session clock, the documented hybrid); the Gameplay domain's own
 * form stays.                                                          */
double sh1_dms_cutscene_tick_nominal(void)
{
    return (68.0 / 4096.0);
}

/* ==================================================================== */
/* W181: THE PER-STEP CADENCE WALK — the measured per-driver grid as the */
/* ladder's vcount source. The PS1's cutscene cadence is NOT a flat 30   */
/* Hz: it is load-following (a frame whose CPU+GPU work exceeds the      */
/* vblank period takes 2+ vblanks), and the W180 S1 census MEASURED it   */
/* per driver and per step on the ORIGINAL code (the harness's E_VB=0   */
/* mode; tools/driver_cadence.json via src/sh1_dms_cad_tab.h): 1.21 to  */
/* 4.00 vblanks/tick across the 46-driver corpus. The #872 §4 mapping   */
/* rule: per tick, dt = sh1_dms_cutscene_tick_dt(round(measured mean vb  */
/* of the step the tick STARTS in)) — GsGetVcount is an integer hblank  */
/* count, a frame takes whole vblanks, and the ladder IS the engine's   */
/* own law (the V_BLANKS_MAX cap included — a 6-vblank frame is 273 Q12 */
/* in the engine itself).                                               */
/*                                                                       */
/* The step axis: the profile's step = the trace T-line's "step before" */
/* = the port's semStep at the walk-call TOP (the walk advances semStep */
/* inside the tick, exactly like the engine's in-body                   */
/* SysWork_StateStepIncrement). The fnGroup axis: semFnIdx (the same    */
/* fnGroups the battery's all.py enumerates).                           */
/*                                                                       */
/* The fallback chain: (1) the (driver, fnGroup, step) measured mean;    */
/* (2) the driver's pooled meanVB (steps the engine skipped / the boot  */
/* step 0 the traces never ticked); (3) the MAP7_S03 finale class       */
/* (LAST12/LAST3/LAST4/LAST5/ENDAA/ENDAB/ENDBA/ENDBB/ENDC — the 9        */
/* sub-drivers the battery's all.py skips: no direct per-driver log,   */
/* the 7 FIN_* runs trace the MASTER chain func_800E3390 on the master's */
/* own step axis) walks the family's tick-weighted pooled figure        */
/* (2014 mvb -> rung 2 -> 136 Q12); (4) vb=1 (the 68 Q12 rung) —         */
/* unmeasured content: no measurement, no change (the pre-W181 law      */
/* stands; zero blast radius outside the corpus).                       */
/*                                                                       */
/* The no-semantics walk (OPEN — the compiled W95 driver; any file the  */
/* embed/compiled tables did not arm) has NO semStep axis: its lookup   */
/* uses the driver-mean row directly (rule 2).                          */
double sh1_dms_cutscene_step_dt(const Sh1DmsPlayer *p)
{
    if (!p || !p->dms.buf)
        return sh1_dms_cutscene_tick_nominal();
    /* the armed name: the ACTIVE segment's DMS base (the chain/swap
     * hand-offs re-point it), the file's own base name for the
     * no-semantics walks (the attach never arms semSegDms there) */
    char base[64];
    const char *name = p->semSegDms[0] ? p->semSegDms : base;
    if (!p->semSegDms[0])
        dms_base_name(p->dms.path, base, sizeof(base));
    /* the semantics-walk test mirrors sh1_dms_player_step's own arm
     * (the walk owns the step machine only when the rows loaded) */
    const int semWalk = (p->semMsgsN > 0 || p->semTimersN > 0 ||
                         p->semAnimTimersN > 0 || p->semStatesN > 0);
    const Sh1DmsCadDriver *e = NULL;
    for (int i = 0; i < (int)(sizeof(k_dmsCadDrivers) /
                              sizeof(k_dmsCadDrivers[0])); i++)
        if (k_dmsCadDrivers[i].fnGroup == p->semFnIdx &&
            !strcmp(k_dmsCadDrivers[i].name, name)) {
            e = &k_dmsCadDrivers[i];
            break;
        }
    int mvb;
    if (e && semWalk) {
        mvb = e->meanMvb;               /* rule 2 (a missing step) */
        for (int i = 0; i < e->stepCount; i++) {
            const Sh1DmsCadStep *s =
                &k_dmsCadSteps[e->stepFirst + i];
            if (s->step == p->semStep) { mvb = s->mvb; break; }  /* 1 */
        }
    } else if (e) {
        mvb = e->meanMvb;               /* the no-semantics walk: no step axis */
    } else {
        mvb = -1;
        for (int i = 0; k_dmsCadFinale[i]; i++)
            if (!strcmp(k_dmsCadFinale[i], name)) {
                mvb = SH1_DMS_CAD_FINALE_MVB;   /* rule 3 */
                break;
            }
        if (mvb < 0) mvb = 1000;        /* rule 4: unmeasured = vb 1 */
    }
    const int vb = (mvb + 500) / 1000;  /* round to the nearest whole vblank */
    return sh1_dms_cutscene_tick_dt(vb);
}

/* the cutscene-domain test: a session is the cutscene domain (the
 * engine's own EventCallback class — the InGame + non-Gameplay
 * sysState split, game_sys_states.c:111-119) when the DMS player is
 * attached (the --cutscene arm); the map session keeps the Gameplay
 * interval=2 grid (game_sys_states.c:90). */
int sh1_dms_cutscene_domain(const void *cutPtr)
{
    return cutPtr != NULL;
}

/* W194-B: THE ENTRY TIMER PROBE — the driver's OWN step-0 timer state,
 * for the arm's boot-frame projection write (sh1_main.c). The ENGINE's
 * first post-tick carrier is the DMS sample ONLY when the driver's case
 * body turns the timer on at its entry step; otherwise the carrier holds
 * the pre-cutscene standing value (the global's own definition
 * initializer is NO_VALUE — map2_s01_2.c:176 `q19_12 g_Cutscene_Timer =
 * NO_VALUE;` — and the feed gate `g_Cutscene_Timer >= Q12(0.0f)`
 * (map0_s00_2.c:227) stays closed until a write). The probe replays the
 * walk's own step-0 timerSet law (the fnGroup-0 entry rows, the same
 * sem_guard_pass branch law, applied in table order — the last
 * guard-passing write wins, sh1_dms.c's sem step body):
 *   return 1 + *outQ12 = the effective >= 0 value (sample the DMS there
 *                       — 0 for 27/44 entry-ON drivers, Q12(26.0) for
 *                       CAFE2's map0_s01_events.c:599; W201: HSPTL3's
 *                       case-0 bare `g_Cutscene_Timer = 0;` write,
 *                       map3_s04_2.c:304, is the 27th — the raw q19_12
 *                       the extractor's timerSetBare form carries);
 *   return 0          = the DMS-off entry (a NO_VALUE write — GARAGE1
 *                       map5_s03_2.c:332, KITCHEN1 map7_s02_2.c:1458,
 *                       LOOKAR map6_s04_2.c:3298, UFO1-5 — or NO step-0
 *                       row at all: the global's NO_VALUE init holds, the
 *                       9 no-row drivers' load-wait window).
 * The step-0 timerSteps advance family is empty at fnGroup 0 across the
 * whole 44-driver corpus (the generator census: the earliest advance row
 * is OPEN's case 4, map0_s00_2.c:142) — a hypothetical step-0 advance
 * row would need the walk's own first-tick dt to resolve and does not
 * exist to resolve. */
int sh1_dms_entry_timer_probe(const Sh1DmsPlayer *p, int32_t *outQ12)
{
    if (outQ12) *outQ12 = -1;
    if (!p) return 0;
    int32_t v = -1;              /* the engine global's NO_VALUE init */
    int any = 0;
    for (int i = 0; i < p->semTimerSetsN; i++) {
        const Sh1DmsSemTimerSet *t = &p->semTimerSets[i];
        if (t->fnGroup != 0 || t->step != 0) continue;
        if (!sem_guard_pass(t->guard)) continue;
        v = t->valueQ12;
        any = 1;
    }
    if (!any || v < 0) return 0; /* the off window (NO_VALUE / no row) */
    if (outQ12) *outQ12 = v;
    return 1;
}

int sh1_dms_camera_targets(const Sh1DmsPlayer *p, int32_t posQ12[3],
                           int32_t lookQ12[3], int32_t *projOut)
{
    if (!p || !p->dms.buf) return 0;
    int fn = (p->semFnIdx >= 0 && p->semFnIdx < SH1_DMS_SEM_FNS)
             ? p->semFnIdx : 0;
    int hasFeed = (fn < SH1_DMS_SEM_FNS) ? p->semFeedFn[fn] : 0;
    int feedTick = hasFeed && p->timerQ12 >= 0 && !p->semDmsOff;
    if (feedTick) {
        int32_t proj = dms_camera_targets_get(posQ12, lookQ12,
                                              p->timerQ12, &p->dms);
        /* the camShift row family — the UFO3 world shift: the feed's
         * own block applies the SAME delta to BOTH camera targets
         * (map5_s01.c:1048-1049; the actor twin at :1044 rides
         * sh1_dms_actor_shift_x). */
        if (p->semCamShiftXQ12) {
            posQ12[0] += p->semCamShiftXQ12;
            lookQ12[0] += p->semCamShiftXQ12;
        }
        if (projOut) *projOut = proj;
        return 1;
    }
    if (p->semCamArmed == 3) {
        for (int i = 0; i < 3; i++) {
            posQ12[i] = p->semCamPosQ12[i];
            lookQ12[i] = p->semCamWatchQ12[i];
        }
        if (projOut) *projOut = -1;
        return 2;
    }
    return 0;
}

/** The BONE-CAMERA shot at the CURRENT step — the walk's (fnGroup, step)
 *  carrying a boneCam row (the engine's case body re-fires
 *  Vc_SetLookAtMatFromBoneCoord every tick the case is current —
 *  vc_main.c:149-162: the head bone's world matrix + the scripted
 *  position). Returns 1 + the pinned position (Q12, engine frame) when
 *  the current step owns a shot; 0 otherwise. */
int sh1_dms_bone_camera_at(const Sh1DmsPlayer *p, int32_t posQ12[3])
{
    /* W136-T4: the embed's OWN rows serve FIRST (the GLB-alone law);
     * the compiled entry's rows are the no-embed fallback */
    if (p->semBoneCamsN > 0) {
        for (int i = 0; i < p->semBoneCamsN; i++) {
            const Sh1DmsSemBoneCam *b = &p->semBoneCams[i];
            if (b->fnGroup != p->semFnIdx || b->step != p->semStep)
                continue;
            posQ12[0] = b->vxQ12;
            posQ12[1] = b->vyQ12;
            posQ12[2] = b->vzQ12;
            return 1;
        }
        return 0;
    }
    const Sh1SemCDriver *cd = sem_cdrv(p);
    if (!cd || !cd->nBoneCams) return 0;
    for (int i = 0; i < cd->nBoneCams; i++) {
        const Sh1SemCBoneCam *b = &cd->boneCams[i];
        if (b->fnGroup != p->semFnIdx || b->step != p->semStep) continue;
        posQ12[0] = b->vxQ12;
        posQ12[1] = b->vyQ12;
        posQ12[2] = b->vzQ12;
        return 1;
    }
    return 0;
}

/** The ACTOR twin of the camShift family — the UFO3 world shift on the
 *  HERO TRS (PLAYER_CHARA().position.vx -= Q12(20.0f) INSIDE the feed,
 *  map5_s01.c:1044): nonzero only on the feed's own ticks (the same
 *  `g_Cutscene_Timer >= Q12(0.0f)` gate the camera pair reads). */
int32_t sh1_dms_actor_shift_x(const Sh1DmsPlayer *p)
{
    if (!p || !p->semCamShiftXQ12) return 0;
    int fn = (p->semFnIdx >= 0 && p->semFnIdx < SH1_DMS_SEM_FNS)
             ? p->semFnIdx : 0;
    if (!(fn < SH1_DMS_SEM_FNS && p->semFeedFn[fn])) return 0;
    if (p->timerQ12 < 0 || p->semDmsOff) return 0;
    return p->semCamShiftXQ12;
}

/** The ROTATION twin of the actor shift -- W167 (HALLWAY audit):
 *  PLAYER_CHARA().rotation.vy += Q12_ANGLE(16.88f) INSIDE
 *  func_800DF21C's DMS feed tail (map7_s02_2.c:2255) and the
 *  LOOKAR twin +Q12_ANGLE(22.5f) (map6_s04_2.c:3404): a CONSTANT
 *  Q3.12 angular offset added to the HERO actor's DMS-rotation
 *  sample on every feed tick. The engine overwrites the chara's
 *  rotation from the DMS sample each tick (dms.c:300-330), so
 *  the += lands ON the sample and never accumulates -- the
 *  consumer applies it to the freshly copied sample under the
 *  same gates as sh1_dms_actor_shift_x. (LOOKAR's write also
 *  sits under its own sysStateSteps >= 4 sub-gate; the feed
 *  gate is the port's existing approximation for that whole
 *  tail block, camera targets included.) */
int32_t sh1_dms_actor_rot_y_add(const Sh1DmsPlayer *p)
{
    if (!p || !p->semHeroRotYQ12) return 0;
    int fn = (p->semFnIdx >= 0 && p->semFnIdx < SH1_DMS_SEM_FNS)
             ? p->semFnIdx : 0;
    if (!(fn < SH1_DMS_SEM_FNS && p->semFeedFn[fn])) return 0;
    if (p->timerQ12 < 0 || p->semDmsOff) return 0;
    return p->semHeroRotYQ12;
}

/* The render camera: DMS engine frame (Y-down, meters Q12) -> the PoC's
 * GLB frame (x, -y, -z — the camera_roads.py axis map) + fovDeg =
 * 2*atan(112/projDist) (the 224-line NTSC progressive half-height; the
 * projDist goes to SetGeomScreen VERBATIM in the engine — camera_roads.py
 * dms_fov_deg, the same conversion). projDist <= 0 never occurs in the rip
 * (corpus min 127, AMUSE2; all 44 files positive) but a CORRUPT-but-loading
 * file could produce one, and 2*atan(112/negative) is NaN fov — the
 * 53.1301 deg NTSC default is the documented fallback.
 * W135-A2: the compose now routes through sh1_dms_camera_targets — the
 * driver's own per-tick law (the feed tick = the DMS sample + the camShift
 * rows; otherwise the latched scripted camera; the off-window before any
 * row = the hold, the engine's §4 law). */
static void sh1_dms_player_apply(const Sh1DmsPlayer *p, CamOverrideFixed *ovr) {
    int32_t pos[3], look[3], proj;
    int src = sh1_dms_camera_targets(p, pos, look, &proj);
    if (getenv("FOGPOC_POSEDUMP"))
        fprintf(stderr, "[apply] src=%d tQ12=%d fn=%d pos=(%d,%d,%d) look=(%d,%d,%d) proj=%d\n",
                src, p->timerQ12, p->semFnIdx, pos[0], pos[1], pos[2],
                look[0], look[1], look[2], proj);
    if (src == 2) {
        /* the scripted camera (the constants) — the engine's hold */
        ovr->eye.x    = (float)pos[0]  / 4096.0f;
        ovr->eye.y    = -(float)pos[1] / 4096.0f;
        ovr->eye.z    = -(float)pos[2] / 4096.0f;
        ovr->target.x = (float)look[0] / 4096.0f;
        ovr->target.y = -(float)look[1] / 4096.0f;
        ovr->target.z = -(float)look[2] / 4096.0f;
        /* the fov: the feed did NOT run this tick — the standing
         * projection owns (the W134-A6/D1 consumer recomputes it from
         * the live vc_work.geom_screen_dist at the playback's tail) */
        return;
    }
    if (src != 1) return;               /* the hold — nothing owns */
    ovr->eye.x    = (float)pos[0]  / 4096.0f;
    ovr->eye.y    = -(float)pos[1] / 4096.0f;
    ovr->eye.z    = -(float)pos[2] / 4096.0f;
    ovr->target.x = (float)look[0] / 4096.0f;
    ovr->target.y = -(float)look[1] / 4096.0f;
    ovr->target.z = -(float)look[2] / 4096.0f;
    ovr->fovDeg = (proj > 0)
        ? (float)(2.0 * atan(112.0 / (double)proj) * 180.0 / M_PI)
        : 53.1301f;
}

/* ---- the CSV audit (the W80-era design doc's --dump audit spec — the
 * column set below, not the current CUTSCENE_LOADER_DESIGN.md §6; the
 * dump itself did not drift) — one row per (playback frame x actor):
 * frame, playback t, the DMS camera sample, then the actor's TRS. Engine
 * frame throughout (Y-down); rotations in Q3.12 degrees. */
static int sh1_dms_dump_csv(const Sh1Dms *d, const char *path) {
    FILE *fp = fopen(path, "w");
    if (!fp) { LOG_ERR("cannot write %s\n", path); return 0; }
    fprintf(fp, "# DMS %s — %d segments, %d playback frames (%.2f s @30), "
            "origin (%.2f,%.2f,%.2f) m engine Y-down\n",
            d->path, d->segCount, d->totalFrames, d->totalFrames / 30.0,
            d->origin[0] / 256.0, d->origin[1] / 256.0, d->origin[2] / 256.0);
    fprintf(fp, "# camera projDist = the raw SetGeomScreen value "
            "(224 = the 53.1301 deg NTSC default); fovDeg = 2*atan(112/proj)\n");
    fprintf(fp, "frame,time_s,cam_px,cam_py,cam_pz,cam_lx,cam_ly,cam_lz,"
                "projDist,fovDeg,actor,ax,ay,az,arx_deg,ary_deg,arz_deg\n");
    for (int32_t frame = 0; frame < d->totalFrames; frame++) {
        /* B1-F4: the LAST playback frame is totalFrames-1 — the engine
         * samples 0..totalFrames-1; the old `<=` row emitted one
         * extrapolated frame past the timeline as if it were content */
        int32_t t = DMS_Q12(frame);
        int32_t pos[3], look[3];
        int32_t proj = dms_camera_targets_get(pos, look, t, d);
        double fov = proj > 0 ? 2.0 * atan(112.0 / (double)proj) * 180.0 / M_PI
                              : 53.1301;
        for (int a = 0; a < d->charaCount; a++) {
            int32_t cp[3], cr[3];
            /* the by-NAME call — the drivers' own API (e.g. "HERO"/"MSB"/
             * "LIGH(T)" — Dms_CharacterTransformGet, dms.c:54-77). W81-a8:
             * the name is looked up in the SAME table it came from, so it
             * can never miss — but the lookup resolves the FIRST 4-char
             * match (strncmp 4 — the on-disc format has no uniqueness
             * constraint), so a file whose entries share a name would
             * emit the FIRST entry's TRS under every duplicate's row;
             * fall back to the by-index call for those (a is always
             * valid) so the row keeps reporting THIS entry's TRS — the
             * dump's own one-row-per-actor contract. */
            if (dms_character_get_idx_by_name(d->charas[a].name, d) == a) {
                dms_character_transform_get(cp, cr, d->charas[a].name, t, d);
            } else {
                dms_character_transform_get_by_idx(cp, cr, a, t, d);
            }
            fprintf(fp, "%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%.4f,%s,"
                        "%.6f,%.6f,%.6f,%.4f,%.4f,%.4f\n",
                    frame, frame / 30.0,
                    pos[0] / 4096.0, pos[1] / 4096.0, pos[2] / 4096.0,
                    look[0] / 4096.0, look[1] / 4096.0, look[2] / 4096.0,
                    proj, fov, d->charas[a].name,
                    cp[0] / 4096.0, cp[1] / 4096.0, cp[2] / 4096.0,
                    cr[0] * 360.0 / 4096.0, cr[1] * 360.0 / 4096.0,
                    cr[2] * 360.0 / 4096.0);
        }
    }
    fclose(fp);
    LOG_INFO("cutscene-dump: %d frames x %d actor%s -> %s\n",
           d->totalFrames, d->charaCount, d->charaCount == 1 ? "" : "s", path);
    return 1;
}

/* ---- W90b: G3 — the DMS cutscene LIGHT entries (LIGH/L_IN) -------------
 * The DMS files carry the cutscene's SCRIPTED LIGHT as two character
 * entries, sampled by name through the drivers' own API (the 4-char
 * strncmp of Dms_CharacterGetIdxByName, dms.c:54-93):
 *   "LIGHT" (= the on-disc 4-char name "LIGH") — the light's world
 *     position (the 6-DOF carrier: the s_DmsKeyframeCharacter position +
 *     its own Q3.12 rotation, which the drivers leave unused);
 *   "L_INT" (="L_IN") — the light's INTEREST: the world point the beam
 *     aims at. THE VERBATIM AIM (map7_s01_2.c:450-454, the same lines in
 *     map7_s02_2.c:584-589/:2247-2249, map3_s02_2.c:382-387, map4_s01_2.c:
 *     664-666, map6_s01_2.c:600-602, map7_s03_3.c:5247-5252):
 *       lightRotation.vx = -ratan2(l_int.vy - light.vy,
 *                                  mag2D(l_int.vx - light.vx, l_int.vz - light.vz));
 *       lightRotation.vy =  ratan2(l_int.vx - light.vx, l_int.vz - light.vz);
 *       lightRotation.vz =  0;
 *     i.e. the aim is a Q3.12-angle pair (4096 = 360 deg) aimed from the
 *     LIGH position at the L_IN interest — pitch from the height delta
 *     over the XZ distance (y-down engine frame), yaw from the XZ vector.
 * B1-F7 (measured, all 44 files): 26 of the rip DMS files carry LIGH,
 * 26 carry L_IN — every LIGH file also has L_IN and vice versa (no
 * asymmetric file exists; the old "19/19, ENDC the exception" claim was
 * stale).
 * sh1_dms_light_sample() returns the RAW pair (engine frame, Q12 m +
 * Q3.12 rot); the aim math + the userLight wiring live with the playback
 * tick (sh1_playback_selfview.c — the r2_ratan2 policy site).             */

/** The raw cutscene-light sample: the LIGH entry's TRS + the L_IN interest
 *  point, both in the ENGINE frame (Q19.12 m, y-down; rotations Q3.12).
 *  Returns bit0 = "LIGH" present, bit1 = "L_INT" present (either absent ->
 *  that output block is zeroed, the driver-visible "name doesn't exist"
 *  zero state of Dms_CharacterTransformGet, dms.c:62-63). */
int sh1_dms_light_sample(const Sh1DmsPlayer *p, int32_t posQ12[3],
                         int32_t rotQ12[3], int32_t intQ12[3])
{
    int have = 0;
    int32_t zero[3] = { 0, 0, 0 };
    int32_t rot0[3];
    int idxL = dms_character_get_idx_by_name("LIGHT", &p->dms);
    int idxI = dms_character_get_idx_by_name("L_INT", &p->dms);
    if (idxL >= 0) {
        dms_character_transform_get_by_idx(posQ12, rotQ12, idxL, p->timerQ12, &p->dms);
        have |= 1;
    } else {
        for (int i = 0; i < 3; i++) { posQ12[i] = 0; rotQ12[i] = 0; }
    }
    if (idxI >= 0) {
        dms_character_transform_get_by_idx(intQ12, rot0, idxI, p->timerQ12, &p->dms);
        have |= 2;
    } else {
        for (int i = 0; i < 3; i++) intQ12[i] = zero[i];
    }
    return have;
}

/* the aim math's magnitude term — Math_Vector2MagCalcSafeQ6 VERBATIM
 * (math.h:184-185): Q6_TO_Q12(SquareRoot0(SQUARE(Q12_TO_Q6(x)) +
 * SQUARE(Q12_TO_Q6(z)))) — Q12_TO_Q6 is >>6 (fixed_point.h:391-392),
 * SQUARE is (x)*(x) (arithmetic.h:9-10), SquareRoot0 is the GTE floor
 * sqrt on u32 (libgte.h:429; the vc_sqrt0 idiom, sh1_vcam.c:175-181),
 * Q6_TO_Q12 is <<6 (fixed_point.h:343-344). The products/sum are
 * computed in uint32 to spell the engine's s32 wrap without UB (the
 * DMS_S32_ADD idiom above); on the rip the Q6 square-sum peaks at
 * 710573 (AMUSE2 keyframe deltas; <2^31 even under the Ending-state
 * <2x extrapolation), so no wrap is reachable there. The old
 * double-sqrt+0.5 form rounded the FULL-precision magnitude and
 * differed from the engine on 87.9% of sampled LIGHT/L_IN pairs
 * (pitch up to 22 Q12 units = 1.93 deg) — measured by the
 * dms_light_aim harness (harnesses repo), 202795 pairs over the
 * 25 rip DMS files carrying the pair. */
static int32_t dms_vec2_mag(int32_t x, int32_t z) {
    uint32_t a = (uint32_t)(x >> 6), b = (uint32_t)(z >> 6);
    uint32_t s = a * a + b * b;
    uint32_t r = (uint32_t)sqrt((double)s);
    while (r > 0 && (uint64_t)r * (uint64_t)r > (uint64_t)s) r--;
    while ((uint64_t)(r + 1) * (uint64_t)(r + 1) <= (uint64_t)s) r++;
    return (int32_t)(r << 6);
}

/** The VERBATIM light aim from the LIGH/L_IN pair (map7_s01_2.c:450-454):
 *  out rotQ12 = { -ratan2(dy, mag2D(dx,dz)), ratan2(dx, dz), 0 } — the
 *  Q3.12-angle pair aimed at the interest. The PoC's ratan2 policy is the
 *  atan2f-based form (the r2_ratan2 policy, sh1_playback_selfview.c:227-235
 *  / sh1_vcam.c:133-137 — the engine's ratan2 is a BIOS table lookup in
 *  the same 0..4095 range, signed-normalized here the same way). */
static int32_t dms_ratan2_light(int32_t y, int32_t x) {
    if (x == 0 && y == 0) return 0;
    double a = atan2((double)y, (double)x);
    int32_t r = (int32_t)(a / (M_PI * 2.0) * 4096.0);
    while (r < -2048) r += 4096;
    while (r > 2047) r -= 4096;
    return r;
}
void sh1_dms_light_aim(const int32_t posQ12[3], const int32_t intQ12[3],
                       int32_t rotOutQ12[3])
{
    int32_t dx = intQ12[0] - posQ12[0];
    int32_t dy = intQ12[1] - posQ12[1];
    int32_t dz = intQ12[2] - posQ12[2];
    rotOutQ12[0] = -dms_ratan2_light(dy, dms_vec2_mag(dx, dz));
    rotOutQ12[1] = dms_ratan2_light(dx, dz);
    rotOutQ12[2] = 0;
}

/* ---- W117: the cutscene WORLD-OBJECT + NPC model-clear driver laws --------
 * The map drivers sample their DMS for the CAMERA, the ACTORS and the
 * WORLD OBJECTS — the animated scenery the same overlay submits to the
 * per-frame WorldObjects list. NURSE2's own driver, VERBATIM
 * (map7_s01_2.c:552-565):
 *   if (g_Cutscene_Timer >= Q12(0.0f)) {
 *       Dms_CharacterTransformGet(&PLAYER_CHARA().position, ..., "HERO", ...);
 *       Dms_CharacterTransformGet(&NPC_CHARA(0).position, ..., "BLS", ...);
 *       if (D_800E1671 != 0) {
 *           Dms_CharacterTransformGet(&g_WorldObject_Door.position,
 *                                     &g_WorldObject_Door.rotation, "ADOOR",
 *                                     g_Cutscene_Timer, (s_DmsHeader*)FS_BUFFER_11);
 *       }
 *       vcChangeProjectionValue(Dms_CameraTargetsGet(...));
 *   }
 * D_800E1671 is set at case 6 (map7_s01_2.c:458) — the step the timer enters
 * when the 60..76 advance clamps, whose fall-through-to-case-7 tick clamps
 * the timer UP to 77.0 (Event_CutsceneTimerAdvance.h:21-25 startTime floor)
 * — i.e. the ADOOR query is live from the timer's first 77.0 tick, which is
 * exactly the PoC table row {77,10,100}'s own floor-clamp tick. The door
 * world object itself is WorldObject_Init'd at the pose the entry's
 * keyframe 0 carries (map7_s01_2.c:2155 "DOOR_HID" @ 182.5247, 0, -106.064,
 * rot 0 == ADOOR kf0 (182.53, 0, -106.07) rot 0), so the pre-gate ticks are
 * pose-identical either way; the gate is still modeled verbatim. The draw
 * feed is WorldObjects_Add (draw.c:463-537: Q12_TO_Q8 pos, Q12_TO_Q10 rot
 * x/z, rot y raw) -> WorldObjects_Draw (draw.c:557-580:
 * Math_RotMatrixZxyNeg at :577) — the consumer composes that matrix.       */

/* the drivers' world-object DMS queries (the file, the 4-char entry, and
 * the timer the driver's own gate (the D_800E1671-class latch) goes live
 * at — the overlay case code's law, one row per driver site) */
static const struct {
    const char *dms;         /* the DMS base name (the driver's file)     */
    const char *entry;        /* the 4-char world-object entry             */
    int32_t     liveFromQ12; /* the gate-on timer (the latch's tick)      */
} k_dmsWorldObj[] = {
    /* NURSE2: map7_s01_2.c:458 (D_800E1671 = 1 at case 6) + :559 (the
     * "ADOOR" query) — live at the timer's 77.0 clamp-up tick */
    { "NURSE2", "ADOOR", DMS_Q12(77.0f) },
};

/** The cutscene WORLD-OBJECT TRS (the engine's g_WorldObject_* overwrite,
 *  the drivers' own Dms_CharacterTransformGet-by-name site). Returns 1 with
 *  pos (Q19.12 m, ENGINE Y-down frame) + rot (Q3.12) sampled at the player's
 *  timer; 0 = this file's driver has no world-object query (or its gate is
 *  not live yet — the world object keeps its authored WorldObject_Init pose,
 *  which the item's own matrix already carries). */
int sh1_dms_worldobj_sample(const Sh1DmsPlayer *p, const char *entry,
                            int32_t posQ12[3], int32_t rotQ12[3])
{
    if (!p || !p->dms.buf || !entry) return 0;
    char base[64];
    dms_base_name(p->dms.path, base, sizeof(base));
    for (int i = 0; i < (int)(sizeof(k_dmsWorldObj) / sizeof(k_dmsWorldObj[0]));
         i++) {
        if (strcmp(base, k_dmsWorldObj[i].dms) != 0) continue;
        if (strncmp(entry, k_dmsWorldObj[i].entry, 4) != 0) continue;
        if (p->timerQ12 < k_dmsWorldObj[i].liveFromQ12) return 0;
        return dms_character_transform_get(posQ12, rotQ12, entry,
                                           p->timerQ12, &p->dms);
    }
    return 0;
}

/* ---- W117 -> W159: the drivers' NPC MODEL-CLEAR law ------------------------
 * The overlay drivers REMOVE their own cutscene NPC mid-scene — the engine's
 * "the actress leaves the stage" beat. NURSE2 case 8, VERBATIM
 * (map7_s01_2.c:472-476):
 *   case 8:
 *       Event_CharaAnimCmdExecute(CharaAnimCmd_SetState, &PLAYER_CHARA(), 158, false);
 *       Chara_ModelCharaIdClear(&NPC_CHARA(0), 0, 0);
 *       Sfx_WithFlagsPlay(Sfx_DoorCloseM7S01, &g_WorldObject_Door.position, ...);
 *       SysWork_StateStepIncrement(0);
 * Chara_ModelCharaIdClear (spawn.c:127-140) sets model.charaId = Chara_None;
 * the removal itself is npc_main.c:256-260 (`if (curNpc->model.charaId ==
 * Chara_None || curNpc->model.charaId == Chara_Padlock) continue;`) — the
 * WHOLE record is skipped, so neither the charaUpdateFunc (no animation
 * advance) nor the :362-364 WorldGfx_CharaDraw runs; the same loop runs
 * during the cutscene (game_sys_states.c:182-183). func_800E9490 is the
 * finale's identical one-liner (map7_s03_3.c:8087-8090).
 *
 * W159: W117 modelled this law with a ONE-ROW HARDCODED TABLE keyed on a
 * timer threshold —
 *     static const ... k_dmsNpcClear[] = { { "NURSE2", "BLS",
 *                                            DMS_Q12(100.0f) } };
 *     ... return p->timerQ12 > k_dmsNpcClear[i].clearAtQ12;
 * — which (a) covered exactly 1 of the corpus's 43 Chara_ModelCharaIdClear
 * sites (16 drivers carry them: AMUSE1/AMUSE2/AMUSE2B/GARAGE1/HALLWAY/
 * HIDDEN1/HP1F03/HSPTL2/HSPTL4/HSPTL5/LOCKER/NURSE1/NURSE2/PARK/POOL1/SIP,
 * each cited in tools/driver_semantics.json's charaClears rows), so the
 * other 42 clears did NOTHING — the actor stayed on screen and kept
 * animating; and (b) was a timer guess standing in for an EVENT (the
 * driver's own case body), so even NURSE2's clear landed on "the first
 * tick the timer passes 100.0" rather than on the tick case 8 runs, and
 * gated the DRAW only while the chara tick kept advancing her ANM.
 * The law now runs where the engine runs it — at the driver's own clear
 * row (sh1_dms.c's semClears fire -> sh1_anm_chara_slot_despawn) — and
 * reaches BOTH consumers, exactly like npc_main.c's single `continue`.
 * sh1_dms_npc_model_cleared stays as the chara-instance query the draw
 * path asks (the item's vert slice -> its instance -> the flag).         */
int sh1_dms_npc_model_cleared(const Sh1DmsPlayer *p, const char *dmsEntryName)
{
    {
        static int s_npclear = -1;
        if (s_npclear < 0) s_npclear = getenv("FOGPOC_NPCLEAR") ? 1 : 0;
        if (s_npclear) return 0;   /* the A/B evidence toggle (W117) */
    }
    if (!p || !p->dms.buf || !dmsEntryName) return 0;
    /* W159: THE ENGINE'S OWN PREDICATE — has the driver's clear row for
     * this chara fired? semSlots[] is the live slot roster the clear row
     * empties (and Chara_Spawn/func_800E9444 refill), so a chara the
     * driver spawned and has since cleared is exactly "no longer in the
     * roster" while its instance still exists. The per-instance flag
     * sh1_anm_chara_slot_despawn set is the draw/tick gate itself; this
     * query answers the same question for the DMS-entry-keyed caller.
     * W159-fix: semSlots[] holds FULL chara names ("BloodyLisa", the
     * sh1_anm_dms_chara_name fill), while dmsEntryName is the 4-char DMS
     * code ("BLS") — the roster comparison must go through the same
     * name mapping the spawn path uses, else the "still live" arm never
     * fires and the predicate always hands off (the audit's dead-law
     * find, now wired). */
    const char *entryChara = sh1_anm_dms_chara_name(dmsEntryName);
    for (int n = 0; n < SH1_DMS_SEM_SLOTS; n++) {
        if (!p->semSlots[n][0]) continue;
        if (strncmp(p->semSlots[n], entryChara, strlen(entryChara)) == 0)
            return 0;
    }
    /* the entry is in the DMS but in no live slot: cleared — BUT only for
     * a chara the driver ever OWNED. An entry the driver never spawned
     * (a DMS actor the room GLB never staged) must keep drawing, so the
     * question is handed to the instance layer, which knows whether it
     * despawned anything. */
    return sh1_anm_chara_is_despawned(dmsEntryName);
}

/* ---- W90b: --cutscene-light-dump — the cutscene light-state audit ------
 * Mirrors the --cutscene-dump practice (one row per playback frame; the
 * engine frame throughout — Y-down Q12 positions printed as metres, the
 * Q3.12 angles as both raw and degrees): which lights exist (LIGH/L_IN
 * present bits), where they stand, and where they aim — the verbatim
 * -ratan2/ratan2 aim + the light's own authored keyframe rotation (the
 * DATA the drivers ignore, kept for the camdat Custom authoring).        */
int sh1_dms_light_dump_csv(const Sh1Dms *d, const char *path)
{
    FILE *fp = fopen(path, "w");
    if (!fp) { LOG_ERR("cannot write %s\n", path); return 0; }
    int idxL = dms_character_get_idx_by_name("LIGHT", d);
    int idxI = dms_character_get_idx_by_name("L_INT", d);
    fprintf(fp, "# DMS %s — cutscene light entries: LIGH %s, L_INT %s\n",
            d->path, idxL >= 0 ? "present" : "ABSENT",
            idxI >= 0 ? "present" : "ABSENT");
    fprintf(fp, "# aim = the verbatim map-driver form (map7_s01_2.c:450-454): "
            "pitch = -ratan2(dy, mag2D(dx,dz)), yaw = ratan2(dx,dz), roll = 0\n");
    fprintf(fp, "frame,time_s,ligh_px,ligh_py,ligh_pz,ligh_rx_deg,ligh_ry_deg,"
                "ligh_rz_deg,lin_px,lin_py,lin_pz,"
                "aim_pitch_q12,aim_yaw_q12,aim_pitch_deg,aim_yaw_deg\n");
    for (int32_t frame = 0; frame < d->totalFrames; frame++) {
        /* B1-F4: same one-frame overrun fix as the camera dump */
        int32_t t = DMS_Q12(frame);
        int32_t lp[3] = { 0, 0, 0 }, lr[3] = { 0, 0, 0 }, li[3] = { 0, 0, 0 };
        Sh1DmsPlayer tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.dms = *d;
        tmp.timerQ12 = t;
        int have = sh1_dms_light_sample(&tmp, lp, lr, li);
        int32_t aim[3] = { 0, 0, 0 };
        if (have == 3) sh1_dms_light_aim(lp, li, aim);
        fprintf(fp, "%d,%.6f,%.6f,%.6f,%.6f,%.4f,%.4f,%.4f,%.6f,%.6f,%.6f,"
                    "%d,%d,%.4f,%.4f\n",
                frame, frame / 30.0,
                lp[0] / 4096.0, lp[1] / 4096.0, lp[2] / 4096.0,
                lr[0] * 360.0 / 4096.0, lr[1] * 360.0 / 4096.0,
                lr[2] * 360.0 / 4096.0,
                li[0] / 4096.0, li[1] / 4096.0, li[2] / 4096.0,
                aim[0], aim[1],
                aim[0] * 360.0 / 4096.0, aim[1] * 360.0 / 4096.0);
    }
    fclose(fp);
    LOG_INFO("cutscene-light-dump: %d frames (LIGH %s, L_IN %s) -> %s\n",
           d->totalFrames, idxL >= 0 ? "present" : "absent",
           idxI >= 0 ? "present" : "absent", path);
    return 1;
}
