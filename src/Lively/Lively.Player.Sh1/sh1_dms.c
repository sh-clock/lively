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
/* g_DeltaTime at the in-game rate: Q12_MULT(526 hblanks, 1063 scale) >> 12
 * = 136 per 30 Hz tick (game_main.c:130-134,292: 15780 hblanks/s / 30 = 526
 * per tick; 526*1063>>12 = 136; 1052 is the 4-vblank STALL cap -> 273, the
 * v43 E-09-4 stall tick, which the PoC's 2x-tick stall frame mirrors). The
 * PoC's 1/30 tick converts to the same 136 (truncation, TO_FIXED). */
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
    return (size_t)off + need <= size;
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
 * DMS, FS_BUFFER_16); include/main/file_enum.USA.inc:147 the file index)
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
        fprintf(stderr, "cutscene: %s: not a DMS file (%zu B < the 44 B "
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
        fprintf(stderr, "cutscene: %s: not a DMS file (the inline camera "
                "entry tag is '%s', expected \"%%CAM\")\n", d->path, camTag);
        return 0;
    }
    int chrN = b[1], segN = b[2];
    if (chrN > DMS_MAX_CHARAS) {
        free(d->buf); d->buf = NULL;
        fprintf(stderr, "cutscene: %s: %d character entries (cap %d)\n",
                d->path, chrN, DMS_MAX_CHARAS);
        return 0;
    }
    if (segN > DMS_MAX_SEGS) {
        free(d->buf); d->buf = NULL;
        fprintf(stderr, "cutscene: %s: %d segments (cap %d)\n",
                d->path, segN, DMS_MAX_SEGS);
        return 0;
    }
    uint32_t segOff = b[8] | (b[9] << 8) | ((uint32_t)b[10] << 16) |
                      ((uint32_t)b[11] << 24);
    if (!dms_fits(segOff, 4u * (size_t)segN, d->size)) {
        free(d->buf); d->buf = NULL;
        fprintf(stderr, "cutscene: %s: %d segments @0x%x overrun the %zu B file\n",
                d->path, segN, segOff, d->size);
        return 0;
    }
    uint32_t ceOff = b[24] | (b[25] << 8) | ((uint32_t)b[26] << 16) |
                     ((uint32_t)b[27] << 24);
    if (!dms_fits(ceOff, 16u * (size_t)chrN, d->size)) {
        free(d->buf); d->buf = NULL;
        fprintf(stderr, "cutscene: %s: %d character entries @0x%x overrun the "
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
    /* the camera entry is INLINE at 0x1C (dms.h:64 — a value member of the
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
            fprintf(stderr, "cutscene: %s: entry '%s' has %d keyframes "
                    "(corpus min is 1)\n", d->path, e->name, e->keyframeCount);
            return 0;
        }
        if (!dms_fits(e->holdOff, 6u * (size_t)e->holdRangeCount, d->size)) {
            free(d->buf); d->buf = NULL;
            fprintf(stderr, "cutscene: %s: entry '%s' hold ranges @0x%x overrun "
                    "the %zu B file\n", d->path, e->name, e->holdOff, d->size);
            return 0;
        }
        int kfSz = (i == 0) ? 16 : 12;   /* [0] is the camera (16 B kf) */
        if (!dms_fits(e->kfOff, (size_t)kfSz * (size_t)e->keyframeCount,
                      d->size)) {
            free(d->buf); d->buf = NULL;
            fprintf(stderr, "cutscene: %s: entry '%s' keyframes @0x%x overrun "
                    "the %zu B file\n", d->path, e->name, e->kfOff, d->size);
            return 0;
        }
    }
    printf("[cutscene] %s: %d segments, %d playback frames (%.2f s @30), "
           "origin (%.2f, %.2f, %.2f) m (engine Y-down), camera %d kf / %d holds, "
           "%d actor%s:",
           d->path, d->segCount, d->totalFrames, d->totalFrames / 30.0,
           d->origin[0] / 256.0, d->origin[1] / 256.0, d->origin[2] / 256.0,
           d->camera.keyframeCount, d->camera.holdRangeCount, chrN,
           chrN == 1 ? "" : "s");
    for (int i = 0; i < chrN; i++)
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
        fprintf(stderr, "[cutscene] %s: the room GLB %s embed carries no "
                "dmsBytes — the loose file fallback stands\n", name, glbPath);
    } else if (need < 0x2C) {
        fprintf(stderr, "[cutscene] %s: the room GLB %s embed dmsSize %d is "
                "not a DMS (the embed is INVALID) — the loose file "
                "fallback stands\n", name, glbPath, need);
    } else {
        uint8_t *raw = (uint8_t *)malloc((size_t)need);
        if (!raw) {
            fprintf(stderr, "cutscene: out of memory\n");
        } else {
            int nb = sh_b64_decode(b64, raw, need);
            if (nb != need) {
                free(raw);
                fprintf(stderr, "[cutscene] %s: the room GLB %s embed "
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
                    printf("[cutscene] %s: served from the ROOM GLB embed "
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
        fprintf(stderr, "cutscene: cannot open %s (the room GLB embed for "
                "'%s' was not found either — the BOOTED GLB's own dir, "
                "then glbs_all/glbs/input/. were probed)\n", path, base);
        return 0;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0x2C) { fclose(f); fprintf(stderr, "cutscene: %s: not a DMS file "
            "(%ld B < the 44 B header + inline camera entry)\n", path, sz); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); fprintf(stderr, "cutscene: out of memory\n"); return 0; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f); free(buf);
        fprintf(stderr, "cutscene: %s: short read\n", path); return 0;
    }
    fclose(f);
    return sh1_dms_parse_buf(d, buf, (size_t)sz, path);
}

static void sh1_dms_free(Sh1Dms *d) {
    free(d->buf);
    d->buf = NULL;
}

/* ---- the verbatim sampling pipeline (dms.c:256-323) ------------------- */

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
/* W123/E1: the generated NPC SetState->anim map (gen_npc_state_map.py) */
#include "sh1_npc_state_map.h"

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
} Sh1DmsSemMsg;

/* sh1_anm.c NPC twins (unity include order: sh1_dms.c precedes sh1_anm.c - hoisted
 * above the first use at the sem-slot walk; W127 seam fix) */
extern void sh1_anm_npc_set_status(const char *charaName, int packedStatus);
extern const char *sh1_anm_dms_chara_name(const char *dmsName);
extern void sh1_anm_player_set_status(int packedStatus);

typedef struct { int step; int fnGroup; char target[12]; int state; } Sh1DmsSemState;
typedef struct { int step; int fnGroup; char chara[24]; int kind; } Sh1DmsSemSpawn;
typedef struct { int step; int fnGroup; double seconds; } Sh1DmsSemWait;
typedef struct { int step; int fnGroup; int sfxId; } Sh1DmsSemSfx;
typedef struct {
    int step; int fnGroup; int32_t fromQ12, rateQ12, capQ12; int clamp, autoAdv;
} Sh1DmsSemTimer;
/* W128-C: timerGuardQ12 — the fade's mid-case arm guard (ENDC case 12,
 * map7_s03_3.c:7966-7969 `if (g_Cutscene_Timer > Q12(375.0f))` — the
 * ONLY guarded fade site in the 43 overlays): the fade arms only once
 * the timeline passes the guard; -1 = unguarded. */
typedef struct { int step; int fnGroup; int fadeOut; double timestepF;
                 int32_t timerGuardQ12; } Sh1DmsSemFade;
/* the W127/F3 flat step lists — a per-row {step, fnGroup} (the legacy
 * embeds' bare ints ride as fnGroup 0) */
typedef struct { int step; int fnGroup; int gated; } Sh1DmsSemStepRow;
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
 * tick walks the switch's DEFAULT clause). */
typedef struct { int step; int target; int fnGroup; } Sh1DmsSemJump;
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
typedef struct { int step; int fnGroup; int npc; } Sh1DmsSemClear;
/* W127/F8: THE AWAIT-ANIM GATE — Event_CharaAnimPlayToEnd(&chara,
 * animState) / Event_CharaAnimCmdExecute(CharaAnimCmd_AwaitAnimEnd,
 * &chara, ...) (events_util.c:715-731 / :110-133): the step advances
 * only when the chara's anim playback reaches End (the chara's OWN
 * anim-info row for the current status, chara_util.c:87-192 — PlayOnce
 * => End iff keyframeIdx == endKeyframeIdx). form 0 = the bare await,
 * 1 = the playtoend (fires its SetState at entry, then awaits). */
typedef struct { int step; int fnGroup; int state; int form; char target[12]; } Sh1DmsSemAwait;
/* W127/F11: THE DIRECT TIMER WRITE — g_Cutscene_Timer = Q12(x) (the
 * case body's own assignment, map7_s01_2.c:296 NURSE1 case 8's 21.0f):
 * applied verbatim at the step's entry, BEFORE any gate reads the
 * timer (the msgs under the step gate at the RIGHT value). */
typedef struct { int step; int fnGroup; int32_t valueQ12; } Sh1DmsSemTimerSet;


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
    Sh1DmsSemStepRow semStepInc[SH1_DMS_SEM_STEPS];
    Sh1DmsSemStepRow semStepReset[SH1_DMS_SEM_STEPS];
    Sh1DmsSemStepRow semCross[SH1_DMS_SEM_STEPS];
    int             semMaxStep[SH1_DMS_SEM_FNS];
    int             semMsgsN, semStatesN, semSpawnsN, semWaitsN;
    int             semSfxN, semTimersN, semFadesN;
    int             semStepIncN, semStepResetN, semCrossN;
    int             semJumpsN, semAGatesN;
    int             semDmsReadsN, semClearsN, semAwaitsN, semTimerSetsN;
    /* W127/F3: the fn groups + the walk's current group + the per-group
     * step cursor (the sequential sub-driver hand-off state) */
    int             semFnGroups, semFnIdx;
    /* W127/F5: the NPC slot table (the live slot -> chara map; the
     * spawn timeline + the dmsReads seeds) */
    char            semSlots[SH1_DMS_SEM_SLOTS][24];
    int             semSlotSeeded[SH1_DMS_SEM_SLOTS];
    int             semStep;
    unsigned char   semEntered[SH1_DMS_SEM_STEPS];
    int             semMsgIdx;
    int             semAudioIdx;
    double          semWaitAcc, semFadeAcc, semCrossAcc, semHoldAcc;
} Sh1DmsPlayer;

/* the singleton --cutscene player (sh1_main.c boots it; the LiveApp copies
 * the ovr struct — the player must outlive every copy's ->cut pointer) */
Sh1DmsPlayer g_cutPlayer;

static void sh1_dms_player_init(Sh1DmsPlayer *p, double rate) {
    /* NOTE: does NOT touch p->dms — the caller loads the file INTO it
     * first (sh1_main.c: sh1_dms_load(&p->dms, ...) THEN init). Only the
     * playback state is initialized. */
    p->timerQ12 = 0;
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
    /* W118: the verbatim-law state (a fresh arm = a fresh case table) */
    p->tabWait = 0.0;
    p->lawRow = 0;
    p->npcAnimRow = -1;
    p->lastTimerQ12 = 0;
    /* W122-A4: the semantics-walk state (the DATA itself is the attach's —
     * sh1_dms_driver_attach reloads it per arm; this init only resets the
     * WALK cursors) */
    p->semStep = 0;
    memset(p->semEntered, 0, sizeof(p->semEntered));
    p->semMsgIdx = -1;
    p->semAudioIdx = 0;
    p->semWaitAcc = p->semFadeAcc = p->semCrossAcc = p->semHoldAcc = 0.0;
    p->semJumpsN = 0;
    p->semAGatesN = 0;
    p->semFnGroups = p->semFnIdx = 0;
    memset(p->semSlots, 0, sizeof(p->semSlots));
    memset(p->semSlotSeeded, 0, sizeof(p->semSlotSeeded));
    sh1_mapmsg_clear();
    p->rateQ12 = (int32_t)(rate * (double)(1 << DMS_Q12_SHIFT));
    if (p->rateQ12 < 1) p->rateQ12 = 1;    /* 0 would freeze the cutscene */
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
                printf("[cutscene] driver table from the ROOM GLB embed "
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
                p->semFadesN = p->semStepIncN = p->semStepResetN = 0;
                p->semCrossN = 0;
                p->semJumpsN = 0;
                p->semAGatesN = 0;
                p->semDmsReadsN = p->semClearsN = 0;
                p->semAwaitsN = p->semTimerSetsN = 0;
                memset(p->semMaxStep, 0, sizeof(p->semMaxStep));
                p->semFnGroups = 0;
                p->semFnIdx = 0;
                memset(p->semSlots, 0, sizeof(p->semSlots));
                memset(p->semSlotSeeded, 0, sizeof(p->semSlotSeeded));
                /* W127/F3: the fn groups (the embed's ordered list; the
                 * pre-W127 embeds carry none — fnGroup 0 everywhere) */
                {
                    const JValue *fgJ = jarr(drv, "fnGroups");
                    int ng = jcount(fgJ);
                    if (ng > SH1_DMS_SEM_FNS) ng = SH1_DMS_SEM_FNS;
                    p->semFnGroups = ng;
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
                    /* W127/F2: ALL the BIN array's entries copy (the
                     * engine's audioCmds walk is unbounded, one fire per
                     * page-Finish — events_util.c:577-578; the old 24
                     * cap dropped AQSH1's 84-entry tail) */
                    const JValue *cmds = jarr(mv, "audioCmds");
                    int nc = jcount(cmds);
                    if (nc > SH1_DMS_SEM_CMDS) nc = SH1_DMS_SEM_CMDS;
                    for (int c = 0; c < nc; c++) {
                        const JValue *e = jat(cmds, c);
                        m->audioCmds[c] = (e && e->type == JV_NUM)
                                          ? (int)e->num : 0;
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
                        m->adjacent[c] = (e && e->type == JV_NUM)
                                         ? (int)e->num : 0;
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
                    int dup = 0;
                    for (int e = 0; e < p->semSpawnsN && !dup; e++)
                        if (p->semSpawns[e].fnGroup == fg &&
                            p->semSpawns[e].step == step &&
                            !strcmp(p->semSpawns[e].chara, ch))
                            dup = 1;
                    if (dup) continue;
                    Sh1DmsSemSpawn *s = &p->semSpawns[p->semSpawnsN++];
                    memset(s, 0, sizeof(*s));
                    s->step = step;
                    s->fnGroup = fg;
                    snprintf(s->chara, sizeof(s->chara), "%s", ch);
                    const char *kd = jstr(sv, "kind", "spawn");
                    s->kind = !strcmp(kd, "load") ? 1 :
                              !strcmp(kd, "fsimage") ? 2 : 0;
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
                    int dup = 0;
                    for (int e = 0; e < p->semSfxN && !dup; e++)
                        if (p->semSfx[e].fnGroup == fg &&
                            p->semSfx[e].step == step &&
                            p->semSfx[e].sfxId == id) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemSfx *s = &p->semSfx[p->semSfxN++];
                    s->step = step;
                    s->fnGroup = fg;
                    s->sfxId = id;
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
                    int dup = 0;
                    for (int e = 0; e < p->semTimersN && !dup; e++) {
                        const Sh1DmsSemTimer *t = &p->semTimers[e];
                        if (t->fnGroup == fg && t->step == step &&
                            t->fromQ12 == from &&
                            t->rateQ12 == rate && t->capQ12 == cap &&
                            t->clamp == clamp && t->autoAdv == autoA) dup = 1;
                    }
                    if (dup) continue;
                    Sh1DmsSemTimer *t = &p->semTimers[p->semTimersN++];
                    t->step = step;
                    t->fnGroup = fg;
                    t->fromQ12 = from; t->rateQ12 = rate; t->capQ12 = cap;
                    t->clamp = clamp;  t->autoAdv = autoA;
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
                    /* W128-C: the TIMER-GUARDED FADE (the extractor's
                     * timerGuardQ12 — see the struct's note) */
                    int32_t tg = (int32_t)jint(fv, "timerGuardQ12", -1);
                    int dup = 0;
                    for (int e = 0; e < p->semFadesN && !dup; e++)
                        if (p->semFades[e].fnGroup == fg &&
                            p->semFades[e].step == step &&
                            p->semFades[e].fadeOut == out &&
                            p->semFades[e].timestepF == ts) dup = 1;
                    if (dup) continue;
                    Sh1DmsSemFade *f = &p->semFades[p->semFadesN++];
                    f->step = step; f->fnGroup = fg;
                    f->fadeOut = out; f->timestepF = ts;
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
                        v = (int)ev->num; fg = 0; gd = 0;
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
                    if (ev && ev->type == JV_NUM) { v = (int)ev->num; fg = 0; }
                    else { v = jint(ev, "step", 0);
                           fg = jint(ev, "fnGroup", 0); }
                    int dup = 0;
                    for (int e = 0; e < p->semStepResetN && !dup; e++)
                        if (p->semStepReset[e].fnGroup == fg &&
                            p->semStepReset[e].step == v) dup = 1;
                    if (!dup && p->semStepResetN < SH1_DMS_SEM_STEPS) {
                        p->semStepReset[p->semStepResetN].step = v;
                        p->semStepReset[p->semStepResetN].fnGroup = fg;
                        p->semStepResetN++;
                    }
                }
                const JValue *crJ = jarr(drv, "crossfades");
                for (int i = 0; i < jcount(crJ); i++) {
                    const JValue *ev = jat(crJ, i);
                    int v, fg;
                    if (ev && ev->type == JV_NUM) { v = (int)ev->num; fg = 0; }
                    else { v = jint(ev, "step", 0);
                           fg = jint(ev, "fnGroup", 0); }
                    int dup = 0;
                    for (int e = 0; e < p->semCrossN && !dup; e++)
                        if (p->semCross[e].fnGroup == fg &&
                            p->semCross[e].step == v) dup = 1;
                    if (!dup && p->semCrossN < SH1_DMS_SEM_STEPS) {
                        p->semCross[p->semCrossN].step = v;
                        p->semCross[p->semCrossN].fnGroup = fg;
                        p->semCrossN++;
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
                    if (!cond || strcmp(cond, "unconditional") != 0)
                        continue;
                    int step = jint(jv, "step", 0);
                    int target = jint(jv, "target", 0);
                    int fg = jint(jv, "fnGroup", 0);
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
                    int c = cls && !strcmp(cls, "playing") ? 1 : 0;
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
                }
                /* the walk's step bound: the MAX step over EVERY row kind
                 * (the msgs alone stop at the last message — the trailing
                 * steps 13..24 run past it; the stepReset list is the real
                 * END) — PER FN GROUP (the sequential sub-drivers' own
                 * graphs) */
                {
                    int *mx = p->semMaxStep;
                    for (int i = 0; i < p->semMsgsN; i++)
                        if (mx[p->semMsgs[i].fnGroup] < p->semMsgs[i].step)
                            mx[p->semMsgs[i].fnGroup] = p->semMsgs[i].step;
                    for (int i = 0; i < p->semStatesN; i++)
                        if (mx[p->semStates[i].fnGroup] < p->semStates[i].step)
                            mx[p->semStates[i].fnGroup] = p->semStates[i].step;
                    for (int i = 0; i < p->semSpawnsN; i++)
                        if (mx[p->semSpawns[i].fnGroup] < p->semSpawns[i].step)
                            mx[p->semSpawns[i].fnGroup] = p->semSpawns[i].step;
                    for (int i = 0; i < p->semWaitsN; i++)
                        if (mx[p->semWaits[i].fnGroup] < p->semWaits[i].step)
                            mx[p->semWaits[i].fnGroup] = p->semWaits[i].step;
                    for (int i = 0; i < p->semSfxN; i++)
                        if (mx[p->semSfx[i].fnGroup] < p->semSfx[i].step)
                            mx[p->semSfx[i].fnGroup] = p->semSfx[i].step;
                    for (int i = 0; i < p->semTimersN; i++)
                        if (mx[p->semTimers[i].fnGroup] < p->semTimers[i].step)
                            mx[p->semTimers[i].fnGroup] = p->semTimers[i].step;
                    for (int i = 0; i < p->semFadesN; i++)
                        if (mx[p->semFades[i].fnGroup] < p->semFades[i].step)
                            mx[p->semFades[i].fnGroup] = p->semFades[i].step;
                    for (int i = 0; i < p->semStepIncN; i++)
                        if (mx[p->semStepInc[i].fnGroup] <
                            p->semStepInc[i].step)
                            mx[p->semStepInc[i].fnGroup] =
                                p->semStepInc[i].step;
                    for (int i = 0; i < p->semJumpsN; i++) {
                        if (mx[p->semJumps[i].fnGroup] < p->semJumps[i].step)
                            mx[p->semJumps[i].fnGroup] = p->semJumps[i].step;
                        if (mx[p->semJumps[i].fnGroup] <
                            p->semJumps[i].target)
                            mx[p->semJumps[i].fnGroup] =
                                p->semJumps[i].target;
                    }
                    for (int i = 0; i < p->semAGatesN; i++)
                        if (mx[p->semAGates[i].fnGroup] <
                            p->semAGates[i].step)
                            mx[p->semAGates[i].fnGroup] =
                                p->semAGates[i].step;
                    for (int i = 0; i < p->semAwaitsN; i++)
                        if (mx[p->semAwaits[i].fnGroup] <
                            p->semAwaits[i].step)
                            mx[p->semAwaits[i].fnGroup] =
                                p->semAwaits[i].step;
                    for (int i = 0; i < p->semTimerSetsN; i++)
                        if (mx[p->semTimerSets[i].fnGroup] <
                            p->semTimerSets[i].step)
                            mx[p->semTimerSets[i].fnGroup] =
                                p->semTimerSets[i].step;
                    for (int i = 0; i < p->semStepResetN; i++)
                        if (mx[p->semStepReset[i].fnGroup] <
                            p->semStepReset[i].step)
                            mx[p->semStepReset[i].fnGroup] =
                                p->semStepReset[i].step;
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
                for (int i = 0; i < p->semDmsReadsN; i++) {
                    const Sh1DmsSemDmsRead *r = &p->semDmsReads[i];
                    if (r->npc < 0 || r->npc >= SH1_DMS_SEM_SLOTS) continue;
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
                    printf("[cutscene] driver SEMANTICS armed (W122 walk: "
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
            } else {
                free(rows);
                free(anims);
            }
        }
    }
    glb_close(&g);
    return ok;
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
    if (!p->dms.path[0]) return;
    char base[64];
    dms_base_name(p->dms.path, base, sizeof(base));
    if (!strcmp(base, "OPEN")) {
        p->driver = &s_openDriver;
        return;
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
            return;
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
            return;
        }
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
const char *sh1_dms_driver_map_anm(const Sh1DmsPlayer *p, int *baseKf) {
    if (!p->driver) {
        /* W114-R2: the GLB driver's own map-ANM name/base FIRST. */
        if (p->glbMapAnmName[0]) {
            if (baseKf) *baseKf = p->glbMapAnmBaseKf;
            return p->glbMapAnmName;
        }
        if (p->tabIdx >= 0) {
            const Sh1DmsTabFile *tf = &k_dmsTabFiles[p->tabIdx];
            if (!tf->mapAnmName) { if (baseKf) *baseKf = 0; return NULL; }
            if (baseKf) *baseKf = tf->mapAnmBaseKf;
            return tf->mapAnmName;
        }
        if (baseKf) *baseKf = 0;
        return NULL;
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
 *
 * The flags + the wait seconds per GENERATED row ride this overlay
 * (keyed by the file's base name — the GLB rows and the compiled rows
 * are the same data, one overlay serves both walks). A file/row WITHOUT
 * an overlay entry keeps the standing (clamp, advance) default: the
 * contiguous-row class's engine forms (true,true)/(false,true) differ
 * only sub-tick there, and the re-assignment class (AMUSE2's 455 -> 10
 * hard cut, the engine's own `g_Cutscene_Timer = NO_VALUE` + the 0-floor
 * between sub-drivers, map6_s04_2.c:3014 + :3052) reproduces through
 * the cap clamp exactly as it did before. */
typedef struct {
    int8_t clampToEnd;      /* Event_CutsceneTimerAdvance.h:33-36 */
    int8_t autoAdvance;     /* :38-41 */
    float  waitSeconds;     /* the concurrent Event_WaitTimer's delay */
} Sh1DmsTabLaw;

/* NURSE2's 7 generated rows (map7_s01_2.c:431/:435/:449/:469/:479+480/
 * :488/:495 — the twin map7_s02_2.c:565/:569/:583/:604/:614+615/:623/
 * :630 identical; NURSE2 has NO consecutive duplicate triples, the
 * generated row i is the decomp's case row i verbatim). */
static const Sh1DmsTabLaw s_nurse2Laws[] = {
    { 1, 1, 0.0f },  /* row 0: case 2  (10,   0,  43, true,  true)  */
    { 1, 1, 0.0f },  /* row 1: case 3  (10,  44,  59, true,  true)  */
    { 1, 1, 0.0f },  /* row 2: case 5  (10,  60,  76, true,  true)  */
    { 1, 1, 0.0f },  /* row 3: case 7  (10,  77, 100, true,  true)  */
    { 1, 0, 0.3f },  /* row 4: case 9  (10, 101, 152, true, FALSE) +
                       * Event_WaitTimer(Q12(0.3f)) :480 — the state exit */
    { 0, 1, 0.0f },  /* row 5: case 11 (10, 101, 142, FALSE, true) :488 */
    { 1, 0, 0.0f },  /* row 6: case 13 (10, 101, 152, true, false) :495
                       * — the terminal hold (the fade + the trailing waits
                       * own the exit; the latch at the last row) */
};
/* NURSE1's 4 generated rows (map7_s01_2.c:275/:285/:289 (cases 4/6/7 —
 * the collapsed (0,20) class), :314/:321 (cases 12/14 — (22,97)), :330
 * (case 16 — (22,132)), :339 (case 18 — (133,157)); the twin
 * map7_s02_2.c:411/:421/:425/:448/:455/:464/:473 identical). The
 * class collapse: cases 4/6/7 all sit in the (0,20) window — case
 * 7's autoAdvance=T is the segment's exit (row 0 = {1,1}); cases
 * 12/14 sit in (22,97) — case 14's autoAdvance=T is the exit, and
 * clampToEnd=FALSE (the engine runs the timer PAST 97 unclamped,
 * the NURSE2 row-5 class; row 1 = {0,1}); case 8's DIRECT write
 * g_Cutscene_Timer = Q12(21.0f) (:296) is a case body, not a
 * TimerAdvance row — the engine's 20 -> 21 -> 22 walk lands on the
 * same 22 floor the row-1 clamp gives. Case 4's Event_WaitTimer
 * (Q12(0.8f)) :276 is a STATE exit (msg 17's gate) — encoding it as
 * row 0's waitSeconds would advance the cursor at t=0.8 and
 * floor-jump the timer 8 -> 22 (the engine's timer never jumps
 * inside the segment); it stays 0. */
static const Sh1DmsTabLaw s_nurse1Laws[] = {
    { 1, 1, 0.0f },  /* row 0 (0,20):  cases 4 (T,F,wait 0.8 STATE-only) /
                       * 6 (T,F) / 7 (T,T) — case 7's autoAdvance exits  */
    { 0, 1, 0.0f },  /* row 1 (22,97): cases 12 (F,F) / 14 (F,T) — case
                       * 14's autoAdvance exits; clampToEnd FALSE     */
    { 1, 1, 0.0f },  /* row 2 (22,132): case 16 (T,T) — the 97->132 walk  */
    { 1, 1, 0.0f },  /* row 3 (133,157): case 18 (T,T) — the terminal hold */
};
static const struct { const char *name; const Sh1DmsTabLaw *laws; int count; }
k_dmsTabLawFiles[] = {
    { "NURSE2", s_nurse2Laws, 7 },
    { "NURSE1", s_nurse1Laws, 4 },
    { NULL, NULL, 0 }
};

/* the row's law (NULL = the (clamp, advance, no-wait) default) */
static const Sh1DmsTabLaw *sh1_dms_tab_law(const char *base, int row) {
    if (!base || !base[0]) return NULL;
    for (int i = 0; k_dmsTabLawFiles[i].name; i++) {
        if (strcmp(k_dmsTabLawFiles[i].name, base) != 0) continue;
        if (row < 0 || row >= k_dmsTabLawFiles[i].count) return NULL;
        return &k_dmsTabLawFiles[i].laws[row];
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
 * use, sh1_playback_selfview.c:409-465). */
typedef struct {
    int32_t     atQ12;      /* the DMS timeline position of the case body */
    const char *chara;      /* the engine's spawned chara (NPC_CHARA(n)) */
    int         status;     /* the controller's ANIM_STATUS write */
} Sh1DmsNpcSetState;

/* NURSE2: map7_s01_2.c:426 (the twin map7_s02_2.c:560) — case 1, the
 * pre-advance state (timer 0, before case 2's (0,43) row):
 * SetState(&NPC_CHARA(0), 6) — NPC_CHARA(0) is the case-0 spawn
 * Chara_Spawn(Chara_BloodyLisa, 0, ...) (map7_s01_2.c:415). */
static const Sh1DmsNpcSetState s_nurse2NpcRows[] = {
    { 0, "BloodyLisa", 2 },
};
/* NURSE1: Lisa's NPC SetStates — map7_s01_2.c:293 (case 8, the timer
 * still 20 before the case's own g_Cutscene_Timer = Q12(21.0f) write
 * at :296), :309 (case 11, the timer 21 through the message cases
 * 9/10 — no advance), :334 (case 17, case 16's cap 132). LisaControl
 * 5/17/18 -> Model_AnimStatusKeyframeSet(LisaAnim_1/14/15, true,
 * ...) (lisa.c:140/:209/:214) = packed 3/29/31 (LISA_ANIM_INFOS rows
 * [3]/[29]/[31], lisa.h:63-100 — sh1_anm.c's NPC_LISA_ANIM_INFOS). */
static const Sh1DmsNpcSetState s_nurse1NpcRows[] = {
    { 81920,  "Lisa", 3 },   /* case 8  @ t=20 : LisaAnim_1/true  = 3  */
    { 86016,  "Lisa", 29 },  /* case 11 @ t=21 : LisaAnim_14/true = 29 */
    { 540672, "Lisa", 31 },  /* case 17 @ t=132: LisaAnim_15/true = 31 */
};
static const struct {
    const char *file; const Sh1DmsNpcSetState *rows; int count;
} k_dmsNpcSetStateFiles[] = {
    { "NURSE2", s_nurse2NpcRows, 1 },
    { "NURSE1", s_nurse1NpcRows, 3 },
    { NULL, NULL, 0 },
};

/* W127/F8: the playback-End queries — Player_AnimPlaybackStateGet /
 * Chara_AnimPlaybackStateGet's PoC twins (player.c:651-673 /
 * chara_util.c:87-192: PlayOnce => End iff keyframeIdx == the row's
 * endKeyframeIdx; BlendLinear => Blend; no table => Invalid). */
extern int  sh1_anm_player_playback_end(void);
extern int  sh1_anm_npc_playback_end(const char *charaName);
/* W127/F10: the runtime model re-bind — Chara_Load's PoC twin (the
 * chara instance's GLB re-bind: the FROM chara's instances render the
 * TO chara's model; NURSE1 case 19's Lisa -> BloodyLisa swap). */
extern int  sh1_anm_npc_rebind(const char *from, const char *to);
/* W122-A4: the dialogue XA fire/stop (sh1_audio.c — the unity order puts
 * sh1_audio.c before sh1_dms.c, so the externs resolve) */
extern int  sh1_audio_dialogue_xa_fire(int sfxId);
extern void sh1_audio_dialogue_xa_stop(void);
/* W127: the streaming query — Sd_AudioStreamingCheck's PoC twin (the
 * engine's CD-XA drive state; the walk's audio-gate rows key on it) */
extern int  sh1_audio_dialogue_xa_active(void);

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
static const Sh1DmsSemMsg *sem_msg_at(const Sh1DmsPlayer *p, int step) {
    for (int i = 0; i < p->semMsgsN; i++)
        if (p->semMsgs[i].fnGroup == p->semFnIdx &&
            p->semMsgs[i].step == step) return &p->semMsgs[i];
    return NULL;
}
static const Sh1DmsSemTimer *sem_timer_at(const Sh1DmsPlayer *p, int step) {
    for (int i = 0; i < p->semTimersN; i++)
        if (p->semTimers[i].fnGroup == p->semFnIdx &&
            p->semTimers[i].step == step) return &p->semTimers[i];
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
/* the fire: one audioCmd per page-Finish (the engine's own law) */
static void sem_fire_next(Sh1DmsPlayer *p, const Sh1DmsSemMsg *m) {
    int id = sem_audio_at(m, p->semAudioIdx);
    if (id < 0) return;
    if (p->semAudioIdx >= m->nAudio && getenv("FOGPOC_CUTTRACE"))
        fprintf(stderr, "[cuttrace] the READ-PAST fire: audioCmds[%d] = %d "
                "(the adjacent .data — the engine's own u8 cursor reads "
                "past the array end)\n", p->semAudioIdx, id);
    sh1_audio_dialogue_xa_fire(id);
    p->semAudioIdx++;
}
/* W127/F5: the live slot's chara (NULL = the slot is free) */
static const char *sem_slot_chara(const Sh1DmsPlayer *p, int slot) {
    if (slot < 0 || slot >= SH1_DMS_SEM_SLOTS) return NULL;
    return p->semSlots[slot][0] ? p->semSlots[slot] : NULL;
}

/* the SetState application — the engine's write: Chara_AnimStateSet
 * (chara_util.c:58-66 — the CONTROL state + model.stateStep = 0, the
 * one-shot gate). W127/F5: NPCn resolves through THE SLOT TABLE (the
 * engine's NPC_CHARA(n) = g_SysWork.npcs[n], chara.h:39 — filled by the
 * spawn timeline + the dmsReads seeds) — the DMS roster order stays the
 * documented FALLBACK only (the old law). The chara's OWN controller maps
 * the control state to the anim (k_npcStateMap). */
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
        if (charaName)
            for (int t = 0; t < K_NPC_STATE_MAP_N; t++)
                if (!strcmp(k_npcStateMap[t].chara, charaName) &&
                    k_npcStateMap[t].control == state) {
                    mapped = k_npcStateMap[t].status;
                    cite = k_npcStateMap[t].cite;
                    break;
                }
        printf("[cutscene] step %d: %s SetState %d (Chara_AnimStateSet,"
               " chara_util.c:58-66 — %s%s%s%s)\n", step, target, state,
               charaName ? "the slot chara is " : "",
               charaName ? charaName : "the slot has no attributed chara",
               mapped >= 0 ? "; the controller map fires below [" :
               (charaName ? "; NO controller map row (the honest "
                "no-map — the enemy controllers' law is the wave-2 "
                "follow-up)" : ""),
               mapped >= 0 ? (cite ? cite : "") : "");
        if (mapped >= 0)
            sh1_anm_npc_set_status(charaName, mapped);
        else if (charaName)
            fprintf(stderr, "[cutscene] step %d: %s (%s) SetState %d: "
                    "no k_npcStateMap row — the print-only law\n",
                    step, target, charaName, state);
    } else {
        /* F14's honest note: the PLAYER SetState rows fire at their CASE
         * steps, but the engine's own player anim-status writes ride the
         * TIMER-THRESHOLD schedule the drivers' Event_CharaAnimCmdExecute
         * sites drive (the resolved statuses at the wall moments the
         * walk's timer law reaches — sh1_dms_driver_anim_state's
         * last-atQ12<=timer law, the pre-W122 path that still stands
         * below); the walk prints the case-step site and the anim rows
         * own the write — a documented divergence, no behavior change
         * (both fire at the same wall moment for the timer-advance
         * steps; the class that differs is the msg-gated holds, where
         * the engine's own SetState ALSO waits for the step). */
        printf("[cutscene] step %d: %s SetState %d (Chara_AnimStateSet,"
               " chara_util.c:58-66 — the anim row via the controller)\n",
               step, target, state);
    }
}

/* the step's one-shot rows — fired ONCE per step visit (the entered
 * latch); the scrub-back re-arms (a replay re-fires, the PoC's viewer
 * semantics — the engine is linear) */
static void sem_enter_step(Sh1DmsPlayer *p) {
    int step = p->semStep;
    if (step < 0 || step >= SH1_DMS_SEM_STEPS) return;
    if (p->semEntered[step]) return;
    p->semEntered[step] = 1;
    const int fn = p->semFnIdx;
    /* W127/F11: THE DIRECT TIMER WRITE — g_Cutscene_Timer = Q12(x) (the
     * case body's own assignment, NURSE1 case 8's 21.0f,
     * map7_s01_2.c:296): applied verbatim BEFORE any gate reads the
     * timer (the msgs under the step gate at the RIGHT value — the old
     * walk left the timer at the prior row's cap, ~2 s of drift). */
    for (int i = 0; i < p->semTimerSetsN; i++) {
        const Sh1DmsSemTimerSet *t = &p->semTimerSets[i];
        if (t->fnGroup != fn || t->step != step) continue;
        p->timerQ12 = t->valueQ12;
        printf("[cutscene] step %d: g_Cutscene_Timer = %.3f (the DIRECT "
               "case-body write)\n", step, (double)t->valueQ12 / 4096.0);
    }
    for (int i = 0; i < p->semStatesN; i++) {
        const Sh1DmsSemState *s = &p->semStates[i];
        if (s->fnGroup != fn || s->step != step) continue;
        sem_setstate_apply(p, step, s->target, s->state);
    }
    /* W127/F8: the playtoend form's SetState (Event_CharaAnimPlayToEnd's
     * sub-state 0 = SetState + inc, events_util.c:715-731) */
    for (int i = 0; i < p->semAwaitsN; i++) {
        const Sh1DmsSemAwait *a = &p->semAwaits[i];
        if (a->fnGroup != fn || a->step != step || !a->form) continue;
        sem_setstate_apply(p, step, a->target, a->state);
    }
    for (int i = 0; i < p->semSpawnsN; i++) {
        const Sh1DmsSemSpawn *s = &p->semSpawns[i];
        if (s->fnGroup != fn || s->step != step) continue;
        const char *chara = (!strncmp(s->chara, "Chara_", 6) &&
                             s->chara[6]) ? s->chara + 6 : s->chara;
        if (s->kind == 0) {
            /* the SPAWN — the engine's first-free-slot allocation
             * (spawn.c:79-101: NPC_CHARA(i).model.charaId ==
             * Chara_None -> the slot takes the chara) */
            int slot = -1;
            for (int n = 0; n < SH1_DMS_SEM_SLOTS && slot < 0; n++)
                if (!p->semSlots[n][0]) slot = n;
            printf("[cutscene] step %d: Chara_Spawn %s (spawn.c:79-101 — "
                   "the first-free-slot law)%s\n", step, s->chara,
                   slot >= 0 ? "" : " — NO FREE SLOT (8 live)");
            if (slot >= 0)
                snprintf(p->semSlots[slot], sizeof(p->semSlots[0]),
                         "%s", chara);
        } else {
            /* the LOAD / FSIMAGE — W127/F10: the model swap. The engine
             * loads the chara model (spawn.c:14-19 -> WorldGfx_CharaLoad
             * registers registeredCharaModels[charaId], draw.c:1187) —
             * a load with a LATER spawn row of the same chara is the
             * PRELOAD (AMUSE2's case-10 Flauros load feeds the case-25
             * spawn); a load with NO later spawn is the SWAP class
             * (NURSE1 case 19's Chara_Load(1, Chara_BloodyLisa) — the
             * DMS-driven Lisa becomes BloodyLisa for the finale). */
            int laterSpawn = 0;
            for (int e = 0; e < p->semSpawnsN && !laterSpawn; e++)
                if (p->semSpawns[e].fnGroup == s->fnGroup &&
                    p->semSpawns[e].kind == 0 &&
                    !strcmp(p->semSpawns[e].chara, s->chara))
                    laterSpawn = 1;
            if (laterSpawn) {
                printf("[cutscene] step %d: Chara_%s %s (the preload for "
                       "the later Chara_Spawn — spawn.c:14-19)\n",
                       step, s->kind == 2 ? "FsImageCalc" : "Load",
                       s->chara);
            } else {
                printf("[cutscene] step %d: Chara_%s %s (the SWAP class — "
                       "the runtime model re-bind, spawn.c:14-19 + "
                       "draw.c:1187 registeredCharaModels)\n",
                       step, s->kind == 2 ? "FsImageCalc" : "Load",
                       s->chara);
                for (int n = 0; n < SH1_DMS_SEM_SLOTS; n++) {
                    if (!p->semSlots[n][0]) continue;
                    if (!strcmp(p->semSlots[n], chara)) continue;
                    if (sh1_anm_npc_rebind(p->semSlots[n], chara)) {
                        printf("[cutscene]   slot %d: %s -> %s (the GLB "
                               "re-bind)\n", n, p->semSlots[n], chara);
                        snprintf(p->semSlots[n],
                                 sizeof(p->semSlots[0]), "%s", chara);
                    }
                }
            }
        }
    }
    /* W127/F5: the SLOT FREE — Chara_ModelCharaIdClear(&NPC_CHARA(n))
     * (spawn.c:128-140): the slot empties for the next spawn
     * (AMUSE2 case 29 frees slot 1 before Dahlia's case-45 spawn). */
    for (int i = 0; i < p->semClearsN; i++) {
        const Sh1DmsSemClear *c = &p->semClears[i];
        if (c->fnGroup != fn || c->step != step) continue;
        if (c->npc < 0 || c->npc >= SH1_DMS_SEM_SLOTS) continue;
        printf("[cutscene] step %d: Chara_ModelCharaIdClear(&NPC_CHARA(%d))"
               " — slot %d freed (%s)\n", step, c->npc, c->npc,
               p->semSlots[c->npc][0] ? p->semSlots[c->npc] : "already free");
        p->semSlots[c->npc][0] = 0;
    }
    for (int i = 0; i < p->semSfxN; i++) {
        const Sh1DmsSemSfx *s = &p->semSfx[i];
        if (s->fnGroup != fn || s->step != step) continue;
        printf("[cutscene] step %d: SD_Call(%d)\n", step, s->sfxId);
        if (s->sfxId == 19) sh1_audio_dialogue_xa_stop();
        else if (s->sfxId >= 4096) sh1_audio_dialogue_xa_fire(s->sfxId);
    }
}

/* the END — the default clause (the stepReset markers + the past-the-
 * last-step walk + the sfxCall-19 exit) */
static void sem_end(Sh1DmsPlayer *p) {
    if (p->ended) return;
    p->ended = 1;
    sh1_audio_dialogue_xa_stop();
    /* W127/F5: the default-clause slot frees — Chara_ModelCharaIdClear
     * sites in the default arm (NURSE1's k_dmsNpcClear) */
    for (int i = 0; i < p->semClearsN; i++) {
        const Sh1DmsSemClear *c = &p->semClears[i];
        if (c->step != -1 || c->npc < 0 || c->npc >= SH1_DMS_SEM_SLOTS)
            continue;
        printf("[cutscene] the END: Chara_ModelCharaIdClear(&NPC_CHARA(%d))"
               " — slot %d freed\n", c->npc, c->npc);
        p->semSlots[c->npc][0] = 0;
    }
    printf("[cutscene] driver walk: the DEFAULT clause — the cutscene "
           "END (step %d)\n", p->semStep);
}

static void sh1_dms_sem_walk(Sh1DmsPlayer *p, double dt) {
    int guard = 0;
    while (guard++ < 64) {
        int step = p->semStep;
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
         * bound). W127/F3: a sequential sub-driver's END hands off to
         * the NEXT fn group's step 0 (the engine's own two-fn drivers:
         * AQRM part 1 completes -> the part-2 driver fn_800D3420's
         * case 0 (its own g_Cutscene_Timer3 = Q12(96.0f) seed,
         * map4_s01_2.c:826) — the timer + the slot table carry over,
         * the entered latch + the audioIdx (each fn's OWN audioIdx
         * variable) reset. The LAST group's END = the cutscene END. */
        if (step < 0 ||
            step > (p->semFnIdx < SH1_DMS_SEM_FNS ?
                    p->semMaxStep[p->semFnIdx] : 0) ||
            sem_step_in(p, p->semStepReset, p->semStepResetN, step)) {
            if (p->semFnIdx + 1 < p->semFnGroups) {
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] fn group %d END — the "
                            "sequential hand-off to group %d step 0\n",
                            p->semFnIdx, p->semFnIdx + 1);
                p->semFnIdx++;
                p->semStep = 0;
                memset(p->semEntered, 0, sizeof(p->semEntered));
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
            if (getenv("FOGPOC_CUTTRACE"))
                fprintf(stderr, "[cuttrace] step %d: StateStepSet -> %d "
                        "(the JUMP law — the linear walk is WRONG here)\n",
                        step, p->semJumps[i].target);
            p->semStep = p->semJumps[i].target;
            p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
            return;   /* the engine's tick ends at the case's own break */
        }
        /* the immediate fall-through (SysWork_StateStepIncrement(0) —
         * the case ends with the increment; the NEXT case's body runs
         * within the same tick). W127: a step carrying an AUDIO GATE owns
         * its own advance (`if (Sd_AudioStreamingCheck() != None) break;
         * SysWork_StateStepIncrement(0);` — NURSE2 case 14,
         * map7_s01_2.c:500-505): the increment is GATED, the immediate
         * form would fast-forward the hold the engine never skips. */
        if (!sem_agate_at(p, step) &&
            sem_step_in(p, p->semStepInc, p->semStepIncN, step)) {
            p->semStep = step + 1;
            continue;
        }
        /* the gates — the engine's case-body order                       */
        /* (a) the MESSAGE (Event_DisplayMapMsgWithAudio — events_util.c:
         * 564-576): the display blocks the step; each Finish fires the
         * next audioCmd (W127/F9: INCLUDING the read-past adjacent
         * entries); SelectEntry0 advances */
        const Sh1DmsSemMsg *m = sem_msg_at(p, step);
        if (m && m->nPages > 0) {
            if (p->semMsgIdx != m->msgIdx) {
                /* the INIT — Gfx_MapMsg_Draw's first call returns Finish
                 * (map_msg.c:96-120) -> the FIRST audioCmd fires         */
                p->semMsgIdx = m->msgIdx;
                sh1_mapmsg_start(&p->msg, m->pages[0]);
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
                printf("[cutscene] msg %d starts at step %d (%d page(s), "
                       "%d line(s) left)\n", m->msgIdx, step, m->nPages,
                       m->nAudio + m->nAdj - (p->semAudioIdx - 1 > 0 ?
                                   p->semAudioIdx - 1 : 0));
                return;   /* the engine's init tick displays nothing else
                           * (the same-tick start+tick lead — A2-F5) */
            }
            int prevChain = p->msg.chainIdx;
            int fin = sh1_mapmsg_tick(&p->msg, dt);
            if (p->msg.chainIdx > prevChain) {
                /* a PAGE advanced (map_msg.c:229-283): SD_Call(19) stops
                 * the line + the Finish return fires the NEXT audioCmd   */
                sh1_audio_dialogue_xa_stop();
                sem_fire_next(p, m);
            }
            if (fin) {
                /* SelectEntry0 — the message ENDS; the step advances    */
                sh1_audio_dialogue_xa_stop();
                p->semMsgIdx = -1;
                p->semStep = step + 1;
                p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                continue;
            }
            /* W103-A: the INPUT-GATED page — the ~J-less form. The page
             * never arms the display timer (text_draw.c:802-841 arms it
             * only inside the ~J parse), so the engine's auto-finish
             * (map_msg.c:163-184 `audioType != None && mapMsgTimer == 0`)
             * can never fire: the page waits for the CONTROLLER (the
             * skip/enter paths, map_msg.c:178-227). The headless replay
             * has no controller — the walk's own never-stall law (the
             * (b2)/(f) nominal-hold class): after 1.0 s of display take
             * the SAME transition the engine's skip takes (the '\0'
             * form chains — map_msg.c:229-236 — with the SD_Call(19)+
             * next-audioCmd the Finish return fires; the ~E form
             * finishes — :178-187 -> SelectEntry0). Without this,
             * GARAGE1's plain item texts (msg 54 @step 1, msg 24 @6,
             * msg 26 @7 — map5_s03_2.c:348/:374/:385) froze the walk
             * at step 1 forever (the E2E: 30 s of steptrace stuck at
             * step 0..1, no END). */
            if (p->msg.active && p->msg.timerQ12 < 0) {
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    if (sh1_mapmsg_input_advance(&p->msg)) {
                        /* the chained form — the Finish return: stop the
                         * line + fire the NEXT audioCmd (the plain rows
                         * carry none — nAudio 0 — the guards hold)      */
                        sh1_audio_dialogue_xa_stop();
                        sem_fire_next(p, m);
                    } else {
                        /* SelectEntry0 — the message ENDS             */
                        sh1_audio_dialogue_xa_stop();
                        p->semMsgIdx = -1;
                        p->semStep = step + 1;
                        p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                        continue;
                    }
                }
            }
            /* the message still displaying: the step HOLDS (the case's
             * other gates run concurrently in the engine — the timer
             * advances WITH the message; the WAIT can also fire)        */
        }
        /* (b) the TIMER (Event_CutsceneTimerAdvance — the VERBATIM law,
         * Event_CutsceneTimerAdvance.h:17-43) */
        const Sh1DmsSemTimer *t = sem_timer_at(p, step);
        if (t) {
            if (getenv("FOGPOC_TIMDBG"))
                fprintf(stderr, "[timdbg] step %d: timer %0.2f row(from %d "
                        "rate %d cap %d clamp %d auto %d)\n", step,
                        (double)p->timerQ12 / 4096.0, t->fromQ12,
                        t->rateQ12, t->capQ12, t->clamp, t->autoAdv);
            if (p->timerQ12 < t->fromQ12) {
                p->timerQ12 = t->fromQ12;   /* the clamp-up: no advance  */
            } else {
                p->timerQ12 += DMS_Q12_MULT_PRECISE(DMS_DT_Q12(dt),
                                                    t->rateQ12);
                if (p->timerQ12 > t->capQ12) {
                    if (t->clamp) p->timerQ12 = t->capQ12;
                    if (t->autoAdv) {
                        p->semStep = step + 1;
                        p->semWaitAcc = p->semFadeAcc = p->semHoldAcc = 0.0;
                        continue;
                    }
                }
            }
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
            if (!otherGate) {
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    continue;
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
                pb = sh1_anm_player_playback_end();
            } else if (!strncmp(aw->target, "NPC", 3) == 0) {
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
                continue;
            }
            if (pb < 0) {             /* never-stall: no chara to end */
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    continue;
                }
            }
        }
        /* (c) the WAIT (Event_WaitTimer — events_util.c:87-95: the
         * accumulator + the strict > test; incSubStep=FALSE advances the
         * MAIN step) */
        const Sh1DmsSemWait *w = sem_wait_at(p, step);
        if (w) {
            p->semWaitAcc += dt;
            if (p->semWaitAcc > w->seconds) {
                p->semStep = step + 1;
                p->semWaitAcc = 0.0; p->semFadeAcc = p->semHoldAcc = 0.0;
                continue;
            }
        }
        /* (d) the FADE (Event_ScreenFadeCmd — events_util.c:215-291: the
         * Wait branch advances the MAIN step at the fade's completion;
         * the fadeTimestep is the fade's own duration — the Q12(0.0)
         * form is instant). W128-C: THE TIMER-GUARDED FADE — a row
         * carrying timerGuardQ12 >= 0 arms only once the timeline passes
         * the guard (ENDC case 12, map7_s03_3.c:7965-7971: the engine
         * walks the 124->400 row ~11.7 s BEFORE the 0.3 s fade arms
         * past Q12(375.0f) — firing the fade at the first tick cut 117
         * frames of the ending's timeline). */
        const Sh1DmsSemFade *f = sem_fade_at(p, step);
        if (f && (f->timerGuardQ12 < 0 ||
                  p->timerQ12 > f->timerGuardQ12)) {
            p->semFadeAcc += dt;
            if (p->semFadeAcc >= f->timestepF) {
                p->semStep = step + 1;
                p->semWaitAcc = 0.0; p->semFadeAcc = p->semHoldAcc = 0.0;
                continue;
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
            int active = sh1_audio_dialogue_xa_active();
            if (ag->cls == 0) {                 /* none: hold while active */
                if (!active) {
                    if (getenv("FOGPOC_CUTTRACE"))
                        fprintf(stderr, "[cuttrace] step %d: the audio gate "
                                "opens (no stream) — advance\n", step);
                    p->semStep = step + 1;
                    p->semWaitAcc = 0.0;
                    p->semFadeAcc = p->semHoldAcc = 0.0;
                    continue;
                }
            } else {                             /* playing: wait-for-start */
                if (active) {
                    p->semStep = step + 1;
                    p->semWaitAcc = 0.0;
                    p->semFadeAcc = p->semHoldAcc = 0.0;
                    continue;
                }
                p->semHoldAcc += dt;   /* never-stall: no payload, no CD */
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    continue;
                }
            }
        }
        /* (e) the CROSSFADE (Bgm_CrossfadeToTrack — bgm_utils.c:24-64:
         * the sub-machine walks its own cases 0->1->2->3 — case 0
         * (the not-active branch: StepSet(1,3)) or the mute+SD_Call(23)
         * then Sd_BgmSet chain — the MAIN step advances at case 3
         * (`SysWork_StateStepIncrement(0)`, bgm_utils.c:62-64) after the
         * ~3 SUB-STEP TICKS; the practical duration is ~4 ticks
         * (4/30 s) — W127/F8 replaces the old nominal 1.0 s hold
         * with the engine's own tick count). */
        if (sem_step_in(p, p->semCross, p->semCrossN, step)) {
            p->semCrossAcc += dt;
            if (p->semCrossAcc >= 4.0 / 30.0) {
                p->semStep = step + 1;
                p->semWaitAcc = p->semFadeAcc = p->semCrossAcc = p->semHoldAcc = 0.0;
                continue;
            }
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
                if (p->semSpawns[i].fnGroup == p->semFnIdx &&
                    p->semSpawns[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semSfxN && !anyRow; i++)
                if (p->semSfx[i].fnGroup == p->semFnIdx &&
                    p->semSfx[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semAwaitsN && !anyRow; i++)
                if (p->semAwaits[i].fnGroup == p->semFnIdx &&
                    p->semAwaits[i].step == step) anyRow = 1;
            for (int i = 0; i < p->semTimerSetsN && !anyRow; i++)
                if (p->semTimerSets[i].fnGroup == p->semFnIdx &&
                    p->semTimerSets[i].step == step) anyRow = 1;
            if (p->semAGatesN > 0 && sem_agate_at(p, step))
                anyRow = 1;    /* W127: the audio gate owns the hold */
            if (!anyRow && !sem_step_in(p, p->semCross, p->semCrossN, step)) {
                p->semHoldAcc += dt;
                if (p->semHoldAcc >= 1.0) {
                    p->semHoldAcc = 0.0;
                    p->semStep = step + 1;
                    continue;
                }
            }
        }
        /* no gate completed this tick — the step HOLDS (the engine's
         * steady state: the case runs its per-tick effects)            */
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
     * message Finish). The anim-status rows (the map-ANM writes — the
     * timer-driven anims[] + the NPC rows) keep firing below UNCHANGED
     * (their own timer-driven law: the statuses resolve at the same wall
     * moments the walk's timer law reaches). The old timer-row walks
     * (the compiled driver / the GLB rows / the generated tables) stand
     * down — they are the no-semantics fallback. */
    int semWalk = (p->semMsgsN > 0 || p->semTimersN > 0 ||
                   p->semStatesN > 0);
    if (semWalk) {
        sh1_dms_sem_walk(p, dt);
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
         * The walk's own timerSteps + the stepReset END own the bound;
         * the negative clamp stands. */
        if (p->timerQ12 < 0) p->timerQ12 = 0;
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
    if (p->timerQ12 < 0) p->timerQ12 = 0;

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
        int npcCount = 0;
        for (int i = 0; k_dmsNpcSetStateFiles[i].file; i++)
            if (!strcmp(k_dmsNpcSetStateFiles[i].file, base)) {
                npcRows = k_dmsNpcSetStateFiles[i].rows;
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
                if (getenv("FOGPOC_CUTTRACE"))
                    fprintf(stderr, "[cuttrace] NPC anim row %d fires at "
                            "timer=%0.2f -> '%s' status %d\n",
                            row, (double)p->timerQ12 / 4096.0,
                            npcRows[row].chara, npcRows[row].status);
                sh1_anm_npc_set_status(npcRows[row].chara,
                                       npcRows[row].status);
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
             * semantics, documented) */
            if (p->drvPhase != 0) {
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
            }
            break;
        case 12:
            if (sh1_mapmsg_tick(&p->msg, dt)) {
                p->drvPhase = 13;     /* state 13: WaitTimer(1.0) */
                p->phaseWait = 0.0;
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
            }
            break;
        default: /* 99 — the released end: the latch holds */
            p->ended = 1;
            break;
        }
    } else {
        /* the no-sub-machine drivers (and the single-rate fallback):
         * the W98/B3-F1 law — `ended` at the driver's final cap.
         * W122-A4: under the semantics walk the END is the WALK's own
         * (the default clause at the stepReset marker) — this old
         * timer-cap latch fired at the DMS-timeline end (157) while the
         * message-gated steps were still running, suppressing the walk's
         * own sem_end latch/print. */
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

/* The render camera: DMS engine frame (Y-down, meters Q12) -> the PoC's
 * GLB frame (x, -y, -z — the camera_roads.py axis map) + fovDeg =
 * 2*atan(112/projDist) (the 224-line NTSC progressive half-height; the
 * projDist goes to SetGeomScreen VERBATIM in the engine — camera_roads.py
 * dms_fov_deg, the same conversion). projDist <= 0 never occurs in the rip
 * (corpus min 127, AMUSE2; all 44 files positive) but a CORRUPT-but-loading
 * file could produce one, and 2*atan(112/negative) is NaN fov — the
 * 53.1301 deg NTSC default is the documented fallback. */
static void sh1_dms_player_apply(const Sh1DmsPlayer *p, CamOverrideFixed *ovr) {
    int32_t pos[3], look[3];
    int32_t proj = dms_camera_targets_get(pos, look, p->timerQ12, &p->dms);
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

/* ---- the CSV audit (the design doc §6 "--dump audit ... mirroring the
 * engine's --cam-dump practice") — one row per (playback frame x actor):
 * frame, playback t, the DMS camera sample, then the actor's TRS. Engine
 * frame throughout (Y-down); rotations in Q3.12 degrees. */
static int sh1_dms_dump_csv(const Sh1Dms *d, const char *path) {
    FILE *fp = fopen(path, "w");
    if (!fp) { fprintf(stderr, "cannot write %s\n", path); return 0; }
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
    printf("cutscene-dump: %d frames x %d actor%s -> %s\n",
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
 *  zero state of Dms_CharacterTransformGet, dms.c:66-69). */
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

/* the aim math's magnitude term — Math_Vector2MagCalcSafeQ6 (the decomp's
 * safe 2D magnitude the drivers pass the XZ delta through; the Q6-safe
 * form's overflow guard only matters at the engine's 2^25 headroom, far
 * beyond any cutscene light pair — the plain integer form is used here,
 * documented at the caller) */
static int32_t dms_vec2_mag(int32_t x, int32_t z) {
    return (int32_t)(sqrt((double)x * (double)x + (double)z * (double)z) + 0.5);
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

/* ---- W117: the drivers' case-table NPC MODEL-CLEAR laws -------------------
 * The overlay drivers REMOVE their own cutscene NPC mid-scene — the engine's
 * "the actress leaves the stage" beat. NURSE2 case 8, VERBATIM
 * (map7_s01_2.c:472-476):
 *   case 8:
 *       Event_CharaAnimCmdExecute(CharaAnimCmd_SetState, &PLAYER_CHARA(), 158, false);
 *       Chara_ModelCharaIdClear(&NPC_CHARA(0), 0, 0);
 *       Sfx_WithFlagsPlay(Sfx_DoorCloseM7S01, &g_WorldObject_Door.position, ...);
 *       SysWork_StateStepIncrement(0);
 * Chara_ModelCharaIdClear (spawn.c:128-142) sets model.charaId = Chara_None;
 * the draw law is npc_main.c:251-260 (`if (curNpc->model.charaId ==
 * Chara_None || ...) continue;` — the whole record is skipped, the :362-365
 * WorldGfx_CharaDraw never runs; the same loop runs during the cutscene,
 * game_sys_states.c:182-183). The cleared NPC is the driver's own case-0
 * spawn (map7_s01_2.c:415 Chara_Spawn(Chara_BloodyLisa, ...) — the "BLS"
 * DMS entry's chara). The timing: case 7's Event_CutsceneTimerAdvance(...
 * Q12(100.0f), true, true) (map7_s01_2.c:469) autoAdvances at timer > 100
 * (Event_CutsceneTimerAdvance.h:31-41, STRICT >); the case-8 body runs the
 * NEXT tick — the tick with the timer held at exactly 100.0 still draws her,
 * the clear is live from the first tick past it. clearAtQ12 is that
 * boundary: cleared iff timer > clearAtQ12 (STRICT).                    */
static const struct {
    const char *dms;          /* the DMS base name (the driver's file)     */
    const char *entry;         /* the 4-char NPC entry the driver clears   */
    int32_t     clearAtQ12;    /* the case-8 boundary (timer > this)       */
} k_dmsNpcClear[] = {
    /* NURSE2: case 8 at the 100.0 boundary — the door-slam tick (the
     * Sfx_DoorCloseM7S01 fires the same case; the ADOOR track's own kf 25
     * = rot 0, the slammed door, lands on the same frame). */
    { "NURSE2", "BLS", DMS_Q12(100.0f) },
};

/** The cutscene's NPC MODEL-CLEAR (the engine's Chara_ModelCharaIdClear law
 *  at the driver's own case boundary). Returns 1 when the chara paired to
 *  the named DMS entry is model-cleared at the player's timer (the chara's
 *  draw is skipped — npc_main.c:256's `continue`); 0 = drawn (no law for
 *  the file, the entry is not the driver's NPC, or the timer has not passed
 *  the case boundary — the boundary tick itself still draws).
 *  FOGPOC_NPCLEAR=1 is the A/B EVIDENCE toggle (default OFF = the engine
 *  law verbatim): it bypasses the clear so a shot can show what the law
 *  removes — at NURSE2's t=10+ the slammed door (ADOOR kf 25, rot 0)
 *  already covers her region, so the toggled frame shows the closed-door
 *  room exactly like the engine's own post-clear frames. */
int sh1_dms_npc_model_cleared(const Sh1DmsPlayer *p, const char *dmsEntryName)
{
    {
        static int s_npclear = -1;
        if (s_npclear < 0) s_npclear = getenv("FOGPOC_NPCLEAR") ? 1 : 0;
        if (s_npclear) return 0;
    }
    if (!p || !p->dms.buf || !dmsEntryName) return 0;
    char base[64];
    dms_base_name(p->dms.path, base, sizeof(base));
    for (int i = 0; i < (int)(sizeof(k_dmsNpcClear) / sizeof(k_dmsNpcClear[0]));
         i++) {
        if (strcmp(base, k_dmsNpcClear[i].dms) != 0) continue;
        if (strncmp(dmsEntryName, k_dmsNpcClear[i].entry, 4) != 0) continue;
        return p->timerQ12 > k_dmsNpcClear[i].clearAtQ12;
    }
    return 0;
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
    if (!fp) { fprintf(stderr, "cannot write %s\n", path); return 0; }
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
    printf("cutscene-light-dump: %d frames (LIGH %s, L_IN %s) -> %s\n",
           d->totalFrames, idxL >= 0 ? "present" : "absent",
           idxI >= 0 ? "present" : "absent", path);
    return 1;
}
