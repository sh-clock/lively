/* ==================================================================== */
/* SCENE MODEL — GLTF-native (loaded straight from the GLB at runtime)    */
/* ==================================================================== */
#include "sh1_log.h" /* W155: the canonical log law */
#include "sh1_vcam.h"   /* W82: VcRoadData — the SH1X.cameras.zones parse */
typedef struct {
    int w, h;
    uint32_t off;             /* RGBA8 blob in Scene.texBlob */
} TexInfo;

/* W103 (the CLUT/4-8bpp/texture-window pipeline item): the raw engine
 * texture payload, verbatim from the material extras' SH1X.rawTex block
 * (the converter's additive emission — the RGBA8 image stays the glTF
 * default). The mesh raster consumes it as the GPU's own texel source:
 * the 4bpp/8bpp sheet bytes, the packet's own CLUT row, and the GPU
 * texture-window {and,or} mask pair. See sh1_raster.c rawtex_entry for
 * the decode law (swanstation gpu_sw_backend.cpp:87-124).             */
typedef struct {
    uint8_t  *sheet;        /* owned: the TIM img_data bytes, row-major    */
    int       sheetW, sheetH; /* texel dims (4bpp: img_w * 4)             */
    int       bpp;          /* 4 or 8                                     */
    uint16_t *clut;         /* owned: the packet's own CLUT row            */
    int       clutN;        /* the row's entry count (16 for 4bpp)        */
    int       stp;          /* the material's STP class (the variant key) */
    uint8_t   andX, orX;    /* the GPU texture-window mask, X axis        */
    uint8_t   andY, orY;    /* ... Y axis — the engine's never-written    */
} RawTexInfo;               /* register default = 255/0 (the identity)    */

typedef struct {
    int texIdx;
    /* W103 (the CLUT/4-8bpp/texture-window pipeline item): the raw engine
     * texture payload the converter now ALSO embeds per-material (the
     * material extras' SH1X.rawTex block — the 4bpp/8bpp sheet bytes, the
     * packet's own CLUT row, the GPU texture window). Present = the mesh
     * raster decodes every texel through the GPU's own texel pipeline (the
     * runtime nibble/byte -> CLUT lookup + the TWIN mask law, sh1_raster.c
     * rawtex_entry); absent = the pre-expanded RGBA8 blob (the converter's
     * offline CLUT+TWIN expansion — the graceful no-op fallback for GLBs
     * predating W103 and for the families the raw emission does not cover
     * — the leaf billboards, the waterLive/waterAdd special paths).       */
    int hasRawTex;          /* 1 = rawTex below is valid                   */
    RawTexInfo rawTex;      /* the raw payload (see the struct above)      */
    /* v14: three engine-exact STP classes (derived from the decomp draw
     * paths + the converter's material encoding, v10ipd2gltf.py):
     *   0 = OPAQUE — engine non-STP prims (Gfx_MeshDraw else-branch:
     *        setSemiTrans(poly3,1) textured quad over the opaque fog G4
     *        base). Converter guarantees no alpha<255 texels.
     *   1 = MASK   — engine Gfx_BillboardDraw leaf quads: ST CLEAR
     *        (opaque punch-through; texel index 0 / 0x0000 only hole),
     *        doubleSided, ordered per quad by the CENTER depth bucket.
     *   2 = BLEND  — engine STP prims (pack byte7 bit7 -> prim
     *        bits1.flags & 0x8000, Gfx_MeshDraw STP branch): textured GT4
     *        drawn ST CLEAR (holes only) + the semi-trans fog G4 veil on
     *        top, both inserted at the per-quad OTZ bucket = MAX vertex
     *        SZ (Q8) >> (otShift+2). NOT an ABE/semi-transparent-textured
     *        draw: func_8005AC50 (code 0x3C|isTransparent*2, the true
     *        ST-bit path) is only reached via field_B_0 models — this
     *        room's IPD has field_B_0=0 for ALL 32 objects (verified by
     *        parsing THRF9FD.IPD), so every STP quad renders opaque
     *        texels + holes + veil, exactly like v13's composite. */
    int alphaMode;            /* 0 = OPAQUE, 1 = MASK (billboard), 2 = BLEND (STP) */
    int waterLive;            /* v33: SH1X.waterLive — the DWAVE material the
                               * engine redirects to the animated tile   */
    int waterAdd;             /* v46-2/W71: SH1X.waterAdd — the field_B_4==2
                               * additive-glow floor material (func_80059D50(2)
                               * -> func_80059E34 case 2: flat UNITY
                               * packedColor 0x2E808080, semi ALWAYS, tpage
                               * own|0x20 = 4bpp CLUT ABR-1 ADDITIVE, z-sorted
                               * bucket; per-texel gate = the CLUT STP bit).
                               * Corpus: APU0002 DRL2_ILI, RSU01FF FLOOR4_I,
                               * SC00FF G_HIDE_I/R_HIDE_I, SPU0401 REF_NEAR */
    int waterLiveUvTile;       /* v45: 1 = the GLB's TEXCOORD_0 is TILE-relative
                               * (u/32, (v-224)/32 — the floor.uvUnits extras
                               * present); 0 = the v33..v44 legacy form
                               * (sheet-normalized u/128, v/64 — the render
                               * path still un-mangles those) */
    /* W179 (chara-transparency audit): the ilm2gltf chara-GLB material
     * extras — sh1xStp (the material group's own baked ILM prim STP bit:
     * the file-shipped semi-transparency class — GhostChildAlessa's
     * TAR.ILM ships 467/467 prims AB-flagged, the V2 census) and
     * sh1xBlendMode (the CHARA_FILE_INFOS materialBlendMode % 4 of the
     * conversion row, draw.c:1238: 0 Average / 1 Additive / 2
     * Subtractive; -1 = the extra is absent — every room GLB). The
     * renderer's chara pass-select consumes both. */
    int charaStp;              /* 1 = the ILM prim STP bit (the material's
                                * texture is the alpha-127 blend-class
                                * decode) */
    int charaAbr;              /* the chara's blend mode (0/1/2; -1 absent) */
} MaterialInfo;

typedef struct {
    int matIdx, vbase, vcount, ibase, icount;
    mat4 model;               /* composed node transform (glTF column-major) */
    char name[64];            /* GLTF node name (model instance + mesh idx)  */
    int otBase;               /* per-model OT section base (engine
                                func_80057090 -> func_800571D0, read from
                                the node extras — v24, was the v16 table)  */
    int buffer;               /* v24: SH1X model-buffer index of this
                                instance (-1 = not tagged: legacy GLB)      */
    int objIdx;               /* W167b: SH1X.objIdx — the model instance
                                (modelOrder/modelInfo index) this node's
                                buffer instance carries (-1 = untagged)     */
    float instAnchor[3];      /* W167b: the MODEL INSTANCE's Q8-grid GTE feed
                                anchor (glTF axes, meters) — ONE per
                                (buffer, objIdx): every material group /
                                mesh buffer of an instance shares it, so the
                                composed view translation truncates
                                identically for all of them; hasInstAnchor
                                = 0 keeps the legacy per-item centroid     */
    int hasInstAnchor;
    int addSeq;               /* v24: engine add slot (WorldMap_Draw order)  */
    int isBillboard;          /* v24: node tagged as billboard anchor mesh    */
    int animIdx;              /* v26.3: index into Sh1x.anims driving this
                                 item's rotation (by node name = engine
                                 WorldObject model name), -1 = none      */
    int animInst;             /* v27: instance index within the anim (the
                                 engine's per-copy phase/index i)          */
    int posedInst;            /* v27.2: the posed node extras' authoritative
                                 animInst (rip emission order)             */
    int cutsceneOnly;          /* v27.2: node extras cutsceneOnly — hidden at
                                 engine-fresh (map7_s02 beans)             */
    int nbMerged;              /* v43 (E-03-1 + E-03-2): item merged from a
                                 mapLink neighbor GLB — (a) its billboard
                                 anchors must NOT inherit the MAIN room's
                                 buffer verdict (engine: a neighbor chunk's
                                 billboards ride the NEIGHBOR's own chunk
                                 windows, map.c:1387-1446; merged items
                                 ride the legacy always-drawn path per the
                                 merge contract) and (b) NON-BINDABLE: the
                                 merge's documented contract is "neighbors
                                 render static" — the lazy post-merge bind
                                 must not bind them to the MAIN room's
                                 drivers                                 */
} DrawItem;

typedef struct {
    v3 bmin, bmax;
    float diag;               /* bbox diagonal — camdat turn-filter jump threshold */
} SceneBounds;

/* ---- the scene-level SH1X container (parsed once at load) ---------- */
typedef struct {
    int off[3], idx;                        /* billboard anchor (Q8 s16)   */
} Sh1xBillboard;
typedef struct {
    int minX, maxX, minZ, maxZ;             /* Q7.8 subchunk range         */
} Sh1xSubchunkRange;
typedef struct {
    int modelInstanceCount, billboardInstanceCount, subchunkCount;
    int minX, maxX, minZ, maxZ;             /* Q7.8 raw s16                */
    Sh1xBillboard *billboards;
    Sh1xSubchunkRange *subchunkRanges;
} Sh1xBuffer;
/* ---- v3 engine FX blocks (docs/SH1X_EXTRAS_V3_FX.md; absent = off) ---- */
typedef struct {
    int enabled;
    float illumination;             /* water plane height, ENGINE meters
                                     * (raw Q4/16 at parse; glTF y-up use
                                     * = NEGATED — engine frame is y-down)  */
    float minX, maxX, minZ, maxZ;    /* zone box, meters                    */
} Sh1xWaterZone;
/* v50 (W70): one derived fixed-angle camera — SH1X.cameras.fixedAngles
 * (the game's own settled FIX_ANG camera, computed by the ripper with
 * the verbatim vc_main.c port — docs/CAMERA_SYSTEM.md). eye/watch are
 * GLB space (meters), the fov the PS1-exact 53.1301 (SetGeomScreen(
 * gsScreenHeight)=224 on the NTSC 320x224 raster — draw.c:35 +
 * screen/data.h:43-50; 240 is the PAL branch) unless a DMS projection
 * overrides it. lensFlareIdx is e_LensFlareType
 * (include/bodyprog/view/enums.h:7-12: Default=0..Preset4=5).           */
typedef struct {
    float eye[3];                   /* camera position, GLB meters         */
    float watch[3];                 /* the look target, GLB meters         */
    float fovDeg;                   /* vertical fov (three.js convention)  */
    int lensFlareIdx;               /* e_LensFlareType 0..5                */
    int zone;                       /* the overlay's camera_paths index    */
    int isolated;                   /* shadowed zone — derived isolated   */
    int isFixAng;                   /* W79: 1 = the game's TRUE fixed
                                     * angle (VC_MV_FIX_ANG); 0 = a
                                     * chase/road-family PREVIEW
                                     * (zoneCameras — a MOVING camera
                                     * in-game)                           */
} Sh1xCam;
#define SH1X_MAX_FIXED_CAMS 32      /* largest overlay FIX_ANG table: 26 (map0_s00, the VER_USA build — the un-gated pre-W70-audit parse counted 28 incl. 2 PAL-only entries) */
/* ---- W80 (MapDataRun): SH1X.mapData — the decomp map-overlay tables
 * packed in the VERBATIM decomp layouts (include/bodyprog/map/map.h +
 * include/bodyprog/collision/trigger.h; the full runtime-consumption
 * model: src/sh1_mapdata.c's own header + the worklog's W80 record
 * — the fleet-w80 findings file never landed). The data side is W76-W78
 * (tools/gen_map_data.py -> tools/map_data_table.json -> the GLB's
 * scenes[0].extras.SH1X.mapData); this is the parse into engine state.
 * The units are the decomp's own: positions q19_12 (meters<<12, decomp
 * world frame — the GLB's vertices are the SAME world mapped (x,-y,-z),
 * so a consumer draws mapData at glTF (X, y, -Z)). */
#define SH1X_MAX_MAP_POINTS     256 /* largest table: MAP7_S02's 220 points */
#define SH1X_MAX_COLL_TRIGGERS  200 /* COLLISION_TRIGGER_COUNT_MAX, map.h:11 */
#define SH1X_MAX_SPEED_ZONES     16 /* largest per-type table: HU's 10 */
#define SH1X_MAX_MAP_EVENTS     260 /* largest table: MAP7_S02's 251 records */
#define SH1X_MAX_EVENT_FUNCS     64 /* largest table: MAP7_S01's 47 */
#define SH1X_MAX_EVENT_TOKEN     64 /* longest token: EventFlag_MapMark_AltHospital1F_ExaminationMedicineArrows (57) */
#define SH1X_MAX_CHARA_GROUPS     4 /* CHARA_GROUP_COUNT, chara.h:16 */
#define SH1X_MAX_CHARA_SPAWNS    32 /* charaSpawnInfos[2][16], map.h:553 */
/* s_MapPoint2d (map.h:365-376, 12 B): q19_12 positionX @0, the packed
 * @4 u32 (paperMapIdx:5 | field_4_5:4 | loadingScreenId:3 | unused:4 |
 * triggerParam0:8 (q24_8 — usually a Q8_ANGLE) | triggerParam1:8), q19_12
 * positionZ @8. triggerParam0/1 are OVERLOADED by the referencing event's
 * triggerType (events_main.c:119-134 TouchAabb half-extents x0.25 m;
 * :283-284/:309-310 the OBB angle q0_8 / length). */
typedef struct {
    int x, z;                       /* positionX/positionZ, q19_12 raw */
    unsigned packed4;               /* the @4 u32 verbatim (see above) */
    char paperMap[SH1X_MAX_EVENT_TOKEN]; /* the PaperMapIdx token (labels) */
} Sh1xMapPoint;
/* s_CollisionTrigger (collision/trigger.h:34-43, 4 B): the 32-bit word
 * isEndOfArray:1 | positionX:10 (SIGNED meter steps) | positionZ:10 |
 * sizeX:4 | sizeZ:4 | height:3 (half-meter steps). Packed with explicit
 * masks (the PSYQ/MIPS and little-endian gcc allocations coincide
 * LSB-first, but the masks make the layout compiler-independent). The
 * runtime AABB is [positionX, positionX+sizeX] x [positionZ,
 * positionZ+sizeZ] METERS (trigger.c:113-116, collision.c:60-63 — the
 * position is the SW corner, NOT a center); the height decodes
 * TRIGGER_HEIGHT_GET(steps) = -Q12(steps)/2 - Q12(1.5) (trigger.c:21-22). */
typedef struct {
    unsigned raw;                   /* the packed word, verbatim */
} Sh1xCollisionTrigger;
/* s_SpeedZone (map.h:260-269): s8 type (e_SpeedZoneType map.h:131-137:
 * Slow 0 / Normal 1 / Fast 2) + q11_4 bounds (map_info.c:403-497, the
 * SPEED_ZONES_XX tables; whole-town Q4 meters). */
typedef struct {
    int type;                       /* e_SpeedZoneType 0/1/2 */
    int minX, maxX, minZ, maxZ;     /* q11_4 raw (meters<<4) */
} Sh1xSpeedZone;
/* s_EventData (map.h:379-395, 12 B) — the field packing verbatim:
 * requiredFlag s16 @0, completeFlag s16 @2, @4 triggerType:4 |
 * activationType:4, @5 mapPointIdx u8, @6 requiredItemId u8, @7 pad,
 * @8 sysState:5 | eventParam:8 | transitionFlags:6 | sfxPairIdx:5 |
 * setCameraRail:1 | mapIdx:6. The enums: triggerType (map.h:149-157)
 * Tick 0 / TouchAabb 1 / TouchFacing 2 / TouchObbFacing 3 / TouchObb 4 /
 * EndOfArray -1; activationType (map.h:140-146) None 0 / Exclusive 1 /
 * Button 2 / Item 3; sysState (game.h:136-152) Gameplay 0 .. Invalid 15.
 * The flag tokens stay STRINGS (the savegame e_EventFlag domain — a
 * render engine has no savegame to test them against; the plain-numbered
 * EventFlag_NNN tokens resolve, the named ones keep idx -1).
 * requiredItemId resolves through the verbatim e_InvItemId table
 * (items.h:55-182); sfxPairIdx through the numeric e_SfxPairIdx members
 * (sfx.h:16-43). */
typedef struct {
    short requiredFlagIdx;          /* EventFlag_NNN -> NNN, else -1 */
    short completeFlagIdx;          /* (token in tokReq/tokCmp either way) */
    unsigned f4;                    /* triggerType:4 | activationType:4 */
    unsigned char mapPointIdx;      /* -> mapPoints[] */
    unsigned char requiredItemId;   /* e_InvItemId resolved (items.h) */
    unsigned w8;                    /* the @8 bitfields (see above) */
    char tokReq[SH1X_MAX_EVENT_TOKEN], tokCmp[SH1X_MAX_EVENT_TOKEN];
    char eventFunc[SH1X_MAX_EVENT_TOKEN]; /* resolved mapEventFuncs[eventParam]
                                     * (SysState_EventCallback only —
                                     * game_sys_states.c:806-813) */
} Sh1xMapEvent;
/* s_SpawnInfo (map.h:417-426, 12 B): q19_12 positionX @0, s8 charaId @4
 * (e_CharaId, chara.h:67-138), q0_8 rotationY @5 (Q8_ANGLE, full turn =
 * 256), s8 flags @6 (e_CharaSpawnFlags, spawn.h:10-18 — 0 = the unused
 * slot), gameDifficultyMin:4 of s32 @7 (Easy -1 / Normal 0 / Hard 1,
 * game.h:164-169), q19_12 positionZ @8. Flattened in table order with
 * the row (group) + slot, as the GLB emits it. */
typedef struct {
    int group, slot;                /* charaSpawnInfos[group][slot] */
    int x, z;                       /* positionX/positionZ, q19_12 raw */
    signed char charaId;            /* e_CharaId (raw) */
    unsigned char rotY;             /* q0_8 rotationY, the stored byte */
    signed char flags;              /* e_CharaSpawnFlags (-> stateStep) */
    signed char diffMin;            /* e_GameDifficulty */
    signed char charaIdEffective;   /* npc_main.c:131-139: charaId, else
                                      * charaGroupIds[row] for Chara_None */
} Sh1xCharaSpawn;
/* The (c) exec product: the ACTOR instances Game_NpcRoomInitSpawn would
 * place (npc_main.c:58-161) — the slot derivation verbatim (slot bit =
 * attackingNpcIdx -> the savegame mapEnemyStates bit, stateStep = flags,
 * charaId/group resolve, position + heading), minus the gameplay-only
 * gates (the 22 m/20 m player proximity :113-120 and the difficulty
 * :108 — a render engine has no player position / savegame). */
typedef struct {
    int taken;                      /* 1 = an actor instance was placed */
    int slot;                       /* the table slot (mapEnemyStates bit) */
    int charaId;                     /* the resolved e_CharaId */
    int stateStep;                  /* model.stateStep = spawn flags */
    float x, z;                     /* decomp world meters */
    float rotDeg;                   /* rotationY (Q8_TO_Q12 of the q0_8) */
} Sh1xSpawnInst;
/* the per-shape walkable floor Y (glTF meters), computed lazily on the
 * first --map-data-debug draw: the decomp anchors its map data on the
 * walkable surface (npc_main.c:149-150 places every spawn on
 * Collision_SurfaceGet's floor; the touch events fire at the player's
 * walkable position). The render mesh's up-facing opaque surface is
 * the proxy (snow_gnd_at, sh1_snow.c:182-196 — the same probe the snow
 * ground datum uses); NOHIT (a point over a void / off-mesh) falls back
 * to the flat debug plane. */
typedef struct {
    int floorsDone;                 /* 1 = the floors below are computed */
    float ptFloor[SH1X_MAX_MAP_POINTS];   /* mapPoints */
    float ctFloor[SH1X_MAX_COLL_TRIGGERS];/* collision trigger AABBs */
    float siFloor[SH1X_MAX_CHARA_SPAWNS]; /* the exec'd spawn instances */
} Sh1xMapDataFloors;
typedef struct {
    int hasMapData;
    char overlay[16];               /* e.g. "MAP7_S02" (the whole district) */
    char mapType[8];                /* e.g. "ER" (MAP_INFOS tag) */
    Sh1xMapPoint points[SH1X_MAX_MAP_POINTS];
    int nPoints;
    Sh1xCollisionTrigger collTriggers[SH1X_MAX_COLL_TRIGGERS];
    int nCollTriggers;
    Sh1xSpeedZone speedZones[SH1X_MAX_SPEED_ZONES];
    int nSpeedZones;
    Sh1xMapEvent events[SH1X_MAX_MAP_EVENTS];
    int nEvents;
    char eventFuncs[SH1X_MAX_EVENT_FUNCS][SH1X_MAX_EVENT_TOKEN];
    int nEventFuncs;                /* table entries incl. NULL (kept "") */
    Sh1xCharaSpawn spawns[SH1X_MAX_CHARA_SPAWNS];
    int nSpawns;
    char groupIds[SH1X_MAX_CHARA_GROUPS][SH1X_MAX_EVENT_TOKEN];
    int nGroupIds;
    Sh1xSpawnInst spawnInst[SH1X_MAX_CHARA_SPAWNS];
    int nSpawnInst;                 /* the exec'd actor instances */
    Sh1xMapDataFloors floors;        /* the per-shape walkable floors */
} Sh1xMapData;
typedef struct {
    int dx, dz;                     /* grid delta to this neighbor         */
    char room[16];                  /* neighbor room name (probe file)      */
} Sh1xMapLinkNb;
/* v39: one waterfall stream segment — the s_MapOverlayHdr_94 emitter
 * table VERBATIM (include/bodyprog/map/map.h:341-360; the values from
 * map1_s02.c:1488-1521 Map_WorldObjectsInit). All raw Q12 (game y-down
 * frame); heading = raw Q12 angle (4096/rev; 0=+Z, 90=+X). Fields follow
 * the decomp struct (field_0/10/18/28/30/34/3C/44/4C/5C/64/6c). */
typedef struct {
    int x, y, z;          /* field_0/field_10/field_18 (seg start)      */
    int len;              /* field_28 (segment length; 0 = terminator)  */
    int horiz;            /* field_30: 1 = horizontal, else vertical     */
    int heading;          /* field_34 (flow heading, Q12 angle)          */
    int width;            /* field_3C (surface strip width)             */
    int tileLen;          /* field_44 (strip tile length = scroll wrap)  */
    int scrollSpd;        /* field_4C (scroll speed, Q12/s)              */
    int spread;           /* field_5C (droplet lateral spread)          */
    int rampHalf;         /* field_64 (sprite ramp half-distance)       */
    int flowBase;         /* field_6c (droplet flow speed base)         */
} Sh1xWaterSeg;
typedef struct {
    int driver;                     /* 0 spin 1 fanArray 2 tvNoise 3 translate */
    char object[16];
    float pos[3];                   /* engine meters (y-down)               */
    float rot0[3];
    float rate;                     /* spin rngBase deg | fan 90 | transl .14*/
    float rngBase; int rngMask;     /* spin verbatim rng params             */
    int bladeCount, alternate;      /* fanArray                              */
    unsigned lcgA, lcgXorA, lcgB, lcgXorB;   /* tvNoise LCG constants       */
    int durationShift, durationBase;
    int chunkGate[2];               /* PLAYER_IN_MAP_CHUNK gate (x, z)      */
    int chunkGateAlt[2];            /* v27: OR-form '5|6' second alternative */
    int hasChunkGate;
    /* v31.4 (17-FIX1): manifest-level entry — the ripper attaches entries
     * with a NON-NUMERIC pos ("table:D_*" refs, None) to EVERY room of
     * the overlay's area tag as overlay-level manifests (ipd2gltf.py
     * _room_prop_anims: "consumers render the driver effects regardless
     * of room cell — the engine updates them per overlay, not per room").
     * The room-cell chunk gate (the engine's PLAYER_IN_MAP_CHUNK,
     * func_800DA3E0:1779-1780 for the TVs) is a PLAYER-position gate a
     * single-room viewer cannot express — for manifest entries the
     * gate does not apply; the event gate still does. */
    int manifestLevel;
    int eventGate;                  /* v27: Savegame event gate (0=none)    */
    int axis;                       /* 0 x 1 y 2 z                           */
    float cur[3];                   /* live driver state (rot/pos meters)    */
    unsigned lcgS1, lcgS2;          /* tvNoise live LCG state (D_800DB914/918) */
    int tvChannel;                  /* tvNoise MASTER state D_800E0698.field_0
                                     * (0 off / 1 attract / 2 channel-change /
                                     * 3 on) — ONE per overlay, all 10 screens */
    /* ---- v36 tvNoise ALL-TEN-SCREEN state (the engine s_800E06A0 x 10,
     * func_800D7718's loop map4_s03.c:554-558; the SCREEN QUAD PAINT is
     * now LIVE — the corner tables D_800DB7D4/D_800DB7E4[3][3] + the
     * TIM-slot window table D_800DB874[16] decoded from VIN/
     * MAP4_S03.BIN at overlay base 0x800C9578 — see sh_tv_paint):
     *   tvTimer[i] field_24 | tvDur[i] field_28 latched duration
     *   tvSub[i]   field_22 sub-state | tvSlot[i] field_30 paint style
     *   tvU[i]/tvV[i] field_34/field_36 paint UV offsets
     *   tvPat[i]   field_23 pattern walk | tvPatT[i] field_2C countdown
     *   tvDone[i]  field_21 screen-completed flag                  */
    int tvTimer[10];
    int tvSub[10], tvDur[10], tvSlot[10], tvU[10], tvV[10];
    int tvPat[10], tvPatT[10], tvDone[10];
    int tvR1[10], tvR2[10], tvR3[10]; /* v36: the paint's 3 LCG draws —
                                     * temp_s6/spB0/temp_s4's rnd terms */
    char timNames[3][12];           /* the TV1/2/3.TIM slot list (catalog)   */
    int nTims;
    /* ---- v31 rngWalk (map6_s03.c:266-336 VERBATIM — SITAI_NE, the only
     * rngWalk in the game; UNGATED ambient in chunk (1,0)):
     *   rwVy D_800DFEF0 rot offset (raw Q12 angle) + rwRotBase 0x800
     *   rwVz D_800DFEF2 vz offset (raw Q12 m) + rwVzBaseQ12 Q12(19.7)
     *   rwVelVy D_800DFEF4 | rwVelVz D_800DFEF5 velocities
     *   rwMask/rwBias the (Rng&mask)+bias walker threshold params      */
    int rwVy, rwVelVy, rwVz, rwVelVz, rwRotBase, rwVzBaseQ12, rwMask, rwBias;
    float rattleD;                  /* doorRattle angular velocity          */
    float kick, restAngle, angVelMax;/* dampedSwing / choreo params          */
    /* ---- v27: RAW-UNIT swing family (engine Q12 angle ints, 4096=360deg) */
    int rawVy;                      /* live rotation, raw units              */
    int rawVel;                     /* doorRattle D | kickSwing vel | damped angVel */
    int rawVyFloor, rawAngAccel, rawAngVelFloor;  /* dampedSwing verbatim  */
    int rawKickVel, rawOpenLimit, rawBounceHi;
    int rawSettle, rawRebound;      /* kickSwing verbatim (map1_s03)         */
    int kickPhase;                  /* kickSwing: 0 armed 1 kick 2 flag-set 3 settled */
    int gated;                      /* v27: driver currently gated OFF       */
    int sharedLeader;               /* v27: index of the sharedRot leader anim */
    int jsonIdx;                    /* v43 (E-02-2): the SOURCE propAnims JSON
                                     * entry index — the anims array is
                                     * COMPACTED (null/unknown-driver entries
                                     * skip without nAnims++), so the
                                     * sharedRot re-walk must index the JSON
                                     * by this, not by the compacted k      */
    int count;                      /* v27: multi-instance count             */
    /* lightFlicker (map1_s05.c:287-305 init, 336-360 update, raw Q12 state) */
    int flT0, flT1, flPer0, flPer1, flAmp;
    float flBase, flAmpA, flAmpB;
    int flRampThresh;
    /* movement drivers (raw Q12 meters / Q12 angle accumulators) */
    int mvMaster, mvMaster2, mvWrap, mvWrapCount;
    int mvPend[4], mvPendVel[4];    /* ferrisWheel cabin pendulum states    */
    int mvVel;                      /* gravityScatter fall velocity          */
    int mvState;                    /* stoneChoreo state / cutscene sub-state */
    float mvTimer;                  /* the discrete-step accumulator (v43:
                                     * was INT. The v43 commit's numeric
                                     * story was FALSE (V45 A-F3): with
                                     * dt=1/30 the addend (float)(dt*30.0)
                                     * is EXACTLY 1.0f, so the INT already
                                     * stepped +1 per tick — the while
                                     * (mvTimer >= 1.0f) loops of doorRattle/
                                     * kickSwing/gravityScatter DID run.
                                     * The genuinely dead accumulator was
                                     * case 18 fallOnce's seconds-domain
                                     * += (float)dt (addend 0.0333 -> INT
                                     * stuck at 0, freezing the engine's
                                     * varA0 = MAX(0, Q12(1)-timer*2) ramp
                                     * at 4096, map4_s03.c:1693-1731). FLOAT
                                     * steps identically at integral rates,
                                     * strictly more correct at fractional
                                     * ones (e.g. the wallpaper twin's
                                     * per-display-frame ticks).          */
    int posPerInstN;                /* fanArray posed positions (glTF m)     */
    float posPerInst[16][3];
    int rotY180From;                /* fanArray: i>=this gets +180 deg y     */
    /* ---- v27.2 (audit fleet fixes) ---- */
    int eventGateAlt;               /* 'clear-or' second flag (map1_s03 102) */
    int eventGatePol;               /* 0=set 1=clear 2=clear-or (rip field)  */
    int cutsceneOnly;               /* engine-fresh: NOT drawn (map7_s02 beans) */
    /* ---- v40: the STATIC WorldObjects catalog (R5) ----
     * eventGate "a|b|c" OR-strings (map3_s03's colorsPos flags 265-268)
     * and the AND second flag eventGate2 (+ its polarity) — e.g.
     * map1_s02 KEY_HIDE 114-clear AND 113-set, map1_s01 HAKO_HID
     * 76-set AND 77-clear. Semantics at engine-fresh (all flags CLEAR):
     * pol clear = live, pol set = hidden, OR-list = any-flag(polarity),
     * gate2 = AND. driver 23 ("static") = the posed node holds rot0/
     * pos, no tick; gated statics are NOT drawn (the add never fired). */
    int eventGateOr[4];             /* the OR-list flags (<=4)              */
    int eventGateOrN;               /* 0 = plain eventGate, else the list   */
    int eventGate2;                 /* the AND second flag (0=none)         */
    int eventGate2Pol;              /* 0=set 1=clear                       */
    int hasRng;                     /* rngBase/rngMask authored (not defaults) */
    int fanAng[16];                 /* fanArray per-instance raw Q12 angles  */
    int fanSplit;                   /* fanArray: i<split subtracts (map4_s02) */
    int scatterAng[16], scatterAmp[16];  /* gravityScatter per-inst state    */
    int liveVy[16], liveVz[16];     /* gravityScatter live pos (raw Q12 m)   */
    int seeded;                     /* gravityScatter: per-inst state seeded  */
    int isCabin;                    /* ferrisWheel cabin (FWBOX parity set)   */
    int ferrisParity;               /* W221 (R1-A2-F1): the cabin family's
                                       parityMod (0 = FWBOX1_B -> engine
                                       arms 0,2,4; 1 = FWBOX2_B -> arms 1,3
                                       — the V45 R2-F1 parity filter,
                                       ipd2gltf.py:5272-5275/catalog :1885/
                                       :1909); -1 = unfiltered (the 3 wheel
                                       families / pre-V45 GLBs) -> the
                                       animInst IS the engine arm           */
    int ferrisLead;                 /* W221: the ONE ferris system's state
                                       owner (the first driver-14 anim) —
                                       the engine has ONE update function,
                                       see the pass at the parse bottom     */
    int instBase;                   /* v36: sineBob's instRange base — the
                                     * GLOBAL horse index (UMA1_HID's 4 horses
                                     * are engine-loop indices 6..9, the i>=6
                                     * phase branch; map6_s04_2.c:3622-3633) */
    float rot0PerInst[16][3];      /* v36: per-instance authored rot0 (the
                                     * carousel horses' D_800EBAFC yaws) */
    int rot0PerInstN;
    float rotStepDeg;               /* V44 (C-2): the per-instance yaw step
                                     * (deg) — the ripper's rotStepDeg: 45.0
                                     * for the SAK_POL_ fence sectors (count
                                     * 7), 90.0 for the MGR_DRL_/DRL2_ILI
                                     * dolls (count 4). The ripper writes NO
                                     * node rotation for posed emissions
                                     * (the driver owns the full rotation),
                                     * so this is the ONLY per-instance
                                     * carrier for those families. */
    int pendSlot[5];                /* ferris arm i pendulum slot (4 aliased) */
    /* ---- v44 (C-6): the driveGate proximity rects (ferris/lissajous) ----
     * map6_s04_2.c:3493-3508 gates the WHOLE ride update on
     * !Get(452/453) (the eventGate half, modeled above) AND two
     * PLAYER_NEAR_POS rects (game.h:67-69: |pos - Q12(base)| < Q12(tol),
     * strict <). Engine literals: ferris (vx,8.0,20.0)/(vz,-28.0,22.0)
     * (:3494), lissajous (vx,-16.0,20.0)/(vz,-64.0,20.0) (:3501); the
     * ripper emits them in the ferris entries' driveGate doc string
     * (ipd2gltf.py:1816-1818). Stored as engine Q12 raw counts (the
     * rects' decimal bases/tols are exact 1/4096 multiples). */
    int dgNear;                     /* 1 = both PLAYER_NEAR_POS rects parsed */
    int dgBaseXQ12, dgTolXQ12;      /* |vx - base| < tol (raw Q12)           */
    int dgBaseZQ12, dgTolZQ12;      /* |vz - base| < tol (raw Q12)           */
    /* ---- v32 (S18): the deferred driver families (A_SWEEP §4b) ---- */
    int slideIdx;                   /* slideDoor: g_WorldObject_Dr[i] index  */
    int slideVelRaw;                /* slideDoor live vel (raw Q12 m/s)      */
    int fallArmed;                  /* fallOnce: the D_800E05A8 timer armed  */
    int fallTorque;                 /* fallOnce D_800E05AC (raw q3.12)       */
    int fallVel;                    /* fallOnce D_800E05AE (raw Q12 m/s)     */
    int stoneStep;                  /* stoneChoreo: sysStateSteps[1] state   */
    int stoneData;                  /* stoneChoreo: sysStateStepData[0] raw   */
    int stoneVel;                   /* stoneChoreo D_800E168E (raw Q12)       */
    int binAng;                     /* binSpin D_800F482C (raw q3.12)         */
    /* waterRipple particles (map5_s00.c:20-48 VERBATIM): x/z raw Q12,
     * t 0..4095 (field_C.s_2.field_0), sel 0..2 (field_C.s_1.field_2)  */
    int wrT[16], wrSel[16];
    int wrX[16], wrZ[16];
    /* waterfall droplets (water.c:20-107 logic): alive, x/y/z raw Q12,
     * vy velocity, emitter idx 0..1 (map1_s02.c:1488-1521 VERBATIM)     */
    int wfAlive[16], wfX[16], wfY[16], wfZ[16], wfVy[16], wfEm[16];
    /* v39: the VERBATIM school waterfall (water.c:20-107 + 109-444 +
     * 446-711). The stream table (s_MapOverlayHdr_94, map1_s02.c:1488-
     * 1521) parsed from the GLB's propAnims[].stream block (the v39
     * ripper) — wfSegCount/wfDrops default to the SAME verbatim values
     * so pre-v39 GLBs render identically. All positions/lengths raw Q12
     * (game y-down frame); headings raw Q12 angles (4096/rev).       */
    Sh1xWaterSeg wfSeg[4];
    int wfSegCount;                /* field_78 (2)                            */
    int wfDrops;                   /* field_74 (10)                           */
    int wfHasStream;               /* 1 = parsed/initialized                  */
    int wfSurfaceOn;               /* D_800C4414 bit 3 (the surface enabled)  */
    int wfScroll[4];               /* field_54 per-seg scroll phase (raw Q12) */
    int wfSel[16];                 /* field_C.s_1.field_0 (seg<<2 | sprite)    */
    int wfAlong[16];               /* field_10.s_0.field_0 (pos along, Q12)   */
    int wfVyAcc[16];               /* field_C.s_2.field_2 (the vertical fall's
                                    * gravity-accelerated velocity, raw Q12) */
    double wfLastT;                /* the tick's own session-clock dt base   */
} Sh1xPropAnim;

typedef struct {
    char tag[8];
    int chunkX, chunkZ, activeChunks, isExterior;
    Sh1xMapLinkNb nbs[8];
    int nNbs;

} Sh1xMapLink;

/* ==================================================================== */
/* v36: THE TV SCREEN PAINT — func_800D88C8 (map4_s03.c:1252-1409),      */
/* the data UNBLOCKED: the corner tables D_800DB7D4 / D_800DB7E4[3][3]  */
/* + the TIM-slot window table D_800DB874[16] + the anchor constants    */
/* decoded VERBATIM from VIN/MAP4_S03.BIN (the compiled map overlay,     */
/* load base g_OvlDynamic 0x800C9578, main.c:26):                        */
/*   D_800DB7C8  = (Q12(164), Q12(0), Q12(52))    the REF_NEAR worldobj */
/*   anchor      = (Q12(160), Q12(0), Q12(40))    func_800D7718:536     */
/*   D_800DB7D4  = {1847,-728,3423 | 1440,-295,3016} Q8 (the near big)  */
/*   D_800DB7E4[3][3] (Q8 pairs) + D_800DB874[16] (see the ripper's      */
/*   tvPaint emission). The corner cross-wiring is func_800D761C        */
/*   VERBATIM (c1 takes (B.x, A.y, B.z), c2 (A.x, B.y, A.z)).           */
/* The 3 TV TIMs (TV1/TV2/TV3) upload via func_800D7450 +              */
/* Fs_QueuePostLoadTim: TV1 pixels (832..895, 256..511) CLUT rows 0..2; */
/* TV2 pixels (800..863, 0..255) CLUT rows 5..6; TV3 pixels             */
/* (768..831, 384..511) CLUT rows 10..11 — the CLUT bank at x 448.      */
/* Sampling is SwanStation's Palette4Bit path VERBATIM (gpu_sw_backend.  */
/* cpp ShadePixel): texel(u,v) -> halfword(tpX + u/4, tpY + v) -> the    */
/* nibble -> palette VRAM (448 + idx, clutRow). The engine draws the     */
/* paint quads 4bpp: tpage (field_0 & 0x1F) | 0x20 leaves mode bits      */
/* 7-8 = 0 (the 0x20 is ABR-1 additive, INERT — func_800D88C8 never      */
/* setSemiTrans's the paint prims, they composite opaque; 8bpp would     */
/* be 0x80), and the TV TIMs are 4bpp files (flag 0x08, 16-entry         */
/* CLUTs). The palette STRIP rows 0..11 span x 448..703: entry 0..15 =   */
/* the TV's own CLUT row; 16..255 = DEAD DATA under 4bpp (the nibble     */
/* idx <= 15 -> VRAM x 448..463 only; the room's streamed texture slots  */
/* at tpages 8..10 x 512..703, map.c:152-167, are kept for GLB compat —  */
/* the ripper emits the reconstructed strip from the room's own first    */
/* three TIMs; the runtime LRU stream content VARIES in-game; the        */
/* approximation is documented in the EXTRAs src).                      */
/* ==================================================================== */
#define TV_SCREENS 10
#define TV_STYLES  16
typedef struct {
    int tp;                 /* tpage bits (field_0 & 0x1F; |0x20 = ABR-1 */
                            /* additive, INERT (prims opaque); mode bits */
                            /* 7-8 = 0 -> 4bpp (8bpp would be 0x80)      */
    int clutWord;           /* the RAW clut id (field_2): x=(w&0x3F)<<4=448, row=w>>6 */
    int u0, v0;             /* field_4 / field_5 (the UV window base)   */
    int du, dv;             /* field_6 / field_7 (the window size)      */
    int ru, rv;             /* field_8 / field_9 (the LCG rnd ranges)   */
} TvStyle;
typedef struct {
    int hasTv;                          /* the tvPaint EXTRAs parsed      */
    int big[TV_SCREENS];               /* field_20 (the near screen)     */
    int cA[TV_SCREENS][3], cB[TV_SCREENS][3];  /* the raw Q8 table pairs  */
    TvStyle style[TV_STYLES];          /* D_800DB874[16] verbatim        */
    int bright, dim, flickMask;        /* 188 / 164 / pad & 0xB          */
    unsigned short strip[12][256];     /* the CLUT bank rows 0..11       */
    unsigned char *plane[TV_STYLES];   /* lazy RGBA planes per style     */
} TvPaint;

static void sh_tvpaint_free(TvPaint *tvp) {
    for (int i = 0; i < TV_STYLES; i++) {
        free(tvp->plane[i]);
        tvp->plane[i] = NULL;
    }
}

/* the modeled VRAM halfwords the paint's UV windows can touch — the TV
 * TIM uploads (everything else = 0: fresh-boot stale VRAM) */
static unsigned short sh_tvpaint_vram(int x, int y) {
    /* TV1: tpage 29 -> x = ((29 & 0xF) << 6) = 832, y = ((29 << 4) & 0x100)
     * = 256 (fs_queue.c:657); the TIM's pixel rect is 64 halfwords wide
     * -> the upload spans x 832..895 (the FULL row — g_tv1Idx[256][128]
     * already carries it; only the clip was halved). */
    if (x >= 832 && x < 896 && y >= 256 && y < 512) {
        int k = (x - 832) * 2;
        return (unsigned short)(g_tv1Idx[y - 256][k] |
                                (g_tv1Idx[y - 256][k + 1] << 8));
    }
    if (x >= 800 && x < 864 && y >= 0 && y < 256) {
        int k = (x - 800) * 2;
        return (unsigned short)(g_tv2Idx[y][k] |
                                (g_tv2Idx[y][k + 1] << 8));
    }
    if (x >= 768 && x < 832 && y >= 384 && y < 512) {
        int k = (x - 768) * 2;
        return (unsigned short)(g_tv3Idx[y - 384][k] |
                                (g_tv3Idx[y - 384][k + 1] << 8));
    }
    return 0;
}

/* build the style's RGBA plane (256x256 texels) lazily */
static const unsigned char *sh_tvpaint_plane(TvPaint *tvp, int st) {
    if (st < 0 || st >= TV_STYLES) return NULL;
    if (tvp->plane[st]) return tvp->plane[st];
    const TvStyle *s = &tvp->style[st];
    int row = s->clutWord >> 6;
    if (row < 0 || row > 11) row = 0;
    int bx = (s->tp & 0xF) << 6;
    int by = (s->tp & 0x10) ? 256 : 0;
    unsigned char *p = (unsigned char *)malloc((size_t)256 * 256 * 4);
    if (!p) return NULL;
    for (int v = 0; v < 256; v++) {
        int y = by + v;
        for (int u = 0; u < 256; u++) {
            int x = bx + (u >> 2);
            unsigned short hw = sh_tvpaint_vram(x, y);
            int idx = (hw >> ((u & 3) * 4)) & 0xF;
            unsigned short c15 = tvp->strip[row][idx];
            unsigned char *px = p + ((size_t)v * 256 + u) * 4;
            if (c15 == 0) {           /* the 0x0000 texel hole (engine)   */
                px[0] = px[1] = px[2] = px[3] = 0;
            } else {
                int r = c15 & 0x1F, g = (c15 >> 5) & 0x1F, b = (c15 >> 10) & 0x1F;
                px[0] = (unsigned char)((r << 3) | (r >> 2));
                px[1] = (unsigned char)((g << 3) | (g >> 2));
                px[2] = (unsigned char)((b << 3) | (b >> 2));
                px[3] = 255;
            }
        }
    }
    tvp->plane[st] = p;
    return p;
}
typedef struct {
    int chunkX, chunkZ;            /* s_IpdHeader s8 @2/@3 (fixed s8!)     */
    int subcell[5][5][2];          /* [z][x] = (start, count) into order   */
    int modelOrderSize;
    uint8_t *modelOrder;           /* u8 buffer indices                   */
    int nBuffers;
    Sh1xBuffer *bufs;
    int hasExtras;                 /* 0 = no SH1X in the GLB (old GLB)     */
    /* v3 FX (all optional — zeroed = feature off, v2 behavior) */
    int hasEnvEffects;             /* 1 = effectTexFlag present            */
    int envFlagIsWaterRefract;      /* DR/DRU shimmer flag                  */
    int envFlagIsFire;             /* W77: effectTexFlag contains "Fire"     */
    int fireOverlay;               /* W77: 0 MAP1_S05 (Fire|Ef), 1 MAP3_S05,
                                     * 2 MAP4_S01 (Fire) — from env.overlay; */
                                     /* -1 = an unknown Fire overlay           */
    int envFlagIsGlass;            /* W82 (glass): effectTexFlag == "Glass"  */
    int glassOverlay;              /* W82: 0 MAP0_S01 (the cafe, 2 breaks),
                                     * 1 MAP7_S01 (Nowhere, 1 break) — from
                                     * env.overlay; -1 = a non-glass overlay  */
    int envFlagIsBlood;            /* W83 (acid): effectTexFlag == "Blood" (the
                                     * MAP4_S05 BLOOD.TIM load row; a SHEET flag,
                                     * NOT the family gate — see sh1_acid.c).
                                     * W87-E audit: RECORD-ONLY — no consumer
                                     * reads it (the family binds on SH1X.env.
                                     * overlay via acidOverlay; the boot prints
                                     * quote the overlay, never this flag).    */
    int acidOverlay;               /* W83: 0 MAP4_S03 (Twinfeeler), 1 MAP4_S05
                                     * (Floatstinger) — from env.overlay; -1 = a
                                     * non-acid overlay                        */
    int smokeOverlay;              /* W83: 0 MAP1_S01 (the hand-statue fumes),
                                     * 1 MAP6_S04 (the parasite cutscene) — from
                                     * env.overlay; -1 = a non-smoke overlay   */
    int droolOverlay;              /* W84: 0 MAP1_S05 (the Balkan classroom),
                                     * 1 MAP1_S06 (the boiler basement) — the
                                     * Split Head's drool (drool.c's two map
                                     * headers); -1 = a non-drool overlay    */
    int ufoOverlay;                /* W149: 0 MAP1_S03, 1 MAP4_S05, 2 MAP5_S01,
                                     * 3 MAP6_S01, 4 MAP6_S02 — the UFO family
                                     * (ufo.c, the five Channeling-Stone
                                     * cutscenes' ENBAN saucers) from
                                     * env.overlay; -1 = a non-UFO overlay  */
    int hasUfoTex;                 /* W149: SH1X.ufoTex EXTRAs parsed        */
    int hasDrWave;                 /* v45: the waterRefract payload loaded */
    Sh1xWaterZone waterZones[4];    /* s_WaterZone, max 4 (decomp has <=2)  */
    int nWaterZones;
    Sh1xMapLink mapLink;
    int hasMapLink;
    Sh1xPropAnim anims[64];          /* v26.2: full catalog (see ripper) */
    int nAnims;
    /* ---- v38: the live-path driver tick discipline ----
     * v26.2's sh1x_anims_sync derived dt from the camtrack PHASE via a
     * FUNCTION-STATIC lastT. Two defects: (1) the realtime window /
     * benchmark loops never called it AT ALL (only --shot/--r2shot did) —
     * RUN_SU0203.bat's 'no fan spin'; (2) the phase WRAPS at the cycle
     * boundary and restarts/scrubs jump it, so phase-derived dt went
     * negative (one held tick per wrap — a 33 ms anim hitch each cycle).
     * The dt now keys on the SESSION clock (monotonic — the engine's own
     * g_DeltaTime game counter analog, never wraps) stored per-Scene, and
     * the R-restart restores this engine-fresh snapshot. */
    double animsLastSessionT;
    Sh1xPropAnim animsFresh[64];   /* engine-fresh (restart restore point) */
    float userLightOffset[3];       /* Game_FlashlightAttribsSet local      */
    float userLightRot[3];          /* degrees (pitch, yaw, roll)           */
    int hasUserLight;
    /* v33 (S20): the room's ORIGINAL environment — SH1X.env emitted at
     * RIP time (the map overlay's field_16/field_17 + the WorldEnv pair
     * via WorldEnv_MapPresetSet + D_800A9F80..A98). The players boot it
     * by default; camdat env / CLI flags keep precedence. */
    int hasEnv;
    int envIdx0, envIdx1;           /* preset pair (flashlight off/on)     */
    int envField16, envField17;     /* the map header's own fields          */
    int envParticleCompile;         /* W76: bit1 snow / bit2 rain compiled
                                     * for the overlay (particle.c:64-73);
                                     * -1 = the GLB predates the field (no
                                     * gate — the pre-W76 behavior)         */
    int envIsDark;                  /* idx1 Spot && idx0 != idx1: the game's
                                     * dark-room flashlight-ON signature    */
    char envSrc[80];
    /* W119: the RAW overlay name (env.overlay, e.g. "MAP7_S01") — the
     * boot-time PLAYER map-ANM load derives the map's default ANM
     * from it (GameFs_PlayerMapAnimLoad, player_control.c:8290-8304:
     * the map ANM is read into FS_BUFFER_4 at EVERY map boot BEFORE
     * any cutscene — the cutscene's HBM7_SLS-style partial overwrite
     * lands on it; empty = no overlay field). */
    char envOverlay[40];
    TvPaint tvp;                     /* v36: the tvPaint EXTRAs (map4_s03)  */
    /* v37: SH1X.waterFloor — the ROOM's first fullPage texture slot's CLUT
     * row 0 (16 entries, raw 15-bit). V44 (the VIN water-CLUT research):
     * RECORD-ONLY — the shipped DR rooms' water-floor models are all
     * field_B=0x10 -> func_80059E34(1) = 15-bit DIRECT color (no CLUT);
     * this palette would only feed the arg0==2 4bpp-CLUT variant, which
     * the DR corpus never models (the class lives in APU/RSU/SC/SPU
     * rooms — W71). Parsed for the SH1X extras contract; the renderer
     * never reads it. */
    int hasWaterFloorClut;
    unsigned short waterFloorClut[16];
    /* v39: SH1X.waterTex parsed (the school Water rooms — the sheet is
     * global; this flag is the boot-print/audit marker) */
    int hasWaterTex;
    int hasFireTex;                  /* W77: SH1X.fireTex parsed            */
    int hasGlassTex;                 /* W82: SH1X.glassTex parsed           */
    int hasAcidTex;                  /* W83: SH1X.acidTex parsed            */
    int hasSmokeTex;                 /* W83: SH1X.smokeTex parsed           */
    /* v50 (W70): SH1X.cameras — the game's own fixed-camera system (the
     * decomp g_MapOverlayHdr.cameraPaths tables: 43 overlays, 2312 zones,
     * 591 FIX_ANG — the VER_USA build census, tools/gen_camera_table.py;
     * the pre-audit 2358/593 counted both branches of the tables' #if
     * release conditionals). The verbatim zones ride the GLB for audit /
     * re-derivation (counts kept here); the derived fixedAngles are the
     * player-facing cameras: --fixcam N (the PoC CLI), the camdat fixCam
     * track reference, the camtrack editor's suggestions.               */
    int hasCameras;
    int camZoneCount, camFixCount;
    int camFixAngCount;             /* W79: the TRUE fixed-angle count
                                     * (fixedAngles only; the rest of
                                     * camFixCount is zoneCameras)        */
    float camFovDeg;                /* the block default (53.1301)        */
    Sh1xCam camFixed[SH1X_MAX_FIXED_CAMS];
    /* W82 (camsys): SH1X.cameras.zones parsed onto the engine's VC_ROAD_DATA
     * grids — the road table the per-tick camera runtime (sh1_vcam.c,
     * --vcam) selects from with the game's own hysteresis. The fixedAngles
     * above stay the precomputed settled cameras (--fixcam); this is the
     * RAW zone table (END terminator appended), NULL when the block has no
     * zones array (pre-v50 GLB) -> --vcam reports and exits.             */
    VcRoadData *camZones;
    int camZoneParsed;
    /* W80 (MapDataRun): SH1X.mapData — the decomp map-overlay tables
     * packed verbatim (see the Sh1xMapData block comment). */
    Sh1xMapData mapData;
} Sh1x;

static void sh1x_free(Sh1x *sx) {
    sh_tvpaint_free(&sx->tvp);
    free(sx->camZones);           /* W82: the parsed zone table          */
    sx->camZones = NULL;
    for (int i = 0; sx->bufs && i < sx->nBuffers; i++) {
        free(sx->bufs[i].billboards);
        free(sx->bufs[i].subchunkRanges);
    }
    free(sx->bufs);
    free(sx->modelOrder);
    memset(sx, 0, sizeof(*sx));
}

/* W80 (MapDataRun): the SH1X.mapData parse (src/sh1_mapdata.c — the
 * component below sh1_hud.c in the unity TU; defined there because the
 * overlay half uses hud_text). Fwd-declared here like fx_water_tile_update. */
static void sh1x_mapdata_parse(Sh1x *sx, const JValue *sh);
/* Parse scenes[0].extras.SH1X into sx (all counts bounds-checked; on any
 * structural problem the room falls back to the legacy all-items path
 * with extras ot_base where present, which is still engine-correct for
 * layering — only the subcell window degenerates to "everything").     */
/* v27: prop-anim runtime globals ------------------------------------- */
/* v33 (S20): animations play BY DEFAULT (the user-facing contract — the
 * GLB embeds the special animations; the players play them). --no-anims
 * opts out (the engine-fresh state: event-gated drivers idle at their
 * authored rot0 pose — the old default). */
static int   g_animsDemo = 1;          /* default ON since v33          */
static int   g_animsForced = -1;       /* CLI: --anims-demo / --no-anims */
static float g_sh1xLightFlicker = 1.0f;/* lightFlicker live multiplier   */

/* W170 (lightIntensity audit): THE g_SysWork.lightIntensity CARRIER.
 * `g_sh1xLightFlicker` IS the port's stand-in for the engine's global
 * world-light multiplier — the ONE quantity WorldEnv_Update folds into
 * the light every frame:
 *   lightIntensity = Q12_MULT(func_8003F4DC(&lightBoneCoord, &rot,
 *       currentInGameGfx->params.spotLightIntensity,
 *       currentInGameGfx->params.lightMode, Vc_LensFlareTypeGet(),
 *       &g_SysWork), g_SysWork.lightIntensity);   // effects.c:476-478
 * and the sh1_billboard.c per-frame multiply runs (env->light.intensity
 * *= this, the Q12_MULT >> 12 form). Until this wave the port carried it
 * as a room-level EXTRAs constant (the map1_s05 boiler-room flicker
 * driver, sh1_tvnoise.c) — the CUTSCENE drivers' own
 * `g_SysWork.lightIntensity = Q12(x)` case-body writes (90 rows over 25
 * corpus drivers, e.g. AMUSE1 case 21 = Q12(0.3594f),
 * map6_s04_2.c:2621) were never applied, so every cutscene with a
 * non-1.0 row rendered with the identity multiplier. The value is the
 * q19_12 int the engine stores; the float form is exact (Q12(x) is a
 * power-of-two scale, so v/4096.0f round-trips for every corpus value —
 * 1472 -> 0.359375 -> 1472). */
void sh1_scene_light_intensity_q12_set(int32_t q12) {
    g_sh1xLightFlicker = (float)q12 / 4096.0f;
}

int32_t sh1_scene_light_intensity_q12_get(void) {
    return (int32_t)(g_sh1xLightFlicker * 4096.0f);
}
static int g_sh1xBeltScroll;      /* v32: scrollBelt D_800F48A4 (raw Q12) */
static unsigned char g_waterTileRGB[32][32][3]; /* v32: the live DR_WAVE tile */
static unsigned short g_waterTile15[32][32];  /* v37: the same composite as RAW
                                          * 15-bit VRAM halfwords (STP<<15=0) —
                                          * the source the ENGINE floor reads
                                          * as 4bpp nibbles (Material_FsImage
                                          * Apply field_10=0 CLUT (0,0)) */
static void fx_water_tile_update(int ctr);   /* fwd: called by fx_pass   */
static int g_waterTileEverUpdated;             /* fwd: first-composite gate */

/* v39: the SCHOOL water sheet (WATER.TIM — the school Water effect,
 * Map_EffectTexturesLoad env_effects.c:137-139/205-207). The compiled-in
 * water_tim_data.h carries the VERBATIM sheet; the GLB's SH1X.waterTex
 * EXTRAs (the v39 ripper block) OVERRIDE it at load (the unbiased
 * EXTRAs contract — the same default/override pattern as waterFloor).
 * g_waterTexIdx[v][u] = the 4bpp nibble index per texel; clut rows 0/1
 * = the (224,0)/(224,1) banks (droplets/spray row 0, strip row 1). */
static unsigned char g_waterTexIdx[128][128];
static unsigned short g_waterTexClut[2][16];
static int g_waterTexInit = 0;   /* 0 = not yet; 1 = defaults; 2 = EXTRAs */

/* W77: the FIRE sheet (FIRE.TIM — the Fire effect, Map_EffectTexturesLoad
 * env_effects.c:209-212: image -> VRAM (832,120) 4bpp, CLUT rows ->
 * (224,8)/(224,9)). fire_tim_data.h carries the compiled-in sheet — the
 * VERBATIM TIM since W87 (sh1_assets/TIM/FIRE.TIM, regenerated by
 * tools/extract_fire_tim.py; the pre-W87 header was the documented
 * procedural FALLBACK); the GLB's SH1X.fireTex EXTRAs (W77 ripper,
 * _room_fire_tex) OVERRIDE it at load — the waterTex contract.
 * g_fireTexIdx[v][u] = the nibble at sheet texel (u, v) = (VRAM x - 832,
 * VRAM y - 120); the addressed regions span u 0..127, v 0..135 (the REAL
 * disc sheet is 128x136 — the pre-W87 192-wide array was the FALLBACK's
 * own dead-space padding u 128..191, which no draw code reads). */
#define FIRE_TEX_W   256
#define FIRE_TEX_H   136
static unsigned char g_fireTexIdx[FIRE_TEX_H][FIRE_TEX_W];
static unsigned short g_fireTexClut[2][16];
static int g_fireTexInit = 0;   /* 0 = not yet; 1 = defaults; 2 = EXTRAs */
static int g_fireTexSrc = 0;    /* 0 = fire_tim_data.h, 1 = SH1X.fireTex  */

static void sh_firetex_default(void) {
    if (g_fireTexInit) return;
    memset(g_fireTexIdx, 0, sizeof(g_fireTexIdx));
    for (int v = 0; v < 136; v++)
        memcpy(g_fireTexIdx[v], g_fireTimIdx[v], 128);
    memcpy(g_fireTexClut, g_fireTimClut, sizeof(g_fireTexClut));
    g_fireTexInit = 1;
}

/* W82 (glass): the GLASS sheet (GLASS.TIM — the Glass effect, Map_Effect-
 * TexturesLoad env_effects.c:117-135/197-198: image -> VRAM (832,0) tpage 13
 * 4bpp, CLUT -> (224,0)). glass_tim_data.h carries the compiled-in sheet
 * (the VERBATIM TIM when tools/extract_glass_tim.py was given one, else the
 * documented procedural FALLBACK); a GLB SH1X.glassTex EXTRAs block can
 * OVERRIDE it at load — the fireTex contract. g_glassTexIdx[v][u] = the
 * nibble at sheet texel (u, v) = (VRAM x - 832, VRAM y); the prim addresses
 * the 4x4 grid of 16x16 cells over u 0..63, v 0..63. */
#define GLASS_TEX_W   64
#define GLASS_TEX_H   64
static unsigned char g_glassTexIdx[GLASS_TEX_H][GLASS_TEX_W];
static unsigned short g_glassTexClut[16];
static int g_glassTexInit = 0;   /* 0 = not yet; 1 = defaults; 2 = EXTRAs */
static int g_glassTexSrc = 0;    /* 0 = glass_tim_data.h, 1 = SH1X.glassTex */

static void sh_glasstex_default(void) {
    if (g_glassTexInit) return;
    memcpy(g_glassTexIdx, g_glassTimIdx, sizeof(g_glassTexIdx));
    memcpy(g_glassTexClut, g_glassTimClut, sizeof(g_glassTexClut));
    g_glassTexInit = 1;
}

/* W83 (acid): the acid family's sheet (BLOOD.TIM — the 128x128 4bpp blood
 * image uploaded at VRAM (832,0) tpage 13, CLUT rows (224,0)/(224,1): the
 * MAP4_S05 EffectTextureFlag_Blood row env_effects.c:160-162/:220-222, or
 * MAP4_S03's own load map4_s03.c:1849; the acid prim addresses the whole
 * sheet as a 2x2 grid of 64x64 glob cells, acid.c:142-156). acid_tim_data.h
 * carries the compiled-in VERBATIM TIM (tools/extract_acid_tim.py); a GLB
 * SH1X.acidTex EXTRAs block can OVERRIDE it at load — the fireTex contract.
 * g_acidTexIdx[v][u] = the nibble at sheet texel (u, v) = (VRAM x - 832,
 * VRAM y). */
#define ACID_TEX_W   128
#define ACID_TEX_H   128
static unsigned char g_acidTexIdx[ACID_TEX_H][ACID_TEX_W];
static unsigned short g_acidTexClut[2][16];
static int g_acidTexInit = 0;   /* 0 = not yet; 1 = defaults; 2 = EXTRAs */
static int g_acidTexSrc = 0;    /* 0 = acid_tim_data.h, 1 = SH1X.acidTex  */

static void sh_acidtex_default(void) {
    if (g_acidTexInit) return;
    memcpy(g_acidTexIdx, g_acidTimIdx, sizeof(g_acidTexIdx));
    memcpy(g_acidTexClut, g_acidTimClut, sizeof(g_acidTexClut));
    g_acidTexInit = 1;
}

/* W83 (smoke): the smoke family's sheet region (BLD.TIM — the boot-time
 * common effect sheet at VRAM (704,0) tpage 11, b_konami.c:43 /
 * env_effects.c:125-128; the smoke prim addresses texels (224..255,
 * 160..255) = three 32x32 puffs, with CLUT row (304,4) = clut 0x0113,
 * smoke.c:111-114). smoke_tim_data.h carries the compiled-in VERBATIM region
 * (tools/extract_smoke_tim.py); a GLB SH1X.smokeTex EXTRAs block can OVERRIDE
 * it at load — the fireTex contract. g_smokeTexIdx[v][u] = the nibble at
 * page-local sheet texel (224+u, 160+v) of the 32x96 region — page-local
 * texels (224..255, 160..255) = VRAM halfwords 760..767 (tpage 11 base
 * 704 + 224/4..255/4), y 160..255. */
#define SMOKE_TEX_W   32
#define SMOKE_TEX_H   96
static unsigned char g_smokeTexIdx[SMOKE_TEX_H][SMOKE_TEX_W];
static unsigned short g_smokeTexClut[16];
static int g_smokeTexInit = 0;   /* 0 = not yet; 1 = defaults; 2 = EXTRAs */
static int g_smokeTexSrc = 0;    /* 0 = smoke_tim_data.h, 1 = SH1X.smokeTex */

static void sh_smoketex_default(void) {
    if (g_smokeTexInit) return;
    memcpy(g_smokeTexIdx, g_smokeTimIdx, sizeof(g_smokeTexIdx));
    memcpy(g_smokeTexClut, g_smokeTimClut, sizeof(g_smokeTexClut));
    g_smokeTexInit = 1;
}

/* W149 (ufo): the UFO family's sheet (ENBAN.TIM — the effect texture the
 * five Channeling-Stone cutscene drivers load per map: map1_s03.c:1479 /
 * map4_s05.c:360 / map5_s01.c:830 / map6_s01_2.c:724 / map6_s02_2.c:423,
 * Fs_QueueStartReadTim(FILE_TIM_ENBAN_TIM) into each map's own s_FsImage-
 * Desc). The draw's own constants fix the upload: the tpage word 44 =
 * 0b0101100 = 4bpp page 12 (VRAM x 768, y 0 — dumpTPage's split,
 * libgpu.h:266-270; fs_queue.c:657 x = u + ((tPage[1] & 0xF) << 6))
 * with the prim UVs u 128..255 (ufo.c:146) -> the 128-texel-wide sheet
 * sits at VRAM (896, 0) (u = 128: fs_queue.c:657 128 + 768), and the clut
 * getClut(768, 128) (ufo.c:145) -> ONE 16-entry row at (768, 128).
 * ufo_tim_data.h carries the
 * compiled-in VERBATIM TIM (tools/extract_ufo_tim.py — the repo's
 * input/ENBAN.TIM = the rip's TIM/ENBAN.TIM, the disc file
 * TIM/ENBAN.TIM); a GLB SH1X.ufoTex EXTRAs block
 * (the W149 ripper, _room_ufo_tex) OVERRIDES it at load — the fireTex
 * contract. g_ufoTexIdx[v][u] = the nibble at sheet texel (u, v) =
 * (page-12 u - 128, v). */
#define UFO_TEX_W   128
#define UFO_TEX_H   128
static unsigned char g_ufoTexIdx[UFO_TEX_H][UFO_TEX_W];
static unsigned short g_ufoTexClut[16];
static int g_ufoTexInit = 0;   /* 0 = not yet; 1 = defaults; 2 = EXTRAs */
static int g_ufoTexSrc = 0;    /* 0 = ufo_tim_data.h, 1 = SH1X.ufoTex */

static void sh_ufoTex_default(void) {
    if (g_ufoTexInit) return;
    memcpy(g_ufoTexIdx, g_ufoTimIdx, sizeof(g_ufoTexIdx));
    memcpy(g_ufoTexClut, g_ufoTimClut, sizeof(g_ufoTexClut));
    g_ufoTexInit = 1;
}

static void sh_watertex_default(void) {
    if (g_waterTexInit) return;
    memcpy(g_waterTexIdx, g_waterTimIdx, sizeof(g_waterTexIdx));
    memcpy(g_waterTexClut, g_waterTimClut, sizeof(g_waterTexClut));
    g_waterTexInit = 1;
}

/* standard base64 decode (RFC 4648) — the waterTex EXTRAs carry the
 * 8192-byte 4bpp sheet base64-encoded (the compact verbatim form).
 * W111 (perf): the per-char 64-way LINEAR alphabet scan (the GLBs carry
 * megabytes of rawTex/audio/ANM base64 per boot, ~64 compares/input char
 * — the #1 self-time entry of the profile) is replaced by a 256-entry
 * reverse LUT built ONCE from the same alphabet table. The mapping
 * char->value is identical by construction (the alphabet's 64 chars are
 * unique; every other char — including 'A'..'Z' vs 'a'..'z' case look-
 * alikes and every byte >= 0x80 — maps to -1 = "skip", exactly the old
 * scan's miss), so the emitted bytes are bit-identical for every input
 * (the '= break', the group emission, the outMax bound checks and the
 * 2/3-char tails are the original code, untouched). */
static int sh_b64_decode(const char *s, unsigned char *out, int outMax) {
    static const char tbl[64] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static signed char lut[256];
    static int lutInit = 0;
    if (!lutInit) {
        memset(lut, -1, sizeof(lut));
        for (int k = 0; k < 64; k++)
            lut[(unsigned char)tbl[k]] = (signed char)k;
        lutInit = 1;
    }
    int vals[4], nv = 0, n = 0;
    for (const char *p = s; *p; p++) {
        if (*p == '=') break;      /* padding: the pending vals process below */
        int v = lut[(unsigned char)*p];
        if (v < 0) continue;          /* whitespace/unknown skipped        */
        vals[nv++] = v;
        if (nv == 4) {
            if (n + 3 > outMax) return -1;
            out[n++] = (unsigned char)((vals[0] << 2) | (vals[1] >> 4));
            out[n++] = (unsigned char)((vals[1] << 4) | (vals[2] >> 2));
            out[n++] = (unsigned char)((vals[2] << 6) | vals[3]);
            nv = 0;
        }
    }
    if (nv == 2) {
        if (n + 1 > outMax) return -1;
        out[n++] = (unsigned char)((vals[0] << 2) | (vals[1] >> 4));
    } else if (nv == 3) {
        if (n + 2 > outMax) return -1;
        out[n++] = (unsigned char)((vals[0] << 2) | (vals[1] >> 4));
        out[n++] = (unsigned char)((vals[1] << 4) | (vals[2] >> 2));
    }
    return n;
}

static int sh_sin_q12(int angle) {
    /* v27.2 (B-13): the ENGINE's own LUT — kSineTable is the verbatim
     * g_SineTable extracted from libkmath.s (Math_Sin = table[a&0xFFF]).
     * The float sinf() approximation differed by up to 1 count. */
    return kSineTable[angle & 0xFFF];
}

static int sh_cos_q12(int angle) {
    /* engine Math_Cos: table[(a & 0xFFF) + 0x400] (the no-wrap window) */
    return kSineTable[(angle & 0xFFF) + 0x400];
}

static void sh1x_load(Sh1x *sx, const JValue *json, int quiet) {
    memset(sx, 0, sizeof(*sx));
    sx->envParticleCompile = -1;   /* W76: absent field = no gate */
    sx->glassOverlay = -1;         /* W82: no SH1X.env -> no glass binding (0 is MAP0_S01) */
    sx->acidOverlay = -1;          /* W83: no SH1X.env -> no acid binding (0 is MAP4_S03)   */
    sx->smokeOverlay = -1;         /* W83: no SH1X.env -> no smoke binding (0 is MAP1_S01)  */
    sx->droolOverlay = -1;         /* W84: no SH1X.env -> no drool binding (0 is MAP1_S05)  */
    sx->ufoOverlay = -1;           /* W149: no SH1X.env -> no UFO binding (0 is MAP1_S03)   */
    const JValue *scenes = jarr(json, "scenes");
    const JValue *sceneDef = jat(scenes, jint(json, "scene", 0));
    if (!sceneDef) return;
    const JValue *ex = jget(sceneDef, "extras");
    if (!ex) return;
    const JValue *sh = jget(ex, "SH1X");
    if (!sh || sh->type != JV_OBJ) return;
    const JValue *hdr = jget(sh, "header");
    if (!hdr) return;
    sx->chunkX = jint(hdr, "chunkX", 0);         /* s8 (converter v14.1+) */
    sx->chunkZ = jint(hdr, "chunkZ", 0);
    /* modelOrder parses FIRST (W189-K): the subcellTable's domain gate
     * below clamps every pair element into [0, modelOrderSize] — the
     * engine's own draw-window invariant — so the order list's size must
     * be known before the pairs are stored. The two blocks are otherwise
     * independent (this order: verbatim, only hoisted above the table). */
    const JValue *order = jarr(sh, "modelOrder");
    sx->modelOrderSize = jcount(order);
    if (sx->modelOrderSize > 0) {
        sx->modelOrder = (uint8_t *)calloc((size_t)sx->modelOrderSize, 1);
        /* W189-M (PR #985, the W176 OOM law): an unchecked calloc -> the
         * write loop below dereferenced NULL. The refuse: drop the size so
         * the loop skips AND the modelBuffers block below (its own
         * `modelOrderSize > 0` gate) stays out — hasExtras stays 0, the
         * WorldMap window stays dark (the hasExtras gate at
         * sh1_water.c:4632), never deref NULL. In-consumer draw-nothing
         * semantics = the W149 zero-model chunk. */
        if (!sx->modelOrder) sx->modelOrderSize = 0;
        for (int i = 0; i < sx->modelOrderSize; i++) {
            const JValue *v = jat(order, i);
            if (!v || v->type != JV_NUM) { sx->modelOrderSize = 0; break; }
            /* W189-L (the #984 union): jd2i gates the (int) — the JV_NUM
             * type check above does NOT range-check the double (a hostile
             * 1e999 parses as JV_NUM inf, then (uint8_t)(int)inf is C11
             * 6.3.1.4 UB); jd2i(x) == (int)x in-range, inf/out-of-range ->
             * INT_MIN -> (uint8_t)0 — the practical x86-64 result, defined. */
            sx->modelOrder[i] = (uint8_t)jd2i(v->num);
        }
    }
    const JValue *tbl = jarr(hdr, "subcellTable");
    /* subcellTable entries are [start, count] pairs of NUMBERS, not objects.
     * V45 audit (B-1 + B-6): this loop REPLACED an older first pass that
     * stored `ent ? jint(ent, 0, -1) : -1` — jint's 2nd parameter is a KEY
     * string (const char*), so the literal 0 passed a NULL key and jget()
     * reached `strcmp(obj->items[i]->key, NULL)` on the first child of any
     * OBJECT-form entry (the natural hand-edited {"start":s,"count":c}
     * spelling of the pair) — a segfault, ASan-proven, reachable through
     * scene_load_glb_q on ANY GLB including the silent mapLink neighbor
     * probe (sh1x_load_neighbors loads every <room>.glb next to the active
     * room). The old loop was also vestigial: the converter emits every
     * entry as a 2-element array (ipd2gltf.py `subcellTable` emitter), and
     * THIS loop fully overwrites both fields for exactly those entries;
     * for anything else it stored a broken pair ([0]=-1 sentinel + [1]=
     * element 1) that no shipped file exercises. Deleted — non-array /
     * absent entries now keep the memset-0 {start=0, count=0} defaults
     * (the consumer's "draw nothing" empty cell) instead.
     * W189-K (F1 hostile-GLB memory safety): the pair is now TYPE+DOMAIN
     * gated. THE ENGINE LAW: the IPD's subcell_table is 5x5 entries of
     * (u8 start, u8 count) at file 28..77 (s_IpdHeader.textureCount + z*10
     * + x*2), each indexing the u8 modelOrderList — WorldMap_Draw iterates
     * [start, start+count) (world_map.c:1349-1352, verbatim in
     * ipd2gltf.py:7030-7034) and the converter validates exactly this
     * invariant: "range [start, start+count) exceeds the model order list"
     * (ipd2gltf.py:7060-7063) — so every element's domain is [0,
     * modelOrderSize] and start+count <= modelOrderSize. The old parse
     * stored ANY two elements raw: a hostile GLB pair [2000000000,
     * 2000000000] (both finite, in int range — no cast UB; json_number_valid
     * accepts the literal, sh1_json.c:180-201) reached the consumer, whose
     * `start + count > modelOrderSize` clamp SUMMED BEFORE COMPARING —
     * 4e9 wraps negative (signed overflow, UB), the > test went false, the
     * clamp was skipped, and the window loop read modelOrder[2000000000]
     * ~2 GB past the heap array (ASAN SEGV at sh1_water.c:4725, UBSAN at
     * :4715 — reproduced on main with a one-entry hostile GLB through the
     * main load AND the silent mapLink neighbor probe).
     * THE POLICY (this file's own conventions): a TYPE-violating row (any
     * element not JV_NUM — the V45 non-array/absent law above, and the W72
     * cameras precedent: malformed table rows are SKIPPED, sh1_scene.c
     * :1718-1733) keeps the {0,0} "draw nothing" cell; a type-correct
     * value runs through jd2i (the W63 defined-cast law: inf/NaN/out-of-
     * int-range -> INT_MIN, the practical cvttsd2si result) and is folded
     * into the engine domain [0, modelOrderSize] (the lensFlareIdx
     * out-of-range->fold precedent, :1753-1755). Every ripped GLB is
     * in-domain by construction (u8 pairs, start+count <= orderCount), so
     * well-formed files pass through byte-identically; the consumer's
     * overflow-safe window clamp (sh1_water.c:4715, the same W189-K fix)
     * remains the belt to this braces for any future parse path.        */
    for (int z = 0; z < 5; z++) {
        const JValue *row = jat(tbl, z);
        for (int x = 0; x < 5; x++) {
            const JValue *ent = jat(row, x);
            if (!(ent && ent->type == JV_ARR && ent->count == 2)) continue;
            const JValue *e0 = jat(ent, 0), *e1 = jat(ent, 1);
            if (!e0 || !e1 || e0->type != JV_NUM || e1->type != JV_NUM)
                continue;   /* malformed row -> keep the {0,0} cell      */
            int s = jd2i(e0->num), c = jd2i(e1->num);
            if (s < 0) s = 0;
            else if (s > sx->modelOrderSize) s = sx->modelOrderSize;
            if (c < 0) c = 0;
            else if (c > sx->modelOrderSize) c = sx->modelOrderSize;
            sx->subcell[z][x][0] = s;
            sx->subcell[z][x][1] = c;
        }
    }
    const JValue *bufs = jarr(sh, "modelBuffers");
    sx->nBuffers = jcount(bufs);
    if (sx->nBuffers > 0 && sx->modelOrderSize > 0) {
        sx->bufs = (Sh1xBuffer *)calloc((size_t)sx->nBuffers, sizeof(Sh1xBuffer));
        /* W189-M (the W176 OOM law): same refuse as modelOrder above —
         * nBuffers -> 0 skips the write loop below (and the visible-
         * buffers bounds check `b >= sx->nBuffers` at sh1_water.c:4725
         * can never index the NULL array); hasExtras stays 0. */
        if (!sx->bufs) sx->nBuffers = 0;
        for (int b = 0; b < sx->nBuffers; b++) {
            const JValue *mb = jat(bufs, b);
            if (!mb) continue;
            sx->bufs[b].modelInstanceCount = jint(mb, "modelInstanceCount", 0);
            sx->bufs[b].billboardInstanceCount = jint(mb, "billboardInstanceCount", 0);
            sx->bufs[b].subchunkCount = jint(mb, "subchunkCount", 0);
            sx->bufs[b].minX = jint(mb, "minX", -1);
            sx->bufs[b].maxX = jint(mb, "maxX", -1);
            sx->bufs[b].minZ = jint(mb, "minZ", -1);
            sx->bufs[b].maxZ = jint(mb, "maxZ", -1);
            const JValue *bb = jarr(mb, "billboards");
            int nb = jcount(bb);
            if (nb > 0) {
                sx->bufs[b].billboards =
                    (Sh1xBillboard *)calloc((size_t)nb, sizeof(Sh1xBillboard));
                /* W189-M (the W176 OOM law): the k-loop's writes would
                 * deref NULL — refuse the block (nb -> 0 skips it); the
                 * array is record/audit-only (no runtime consumer), so
                 * an absent table IS the pre-v24 default. */
                if (!sx->bufs[b].billboards) nb = 0;
                for (int k = 0; k < nb; k++) {
                    const JValue *e = jat(bb, k);
                    const JValue *off = e ? jarr(e, "offset") : NULL;
                    if (off && off->count == 3) {
                        /* W189-L: the defined double->int casts — a
                         * hostile GLB JV_NUM 1e999 -> strtod inf reaches
                         * the raw (int) as float-cast-overflow UB (C11
                         * 6.3.1.4); jd2i keeps every in-range value
                         * bit-identical and sends inf/NaN/out-of-range
                         * to INT_MIN (the x86-64 cvttsd2si result). */
                        sx->bufs[b].billboards[k].off[0] = jd2i(jat(off, 0)->num);
                        sx->bufs[b].billboards[k].off[1] = jd2i(jat(off, 1)->num);
                        sx->bufs[b].billboards[k].off[2] = jd2i(jat(off, 2)->num);
                        sx->bufs[b].billboards[k].idx = jint(e, "idx", -1);
                    }
                }
            }
            const JValue *sr = jarr(mb, "subchunkRanges");
            int ns = jcount(sr);
            if (ns > 0) {
                sx->bufs[b].subchunkRanges =
                    (Sh1xSubchunkRange *)calloc((size_t)ns, sizeof(Sh1xSubchunkRange));
                /* W189-M (the W176 OOM law): refuse the block (ns -> 0
                 * skips the k-loop AND folds subchunkCount to 0 through
                 * the clamp below — the sh1_water.c:4731 range loop then
                 * iterates zero times, exactly the zero-model refuse,
                 * never deref NULL). */
                if (!sx->bufs[b].subchunkRanges) ns = 0;
                for (int k = 0; k < ns; k++) {
                    const JValue *e = jat(sr, k);
                    if (!e) continue;
                    sx->bufs[b].subchunkRanges[k].minX = jint(e, "minX", -1);
                    sx->bufs[b].subchunkRanges[k].maxX = jint(e, "maxX", -1);
                    sx->bufs[b].subchunkRanges[k].minZ = jint(e, "minZ", -1);
                    sx->bufs[b].subchunkRanges[k].maxZ = jint(e, "maxZ", -1);
                }
            }

            /* v24.1 FIX (audit #6): JSON 'subchunkCount' field and the parsed
             * array length are independent — clamp to the parsed length. */
            if (sx->bufs[b].subchunkCount > ns)
                sx->bufs[b].subchunkCount = ns;
        }
        /* W189-M: a refused bufs calloc keeps hasExtras 0 — the window
         * stays dark and every item rides the legacy always-drawn path
         * (the refuse, not a live window over a NULL table). */
        if (sx->bufs) sx->hasExtras = 1;
    }

    /* ---- v3 FX blocks (SH1X version 3; all optional; absent = off) ---- */
    const JValue *ee = jget(sh, "envEffects");
    if (ee && ee->type == JV_OBJ) {
        sx->hasEnvEffects = 1;
        const char *fl = jstr(ee, "effectTexFlag", "");
        sx->envFlagIsWaterRefract = !strcmp(fl, "WaterRefract");
        /* W77: the Fire family ("Fire" / "Fire|Ef") — the fire.c driver
         * gate; the Water/WaterRefract/Blood/Glass rows stay off. */
        sx->envFlagIsFire = strstr(fl, "Fire") != NULL;
        /* W82 (glass): the Glass family ("Glass" — the MAP0_S01 cafe /
         * MAP7_S01 window rows, EffectTextureFlag_Glass while EventFlag_47
         * is unset); the Water/WaterRefract/Blood rows stay off. */
        sx->envFlagIsGlass = !strcmp(fl, "Glass");
        /* W83 (acid): the "Blood" row = MAP4_S05's BLOOD.TIM upload (the sheet
         * the acid draws from — env_effects.c:160-162/:220-222); it is a SHEET
         * flag, not the family gate (MAP4_S03 has no row and loads the same
         * TIM from its npcSpawnEvent, map4_s03.c:1849). Recorded for the boot
         * print / audit; the family binds on SH1X.env.overlay (sh1_acid.c). */
        sx->envFlagIsBlood = !strcmp(fl, "Blood");
    }
    /* v33 (S20): SH1X.env — the room-original WorldEnv pair (the ripper
     * resolves it from the decomp map overlay headers: field_16/field_17
     * + MAP_INFOS flags + the D_800A9F80 table + WorldEnv_MapPresetSet
     * switch, effects.c:220-267). presetIdx0/1 are DECOMP indices that
     * index the engine's own verbatim 21-preset table. */
    const JValue *envarr = jget(sh, "env");
    if (envarr && envarr->type == JV_OBJ) {
        /* w63 (f2): a hostile GLB's presetIdx can be a JSON 1e999 -> strtod
         * inf — out of int32 range at jint's `(int)` cast (UBSAN
         * float-cast-overflow, the :580 body). Keep the observable outcome
         * it had by platform luck (INT_MIN -> the absent -1 branch below)
         * but DEFINED: out-of-domain doubles are absent. In-range values
         * (the ripper's 0..20) are byte-identical. */
        double dp0 = jnum(envarr, "presetIdx0", -1.0);
        double dp1 = jnum(envarr, "presetIdx1", -1.0);
        int p0 = (isfinite(dp0) && dp0 > -2147483649.0 && dp0 < 2147483648.0)
                     ? (int)dp0 : -1;
        int p1 = (isfinite(dp1) && dp1 > -2147483649.0 && dp1 < 2147483648.0)
                     ? (int)dp1 : -1;
        /* audit C-1: BOUND-CHECK both indices — every other preset source
         * (CLI --envpair/--nightpair, the camdat env pair) validates 0..20;
         * the GLB path must too (SH_MAP_EFFECTS_INFOS is a fixed 21). */
        if (p0 >= 0 && p1 >= 0) {
            if (p0 > 20 || p1 > 20) {
                /* W55 (a1q-F2): the mapLink neighbor probe contract is
                 * SILENT for present-but-invalid files (v27.2 C-D3:
                 * "parse errors go to stderr only for the MAIN load";
                 * v43 E-03-3 gated scene_load_glb_q's own messages for
                 * exactly this reason) — these three sh1x_load warnings
                 * were the remaining ungated stderr sites on the quiet
                 * path (a neighbor GLB with out-of-range env presets or a
                 * short waterTex/waterRefract pixels blob printed during
                 * the NEIGHBOR load). */
                if (!quiet)
                    LOG_ERR("[sh1x] env presetIdx {%d,%d} out of range"
                            " (0..20) — ignored\n", p0, p1);
                p0 = p1 = -1;
            }
        }
        if (p0 >= 0 && p1 >= 0) {
            sx->hasEnv = 1;
            sx->envIdx0 = p0;
            sx->envIdx1 = p1;
            sx->envField16 = jint(envarr, "field16", 1);   /* w10: the drawCase arg
                                                 * (field_16) — 1 the map0
                                                 * form when the env omits
                                                 * it (the camtrack twin's
                                                 * r16 fallback)          */
            sx->envField17 = jint(envarr, "field17", 0);
            /* W76: the overlay's compiled particle families, verbatim from
             * particle.c:64-73 (an overlay in neither list compiles the
             * barebones system — NO particle spawns, whatever field_17
             * says; e.g. MAP7_S00/S01/S02 with field_17=6). Absent on
             * pre-W76 GLBs -> -1 (no gate, the old behavior). */
            {
                const char *pc = jstr(envarr, "particleCompile", "");
                if (!pc[0]) sx->envParticleCompile = -1;
                else if (!strcmp(pc, "snow")) sx->envParticleCompile = 1;
                else if (!strcmp(pc, "rain")) sx->envParticleCompile = 2;
                else if (!strcmp(pc, "snow+rain")) sx->envParticleCompile = 3;
                /* W76-a3 (audit fix): "none" = the overlay compiles NEITHER
                 * family (particle.c:75 MAP_USE_PARTICLES == 0 -> the
                 * barebones system, :100-103) -> 0, so the boot gate zeroes
                 * EVERY recipe (fam & 0 == 0). The old fallthrough mapped
                 * "none" to -1 (the pre-W76 no-gate sentinel) — the Nowhere
                 * MAP7_S00/S01/S02 rooms (field_17=6) then booted rain
                 * UNGATED: the exact "rain in Nowhere" the gate exists to
                 * kill. Unknown strings still -1 (pre-W76 GLB safe). */
                else if (!strcmp(pc, "none")) sx->envParticleCompile = 0;
                else sx->envParticleCompile = -1;
            }
            /* envIsDark resolved at boot (needs the preset table defined
             * below): idx1 Spot && idx0 != idx1 = the dark-room
             * flashlight-ON signature. */
            sx->envIsDark = 0;
            snprintf(sx->envSrc, sizeof(sx->envSrc), "%s",
                     jstr(envarr, "src", ""));
            /* W77: the Fire config binding — the three fire overlays map to
             * their verbatim s_MapOverlayHdr_5C init (sh1_fire.c). */
            {
                const char *ov = jstr(envarr, "overlay", "");
                snprintf(sx->envOverlay, sizeof(sx->envOverlay), "%s", ov);
                sx->fireOverlay = !strcmp(ov, "MAP1_S05") ? 0 :
                                  !strcmp(ov, "MAP3_S05") ? 1 :
                                  !strcmp(ov, "MAP4_S01") ? 2 : -1;
                /* W82 (glass): the two glass overlays (glass.c's two map
                 * headers: map0_s01/header.c:76-77, map7_s01/header.c:112-113) */
                sx->glassOverlay = !strcmp(ov, "MAP0_S01") ? 0 :
                                   !strcmp(ov, "MAP7_S01") ? 1 : -1;
                /* W83 (acid): the two acid overlays (acid.c's two map headers:
                 * map4_s03/header.c:80-81, map4_s05/header.c:77-78 func_AC/func_B0) */
                sx->acidOverlay = !strcmp(ov, "MAP4_S03") ? 0 :
                                  !strcmp(ov, "MAP4_S05") ? 1 : -1;
                /* W83 (smoke): the two smoke overlays (smoke.c's two map headers:
                 * map1_s01/header.c:78-80, map6_s04/header.c:89-91 field_7C/func_80/84) */
                sx->smokeOverlay = !strcmp(ov, "MAP1_S01") ? 0 :
                                   !strcmp(ov, "MAP6_S04") ? 1 : -1;
                /* W84 (drool): the two drool overlays (drool.c's two map
                 * headers: map1_s05/header.c:59-62, map1_s06/header.c:64-67
                 * func_6C/70/74/78) */
                sx->droolOverlay = !strcmp(ov, "MAP1_S05") ? 0 :
                                   !strcmp(ov, "MAP1_S06") ? 1 : -1;
                /* W149 (ufo): the five UFO overlays (ufo.c:10 — "UFO effect
                 * included in M1S03, M4S05, M5S01, M6S01 and M6S02"; the
                 * five map headers' func_B4 = sharedFunc_800CE688_1_s03:
                 * map1_s03/header.c:92, map4_s05/header.c:79,
                 * map5_s01/header.c:83, map6_s01/header.c:80,
                 * map6_s02/header.c:80) */
                sx->ufoOverlay = !strcmp(ov, "MAP1_S03") ? 0 :
                                 !strcmp(ov, "MAP4_S05") ? 1 :
                                 !strcmp(ov, "MAP5_S01") ? 2 :
                                 !strcmp(ov, "MAP6_S01") ? 3 :
                                 !strcmp(ov, "MAP6_S02") ? 4 : -1;
            }
        }
    }
    const JValue *wz = jarr(sh, "waterZones");
    int nwz = jcount(wz);
    for (int k = 0; k < nwz && k < 4; k++) {
        const JValue *z = jat(wz, k);
        if (!z) continue;
        sx->waterZones[sx->nWaterZones].enabled = jintb(z, "enabled", 0);
        /* C3: the GLB emits the RAW q11_4 illumination (s_WaterZone map.h:
         * q11_4, map_info.c:389-401 raw 8) — convert Q4 -> ENGINE meters
         * here (Q4_TO_Q12 = <<8, so 4096 Q12 = 1 m => illum/16; the
         * engine posY = Q4_TO_Q12(waterZone->illumination), lens_flare.c:
         * 93). The glTF use site NEGATES it (the engine frame is y-down).
         * The v30 code consumed the RAW 8 as glTF meters = a 16x plane. */
        sx->waterZones[sx->nWaterZones].illumination =
            (float)jnum(z, "illumination", 0.0) / 16.0f;
        sx->waterZones[sx->nWaterZones].minX = (float)jnum(z, "minX", 0.0);
        sx->waterZones[sx->nWaterZones].maxX = (float)jnum(z, "maxX", 0.0);
        sx->waterZones[sx->nWaterZones].minZ = (float)jnum(z, "minZ", 0.0);
        sx->waterZones[sx->nWaterZones].maxZ = (float)jnum(z, "maxZ", 0.0);
        sx->nWaterZones++;
    }
    /* v37: SH1X.waterFloor — see the Sh1x struct comment. clut15 = the
     * 16 RAW u16 5:5:5 entries of the room's slot-0 CLUT row 0 (the
     * emitter's rip-side derivation is cited there). V44: record-only —
     * the waterLive floor ALWAYS renders the 32x32 direct-color tile
     * (the engine's func_80059E34(1) path) whatever this block says. */
    const JValue *wfl = jget(sh, "waterFloor");
    if (wfl && wfl->type == JV_OBJ) {
        const JValue *cl = jarr(wfl, "clut15");
        if (jcount(cl) >= 16) {
            sx->hasWaterFloorClut = 1;
            for (int k = 0; k < 16; k++) {
                const JValue *cv = jat(cl, k);
                /* v40 audit (D-F2): keep the FULL 16 bits — the ripper
                 * emits the CLUT entry VERBATIM (& 0xFFFF). V44: the
                 * waterFloor extras are RECORD-ONLY now (the renderer's
                 * direct-color path never reads them) — the full-width
                 * parse stays for contract/audit tooling. */
                /* W189-L: the defined clut cast — a hostile JV_NUM 1e999
                 * -> strtod inf made the raw (int) C11 6.3.1.4 UB;
                 * jd2i sends it to INT_MIN whose & 0xFFFF is 0x0000 —
                 * the SAME practical x86-64 result (cvttsd2si integer
                 * indefinite), now defined; in-range identical. */
                if (cv) sx->waterFloorClut[k] = (unsigned short)(jd2i(cv->num) & 0xFFFF);
            }
        }
    }
    /* v39: SH1X.waterTex — the WATER.TIM school sheet (128x128 4bpp +
     * 2 CLUT rows), the UNBIASED verbatim effect texture. It OVERRIDES
     * the compiled-in default (water_tim_data.h — the same bytes for
     * the authentic TIM). Absent (older GLBs / non-Water rooms) = the
     * compiled-in defaults (sh_watertex_default at first use). */
    const JValue *wtx = jget(sh, "waterTex");
    if (wtx && wtx->type == JV_OBJ) {
        const char *b64 = jstr(wtx, "pixels", "");
        unsigned char sheet[8192];
        int nb = sh_b64_decode(b64, sheet, sizeof(sheet));
        const JValue *cl = jarr(wtx, "clut");
        int clRows = jcount(cl);
        if (nb == 8192 && clRows >= 2) {
            /* 4bpp: 2 texels/byte, low nibble = even u (TimFile layout) */
            for (int v = 0; v < 128; v++) {
                const unsigned char *row = sheet + (size_t)v * 64;
                for (int ub = 0; ub < 64; ub++) {
                    g_waterTexIdx[v][ub * 2]     = row[ub] & 0xF;
                    g_waterTexIdx[v][ub * 2 + 1] = row[ub] >> 4;
                }
            }
            for (int r = 0; r < 2; r++) {
                const JValue *cr = jat(cl, r);
                for (int k = 0; k < 16 && cr; k++) {
                    const JValue *cv = jat(cr, k);
                    /* W189-L: jd2i gates the clut cast (C11 6.3.1.4 —
                     * hostile inf -> INT_MIN -> & 0xFFFF = 0, the same
                     * practical x86-64 result; in-range identical) */
                    if (cv)
                        g_waterTexClut[r][k] =
                            (unsigned short)(jd2i(cv->num) & 0xFFFF);
                }
            }
            g_waterTexInit = 2;
            sx->hasWaterTex = 1;
        } else if (nb >= 0) {
            if (!quiet)
                LOG_ERR("sh1x: waterTex: decoded %d bytes (expect "
                                "8192) — using the compiled-in default sheet\n",
                        nb);
        }
    }
    /* W77: SH1X.fireTex — the FIRE.TIM sheet (4bpp nibbles, low nibble =
     * even u, row-major from the VRAM (832,120) upload origin; the 2 CLUT
     * rows). Overrides the compiled-in fire_tim_data.h (the VERBATIM TIM
     * since W87) exactly like waterTex. The addressed regions need
     * >= 128 x 136; a smaller/shorter block is ignored. */
    const JValue *ftx = jget(sh, "fireTex");
    if (ftx && ftx->type == JV_OBJ) {
        int fw = jint(ftx, "width", 0), fh = jint(ftx, "height", 0);
        int bpp = jint(ftx, "bpp", 4);
        int expect = (fw > 0 && fh > 0 && fw <= FIRE_TEX_W && fh <= FIRE_TEX_H)
                     ? (fw * fh) / 2 : -1;
        const char *b64 = jstr(ftx, "pixels", "");
        unsigned char *sheet = expect > 0 ? (unsigned char *)malloc((size_t)expect) : NULL;
        int nb = sheet ? sh_b64_decode(b64, sheet, expect) : -1;
        const JValue *cl = jarr(ftx, "clut");
        if (sheet && nb == expect && bpp == 4 && fw >= 128 && fh >= 136 && jcount(cl) >= 2) {
            sh_firetex_default();
            memset(g_fireTexIdx, 0, sizeof(g_fireTexIdx));
            for (int v = 0; v < fh; v++) {
                const unsigned char *row = sheet + (size_t)v * (fw / 2);
                for (int ub = 0; ub < fw / 2; ub++) {
                    g_fireTexIdx[v][ub * 2]     = row[ub] & 0xF;
                    g_fireTexIdx[v][ub * 2 + 1] = row[ub] >> 4;
                }
            }
            for (int r = 0; r < 2; r++) {
                const JValue *cr = jat(cl, r);
                for (int k = 0; k < 16 && cr; k++) {
                    const JValue *cv = jat(cr, k);
                    /* W189-L: jd2i gates the clut cast (C11 6.3.1.4 —
                     * hostile inf -> INT_MIN -> & 0xFFFF = 0, the same
                     * practical x86-64 result; in-range identical) */
                    if (cv)
                        g_fireTexClut[r][k] =
                            (unsigned short)(jd2i(cv->num) & 0xFFFF);
                }
            }
            g_fireTexInit = 2;
            g_fireTexSrc = 1;
            sx->hasFireTex = 1;
        } else if (nb >= 0 || sheet) {
            if (!quiet)
                LOG_ERR("sh1x: fireTex: decoded %d bytes for %dx%d "
                                "(expect >= 128x136 4bpp) — using the "
                                "compiled-in default sheet\n", nb, fw, fh);
        }
        free(sheet);
    }
    /* W82 (glass): SH1X.glassTex — the GLASS.TIM sheet (4bpp nibbles, low
     * nibble = even u, row-major from the VRAM (832,0) upload origin; ONE
     * CLUT row of 16). Overrides the compiled-in glass_tim_data.h exactly
     * like fireTex. The addressed region is the top-left 64x64 texels; a
     * smaller/shorter block is ignored. */
    const JValue *gx = jget(sh, "glassTex");
    if (gx && gx->type == JV_OBJ) {
        int gw = jint(gx, "width", 0), gh = jint(gx, "height", 0);
        int bpp = jint(gx, "bpp", 4);
        int expect = (gw > 0 && gh > 0 && gw <= 1024 && gh <= 1024) ? (gw * gh) / 2 : -1;
        const char *b64 = jstr(gx, "pixels", "");
        unsigned char *sheet = expect > 0 ? (unsigned char *)malloc((size_t)expect) : NULL;
        int nb = sheet ? sh_b64_decode(b64, sheet, expect) : -1;
        const JValue *cl = jarr(gx, "clut");
        if (sheet && nb == expect && bpp == 4 && gw >= GLASS_TEX_W && gh >= GLASS_TEX_H && jcount(cl) >= 1) {
            sh_glasstex_default();
            memset(g_glassTexIdx, 0, sizeof(g_glassTexIdx));
            for (int v = 0; v < GLASS_TEX_H; v++) {
                const unsigned char *row = sheet + (size_t)v * (gw / 2);
                for (int ub = 0; ub < GLASS_TEX_W / 2; ub++) {
                    g_glassTexIdx[v][ub * 2]     = row[ub] & 0xF;
                    g_glassTexIdx[v][ub * 2 + 1] = row[ub] >> 4;
                }
            }
            const JValue *cr = jat(cl, 0);
            for (int k = 0; k < 16 && cr; k++) {
                const JValue *cv = jat(cr, k);
                /* W189-L: jd2i gates the clut cast (C11 6.3.1.4 —
                 * hostile inf -> INT_MIN -> & 0xFFFF = 0, the same
                 * practical x86-64 result; in-range identical) */
                if (cv)
                    g_glassTexClut[k] = (unsigned short)(jd2i(cv->num) & 0xFFFF);
            }
            g_glassTexInit = 2;
            g_glassTexSrc = 1;
            sx->hasGlassTex = 1;
        } else if (nb >= 0 || sheet) {
            if (!quiet)
                LOG_ERR("sh1x: glassTex: decoded %d bytes for %dx%d "
                                "(expect >= 64x64 4bpp + 1 clut row) — using the "
                                "compiled-in default sheet\n", nb, gw, gh);
        }
        free(sheet);
    }
    /* W83 (acid): SH1X.acidTex — the acid family's BLOOD.TIM sheet (4bpp
     * nibbles, low nibble = even u, row-major from the VRAM (832,0) upload
     * origin; the 2 CLUT rows (224,0)/(224,1)). Overrides the compiled-in
     * acid_tim_data.h (the verbatim TIM) exactly like fireTex. The addressed
     * region is the whole 128x128 sheet; a smaller/shorter block is ignored. */
    const JValue *atx = jget(sh, "acidTex");
    if (atx && atx->type == JV_OBJ) {
        int aw = jint(atx, "width", 0), ah = jint(atx, "height", 0);
        int bpp = jint(atx, "bpp", 4);
        int expect = (aw > 0 && ah > 0 && aw <= 1024 && ah <= 1024) ? (aw * ah) / 2 : -1;
        const char *b64 = jstr(atx, "pixels", "");
        unsigned char *sheet = expect > 0 ? (unsigned char *)malloc((size_t)expect) : NULL;
        int nb = sheet ? sh_b64_decode(b64, sheet, expect) : -1;
        const JValue *cl = jarr(atx, "clut");
        if (sheet && nb == expect && bpp == 4 && aw >= ACID_TEX_W && ah >= ACID_TEX_H && jcount(cl) >= 2) {
            sh_acidtex_default();
            memset(g_acidTexIdx, 0, sizeof(g_acidTexIdx));
            for (int v = 0; v < ACID_TEX_H; v++) {
                const unsigned char *row = sheet + (size_t)v * (aw / 2);
                for (int ub = 0; ub < ACID_TEX_W / 2; ub++) {
                    g_acidTexIdx[v][ub * 2]     = row[ub] & 0xF;
                    g_acidTexIdx[v][ub * 2 + 1] = row[ub] >> 4;
                }
            }
            for (int r = 0; r < 2; r++) {
                const JValue *cr = jat(cl, r);
                for (int k = 0; k < 16 && cr; k++) {
                    const JValue *cv = jat(cr, k);
                    if (cv)
                        /* W189-L: jd2i gates the clut cast (C11 6.3.1.4 —
                         * hostile inf -> INT_MIN -> & 0xFFFF = 0, the
                         * same practical x86-64 result; identical in
                         * range) */
                        g_acidTexClut[r][k] = (unsigned short)(jd2i(cv->num) & 0xFFFF);
                }
            }
            g_acidTexInit = 2;
            g_acidTexSrc = 1;
            sx->hasAcidTex = 1;
        } else if (nb >= 0 || sheet) {
            if (!quiet)
                LOG_ERR("sh1x: acidTex: decoded %d bytes for %dx%d "
                                "(expect >= 128x128 4bpp + 2 clut rows) — using the "
                                "compiled-in default sheet\n", nb, aw, ah);
        }
        free(sheet);
    }
    /* W83 (smoke): SH1X.smokeTex — the smoke family's BLD.TIM REGION (4bpp
     * nibbles, low nibble = even u, row-major from the region origin VRAM
     * (928, 160) = BLD texels (224, 160); ONE CLUT row of 16 = the (304,4)
     * row). Overrides the compiled-in smoke_tim_data.h (the verbatim region)
     * exactly like fireTex. The addressed region is 32x96; a smaller block is
     * ignored. */
    const JValue *stx = jget(sh, "smokeTex");
    if (stx && stx->type == JV_OBJ) {
        int sw = jint(stx, "width", 0), sh_ = jint(stx, "height", 0);
        int bpp = jint(stx, "bpp", 4);
        int expect = (sw > 0 && sh_ > 0 && sw <= 1024 && sh_ <= 1024) ? (sw * sh_) / 2 : -1;
        const char *b64 = jstr(stx, "pixels", "");
        unsigned char *sheet = expect > 0 ? (unsigned char *)malloc((size_t)expect) : NULL;
        int nb = sheet ? sh_b64_decode(b64, sheet, expect) : -1;
        const JValue *cl = jarr(stx, "clut");
        if (sheet && nb == expect && bpp == 4 && sw >= SMOKE_TEX_W && sh_ >= SMOKE_TEX_H && jcount(cl) >= 1) {
            sh_smoketex_default();
            memset(g_smokeTexIdx, 0, sizeof(g_smokeTexIdx));
            for (int v = 0; v < SMOKE_TEX_H; v++) {
                const unsigned char *row = sheet + (size_t)v * (sw / 2);
                for (int ub = 0; ub < SMOKE_TEX_W / 2; ub++) {
                    g_smokeTexIdx[v][ub * 2]     = row[ub] & 0xF;
                    g_smokeTexIdx[v][ub * 2 + 1] = row[ub] >> 4;
                }
            }
            const JValue *cr = jat(cl, 0);
            for (int k = 0; k < 16 && cr; k++) {
                const JValue *cv = jat(cr, k);
                /* W189-L: jd2i gates the clut cast (C11 6.3.1.4 —
                 * hostile inf -> INT_MIN -> & 0xFFFF = 0, the same
                 * practical x86-64 result; in-range identical) */
                if (cv)
                    g_smokeTexClut[k] = (unsigned short)(jd2i(cv->num) & 0xFFFF);
            }
            g_smokeTexInit = 2;
            g_smokeTexSrc = 1;
            sx->hasSmokeTex = 1;
        } else if (nb >= 0 || sheet) {
            if (!quiet)
                LOG_ERR("sh1x: smokeTex: decoded %d bytes for %dx%d "
                                "(expect >= 32x96 4bpp + 1 clut row) — using the "
                                "compiled-in default sheet\n", nb, sw, sh_);
        }
        free(sheet);
    }
    /* W149 (ufo): SH1X.ufoTex — the UFO family's ENBAN.TIM sheet (4bpp
     * nibbles, low nibble = even u, row-major from the VRAM (896,0) upload
     * origin — the prim's page-12 u 128..255 = the sheet-local u 0..127;
     * ONE CLUT row of 16 = the (768, 128) row). Overrides the compiled-in
     * ufo_tim_data.h (the verbatim TIM) exactly like fireTex. The addressed
     * region is the whole 128x128 sheet; a smaller block is ignored. */
    const JValue *utx = jget(sh, "ufoTex");
    if (utx && utx->type == JV_OBJ) {
        int uw = jint(utx, "width", 0), uh = jint(utx, "height", 0);
        int bpp = jint(utx, "bpp", 4);
        int expect = (uw > 0 && uh > 0 && uw <= 1024 && uh <= 1024) ? (uw * uh) / 2 : -1;
        const char *b64 = jstr(utx, "pixels", "");
        unsigned char *sheet = expect > 0 ? (unsigned char *)malloc((size_t)expect) : NULL;
        int nb = sheet ? sh_b64_decode(b64, sheet, expect) : -1;
        const JValue *cl = jarr(utx, "clut");
        if (sheet && nb == expect && bpp == 4 && uw >= UFO_TEX_W && uh >= UFO_TEX_H && jcount(cl) >= 1) {
            sh_ufoTex_default();
            memset(g_ufoTexIdx, 0, sizeof(g_ufoTexIdx));
            for (int v = 0; v < UFO_TEX_H; v++) {
                const unsigned char *row = sheet + (size_t)v * (uw / 2);
                for (int ub = 0; ub < UFO_TEX_W / 2; ub++) {
                    g_ufoTexIdx[v][ub * 2]     = row[ub] & 0xF;
                    g_ufoTexIdx[v][ub * 2 + 1] = row[ub] >> 4;
                }
            }
            const JValue *cr = jat(cl, 0);
            for (int k = 0; k < 16 && cr; k++) {
                const JValue *cv = jat(cr, k);
                /* W189-L: jd2i gates the clut cast (C11 6.3.1.4 —
                 * hostile inf -> INT_MIN -> & 0xFFFF = 0, the same
                 * practical x86-64 result; in-range identical) */
                if (cv)
                    g_ufoTexClut[k] = (unsigned short)(jd2i(cv->num) & 0xFFFF);
            }
            g_ufoTexInit = 2;
            g_ufoTexSrc = 1;
            sx->hasUfoTex = 1;
        } else if (nb >= 0 || sheet) {
            if (!quiet)
                LOG_ERR("sh1x: ufoTex: decoded %d bytes for %dx%d "
                                "(expect >= 128x128 4bpp + 1 clut row) — using the "
                                "compiled-in default sheet\n", nb, uw, uh);
        }
        free(sheet);
    }
    /* v45: SH1X.envEffects.waterRefract — the DR_WAVE payload (the sewer
     * water). The ripper emits the verbatim TIM: "pixels" = the 4096
     * img_data bytes (4bpp, LOW nibble = even u), "clut" = the 2 rows
     * (16 u16 each). It OVERRIDES the compiled-in defaults
     * (dr_wave_data.h — the same bytes for the authentic TIM), the SAME
     * contract as waterTex/water_tim_data.h. Absent (older GLBs /
     * non-water rooms) = the compiled-in defaults stand. The liveTile
     * block (vramRect, the two layer windows, the ctr rule) is the
     * engine's func_8008E5B4 spec — already implemented verbatim in
     * fx_water_tile_update; the block is record/audit material for this
     * consumer (the formulas below cite it). */
    if (ee && ee->type == JV_OBJ && sx->envFlagIsWaterRefract) {
        const JValue *wr = jget(ee, "waterRefract");
        if (wr && wr->type == JV_OBJ) {
            const char *b64 = jstr(wr, "pixels", "");
            unsigned char sheet[4096];
            int nb = sh_b64_decode(b64, sheet, sizeof(sheet));
            const JValue *cl = jarr(wr, "clut");
            int clRows = jcount(cl);
            if (nb == 4096 && clRows >= 2) {
                /* 4bpp: 2 texels/byte, low nibble = even u (the same
                 * TimFile layout the waterTex path decodes) */
                for (int v = 0; v < 64; v++) {
                    const unsigned char *row = sheet + (size_t)v * 64;
                    for (int ub = 0; ub < 64; ub++) {
                        g_drWaveIdx[v][ub * 2]     = row[ub] & 0xF;
                        g_drWaveIdx[v][ub * 2 + 1] = row[ub] >> 4;
                    }
                }
                for (int r = 0; r < 2; r++) {
                    const JValue *cr = jat(cl, r);
                    for (int k = 0; k < 16 && cr; k++) {
                        const JValue *cv = jat(cr, k);
                        /* W189-L: jd2i gates the clut cast (C11 6.3.1.4 —
                         * hostile inf -> INT_MIN -> & 0xFFFF = 0, the
                         * same practical x86-64 result; identical in
                         * range) */
                        if (cv)
                            g_drWaveClut[r][k] =
                                (unsigned short)(jd2i(cv->num) & 0xFFFF);
                    }
                }
                sx->hasDrWave = 1;
                g_waterTileEverUpdated = 0;  /* re-seed the live tile from
                                                the new sheet (see
                                                fx_water_live_rgba) */
            } else if (nb >= 0) {
                if (!quiet)
                    LOG_ERR("sh1x: waterRefract: decoded %d bytes "
                                    "(expect 4096) — the compiled-in DR_WAVE "
                                    "default stands\n",
                            nb);
            }
        }
    }
    const JValue *ml = jget(sh, "mapLink");
    if (ml && ml->type == JV_OBJ) {
        sx->hasMapLink = 1;
        snprintf(sx->mapLink.tag, sizeof(sx->mapLink.tag), "%s",
                 jstr(ml, "tag", ""));
        sx->mapLink.chunkX = jint(ml, "chunkX", 0);
        sx->mapLink.chunkZ = jint(ml, "chunkZ", 0);
        sx->mapLink.activeChunks = jint(ml, "activeChunks", 4);
        sx->mapLink.isExterior = jintb(ml, "isExterior", 0);
        const JValue *nbs = jarr(ml, "neighbors");
        int nnb = jcount(nbs);
        for (int k = 0; k < nnb && k < 8; k++) {
            const JValue *n = jat(nbs, k);
            if (!n) continue;
            sx->mapLink.nbs[sx->mapLink.nNbs].dx = jint(n, "dx", 0);
            sx->mapLink.nbs[sx->mapLink.nNbs].dz = jint(n, "dz", 0);
            snprintf(sx->mapLink.nbs[sx->mapLink.nNbs].room, 16, "%s",
                     jstr(n, "room", ""));
            sx->mapLink.nNbs++;
        }
    }
    /* ---- v50 (W70): SH1X.cameras — the game's own fixed cameras (the
     * decomp g_MapOverlayHdr.cameraPaths tables; 43 overlays / 2312 zones
     * / 591 FIX_ANG (the VER_USA build census — the pre-audit 2358/593
     * parse kept both branches of the #if release conditionals);
     * tools/gen_camera_table.py + the verbatim
     * vc_main.c settled port — docs/CAMERA_SYSTEM.md). The verbatim zone
     * table rides the GLB for audit/re-derivation (the engine keeps the
     * counts); the derived fixedAngles load as player-facing cameras
     * (--fixcam N / the camdat fixCam resolution / camtrack suggestions).
     * Malformed entries are SKIPPED (finite + the engine domain |v|<=1e5,
     * the same guard as --cam); a truncated list keeps the valid prefix.
     * W79: the SCHEMA SPLIT — `fixedAngles` carries ONLY the game's TRUE
     * fixed angles (VC_MV_FIX_ANG) and the chase/road-family PREVIEWS ride
     * `zoneCameras` (MOVING cameras in-game). The engine concatenates
     * [fixedAngles..., zoneCameras...] so every --fixcam N / camdat fixCam
     * index keeps pointing at the SAME camera as the pre-W79 single list
     * (the ripper's emission order is unchanged); a pre-W79 GLB (no
     * zoneCameras key) parses exactly as before. */
    {
        const JValue *cams = jget(sh, "cameras");
        if (cams && cams->type == JV_OBJ) {
            const JValue *fa = jarr(cams, "fixedAngles");
            const JValue *zc = jarr(cams, "zoneCameras");   /* W79 */
            sx->hasCameras = 1;
            sx->camZoneCount = jint(cams, "zoneCount", 0);
            sx->camFovDeg = (float)jnum(cams, "fovDeg", 53.1301);
            if (!isfinite(sx->camFovDeg) || sx->camFovDeg <= 1e-3f ||
                sx->camFovDeg > 175.0f)
                sx->camFovDeg = 53.1301f;   /* W72: a hostile block
                                              * default (0/neg/inf/175+)
                                              * must not defeat the
                                              * per-entry degenerate
                                              * guard's fallback —
                                              * the PS1 value stands
                                              * (2*atan(112/224)) */
            sx->camFixCount = 0;
            sx->camFixAngCount = 0;   /* W79: the true fixed-angle count */
            /* W79: two passes — fixedAngles first, then zoneCameras (the
             * concatenation preserves the pre-W79 index order). */
            for (int pass = 0; pass < 2; pass++) {
            const JValue *list = pass == 0 ? fa : zc;
            int n = jcount(list);
            for (int k = 0; k < n && sx->camFixCount < SH1X_MAX_FIXED_CAMS;
                 k++) {
                const JValue *c = jat(list, k);
                if (!c || c->type != JV_OBJ) continue;
                Sh1xCam *fc = &sx->camFixed[sx->camFixCount];
                /* W72: strict vec3 elements — the shared jvec3 only
                 * checks the count, coercing non-numeric elements
                 * (JV_NULL/JV_STR -> 0, true -> 1), so a hand-edited
                 * [null,5,null] eye booted as (0,5,0) instead of being
                 * skipped. The ripper always emits numbers; hostile /
                 * hand-edited GLBs are the audience of "malformed
                 * entries are SKIPPED" (the block comment above). */
                const JValue *gev = jarr(c, "eye");
                const JValue *gwv = jarr(c, "watch");
                if (!gev || !gwv) continue;
                if (jcount(gev) < 3 || jcount(gwv) < 3) continue;
                int okv = 1;
                for (int a = 0; a < 3; a++)
                    if (jat(gev, a)->type != JV_NUM ||
                        jat(gwv, a)->type != JV_NUM) { okv = 0; break; }
                if (!okv) continue;
                if (!jvec3(c, "eye", fc->eye)) continue;
                if (!jvec3(c, "watch", fc->watch)) continue;
                int ok = 1;
                for (int a = 0; a < 3; a++)
                    if (!isfinite(fc->eye[a]) || !isfinite(fc->watch[a]) ||
                        fabsf(fc->eye[a]) > 1e5f ||
                        fabsf(fc->watch[a]) > 1e5f) { ok = 0; break; }
                if (!ok) continue;
                fc->fovDeg = (float)jnum(c, "fovDeg", (double)sx->camFovDeg);
                if (!isfinite(fc->fovDeg) || fc->fovDeg <= 1e-3f ||
                    fc->fovDeg > 175.0f)
                    fc->fovDeg = sx->camFovDeg;   /* degenerate -> block dflt */
                /* W89 F-F hardening: clamp lensFlareIdx to the engine's
                 * e_LensFlareType range 0..5 (0 Default | 1 Custom |
                 * 2..5 Preset1..4 — the enum the --lensflare CLI guards,
                 * sh1_main.c:3372-3383: out-of-range is rejected there;
                 * a hand-edited GLB must not index past the flare tables
                 * here, so out-of-range folds to 0 like the CLI's "bad
                 * --lensflare (0..5)" reject -> Default). */
                fc->lensFlareIdx = jint(c, "lensFlareIdx", 0);
                if (fc->lensFlareIdx < 0 || fc->lensFlareIdx > 5)
                    fc->lensFlareIdx = 0;
                fc->zone = jint(c, "zone", -1);
                fc->isolated = jintb(c, "isolated", 0);
                /* W79: `isFixAng` — the game's TRUE fixed angle (the
                 * camMvType string; absent -> a pre-W79 GLB, where the
                 * mixed list keeps 0 and the entry stays bootable). */
                const char *mt = jstr(c, "camMvType", NULL);
                fc->isFixAng = (mt && strcmp(mt, "VC_MV_FIX_ANG") == 0);
                if (pass == 0 && fc->isFixAng)
                    sx->camFixAngCount++;   /* W79 census (the split list
                                             * is FIX_ANG-only by emission;
                                             * a hostile mixed list still
                                             * counts only its true ones) */
                sx->camFixCount++;
            }
            }
            /* ---- W82 (camsys): the verbatim zone table -> VcRoadData ----
             * The ripper's zones[] are the decomp camera_paths records with
             * the Q4 / Q8_ANGLE grids DECODED to metres / degrees (Q4(x) ->
             * x/16, Q8_ANGLE -> deg); vcam_zone_from_json re-quantizes onto
             * the same grids (lrintf on exact multiples), so the runtime reads
             * the table the hardware reads. A malformed record is skipped;
             * an END record is kept verbatim and a terminator is appended. */
            {
                const JValue *zs = jarr(cams, "zones");
                int nz = jcount(zs);
                sx->camZones = (VcRoadData *)calloc((size_t)nz + 1, sizeof(VcRoadData));
                sx->camZoneParsed = 0;
                for (int k = 0; k < nz; k++) {
                    const JValue *z = jat(zs, k);
                    if (!z || z->type != JV_OBJ || !sx->camZones) continue;
                    const JValue *sw = jarr(z, "sw"), *rd = jarr(z, "rd");
                    if (jcount(sw) < 4 || jcount(rd) < 4) continue;
                    float swv[4], rdv[4];
                    int ok = 1;
                    for (int a = 0; a < 4; a++) {
                        if (jat(sw, a)->type != JV_NUM || jat(rd, a)->type != JV_NUM) { ok = 0; break; }
                        swv[a] = (float)jat(sw, a)->num;
                        rdv[a] = (float)jat(rd, a)->num;
                        if (!isfinite(swv[a]) || !isfinite(rdv[a]) ||
                            fabsf(swv[a]) > 2000.0f || fabsf(rdv[a]) > 2000.0f) ok = 0;
                    }
                    if (!ok) continue;
                    float max_hy = (float)jnum(z, "lim_rd_max_hy", 0.0),
                          min_hy = (float)jnum(z, "lim_rd_min_hy", 0.0),
                          ofs_hy = (float)jnum(z, "ofs_watch_hy", 0.0),
                          fix_x = (float)jnum(z, "fix_ang_x", 0.0),
                          fix_y = (float)jnum(z, "fix_ang_y", 0.0);
                    if (!isfinite(max_hy) || !isfinite(min_hy) || !isfinite(ofs_hy) ||
                        !isfinite(fix_x) || !isfinite(fix_y)) continue;
                    VcRoadData r;
                    if (!vcam_zone_from_json(swv, rdv, jstr(z, "flags", ""), jstr(z, "area", "VC_AREA_TINY"),
                                             jstr(z, "rd_type", "VC_RD_TYPE_ROAD"), jstr(z, "mv_y_type", "VC_MV_CHASE"),
                                             jstr(z, "cam_mv_type", "VC_MV_CHASE"), max_hy, min_hy, ofs_hy,
                                             jstr(z, "lens_flare", "LensFlareType_Default"), fix_x, fix_y,
                                             jintb(z, "end", 0), &r))
                        continue;
                    sx->camZones[sx->camZoneParsed++] = r;
                }
                if (sx->camZones && (sx->camZoneParsed == 0 ||
                    !(sx->camZones[sx->camZoneParsed - 1].flags & VC_RD_END_DATA_F))) {
                    /* the table terminator (screen/data.c:31-40 record 2)   */
                    VcRoadData end;
                    memset(&end, 0, sizeof(end));
                    end.flags = VC_RD_END_DATA_F;
                    end.area_size_type = VC_AREA_TINY;
                    end.rd_type = VC_RD_TYPE_ROAD;
                    end.mv_y_type = VC_MV_CHASE;
                    end.cam_mv_type = VC_MV_CHASE;
                    sx->camZones[sx->camZoneParsed++] = end;
                }
            }
        }
    }
    /* ---- v36: the tvPaint tables (map4_s03 func_800D88C8's data, the
     * VIN/MAP4_S03.BIN decode; see the TvPaint block comment) -------- */
    memset(&sx->tvp, 0, sizeof(sx->tvp));
    {
        const JValue *tvp = jget(sh, "tvPaint");
        if (tvp) {
            sx->tvp.hasTv = 1;
            const JValue *scr = jarr(tvp, "screens");
            int nscr = jcount(scr);
            for (int k = 0; k < nscr && k < TV_SCREENS; k++) {
                const JValue *s = jat(scr, k);
                if (!s) continue;
                sx->tvp.big[k] = jintb(s, "big", 0);
                const JValue *ca = jarr(s, "cA"), *cb = jarr(s, "cB");
                /* W189-L: the defined cast (C11 6.3.1.4) — the count
                 * gate checks arity, not the double's range; a hostile
                 * 1e999 element is inf at the raw (int). jd2i == (int)x
                 * in-range, inf/NaN/out-of-range -> INT_MIN (the x86-64
                 * cvttsd2si result). */
                if (jcount(ca) >= 3) {
                    sx->tvp.cA[k][0] = jd2i(jat(ca, 0)->num);
                    sx->tvp.cA[k][1] = jd2i(jat(ca, 1)->num);
                    sx->tvp.cA[k][2] = jd2i(jat(ca, 2)->num);
                }
                if (jcount(cb) >= 3) {
                    sx->tvp.cB[k][0] = jd2i(jat(cb, 0)->num);
                    sx->tvp.cB[k][1] = jd2i(jat(cb, 1)->num);
                    sx->tvp.cB[k][2] = jd2i(jat(cb, 2)->num);
                }
            }
            const JValue *sty = jarr(tvp, "styles");
            int nsty = jcount(sty);
            for (int k = 0; k < nsty && k < TV_STYLES; k++) {
                const JValue *s = jat(sty, k);
                if (!s) continue;
                TvStyle *t = &sx->tvp.style[k];
                t->tp = jint(s, "tp", 0);
                t->clutWord = jint(s, "clut", 0);
                t->u0 = jint(s, "u0", 0);
                t->v0 = jint(s, "v0", 0);
                t->du = jint(s, "du", 0);
                t->dv = jint(s, "dv", 0);
                t->ru = jint(s, "ru", 0);
                t->rv = jint(s, "rv", 0);
            }
            sx->tvp.bright = jint(tvp, "flickBright", 188);
            sx->tvp.dim = jint(tvp, "flickDim", 164);
            sx->tvp.flickMask = jint(tvp, "flickMask", 0xB);
            const JValue *ps = jarr(tvp, "paletteStrip");
            int nps = jcount(ps);
            for (int r = 0; r < nps && r < 12; r++) {
                const JValue *row = jat(ps, r);
                int nc = jcount(row);
                for (int c = 0; c < nc && c < 256; c++) {
                    const JValue *v = jat(row, c);
                    /* W189-L: jd2i gates the (unsigned short)(int) —
                     * (int)inf is C11 6.3.1.4 UB; INT_MIN -> (unsigned
                     * short)0 (mod 2^16) is the same practical result. */
                    sx->tvp.strip[r][c] = v ? (unsigned short)jd2i(v->num) : 0;
                }
            }
        }
    }
    const JValue *pa = jarr(sh, "propAnims");
    int npa = jcount(pa);
    for (int k = 0; k < npa && k < 64; k++) {
        const JValue *e = jat(pa, k);
        if (!e) continue;
        Sh1xPropAnim *a = &sx->anims[sx->nAnims];
        memset(a, 0, sizeof(*a));
        snprintf(a->object, sizeof(a->object), "%s", jstr(e, "object", ""));
        const char *drv = jstr(e, "driver", "");
        if (!strcmp(drv, "spin") || !strcmp(drv, "spinRng") ||
            !strcmp(drv, "spinConst"))   a->driver = 0;
        else if (!strcmp(drv, "fanArray")) a->driver = 1;
        else if (!strcmp(drv, "tvNoise"))  a->driver = 2;   /* LCG core ticks;
                                                            paint deferred */
        else if (!strcmp(drv, "translate")) a->driver = 3;
        else if (!strcmp(drv, "doorRattle")) a->driver = 4;
        else if (!strcmp(drv, "dampedSwing")) a->driver = 5;
        else if (!strcmp(drv, "kickSwing")) a->driver = 8;
        else if (!strcmp(drv, "gravityScatter")) a->driver = 9;
        else if (!strcmp(drv, "stoneChoreo")) a->driver = 10;
        else if (!strcmp(drv, "lightFlicker")) a->driver = 11;
        else if (!strcmp(drv, "sineBob")) a->driver = 12;
        else if (!strcmp(drv, "carouselSpin")) a->driver = 13;
        else if (!strcmp(drv, "ferrisWheel")) a->driver = 14;
        else if (!strcmp(drv, "lissajousOrbit")) a->driver = 15;
        else if (!strcmp(drv, "slideDoor")) a->driver = 16;
        else if (!strcmp(drv, "rngWalk")) a->driver = 17;
        else if (!strcmp(drv, "fallOnce")) a->driver = 18;
        else if (!strcmp(drv, "binSpin")) a->driver = 19;
        else if (!strcmp(drv, "scrollBelt")) a->driver = 20;
        else if (!strcmp(drv, "waterRipple")) a->driver = 21; /* map5_s00 */
        else if (!strcmp(drv, "particles")) a->driver = 22;  /* waterfall */
        else if (!strcmp(drv, "ufo")) a->driver = 24;   /* W149: the UFO
                    family (ufo.c — the ENBAN saucers of the five
                    Channeling-Stone cutscenes). The entry is a
                    manifest-level row (pos None — the stateVar is
                    cutscene .data); the family itself binds on
                    SH1X.env.overlay (ufoOverlay, the five map headers'
                    func_B4 slot), and the runtime lives in sh1_ufo.c —
                    this branch carries the row so the catalog parse no
                    longer skips the family (the W148 C3 gap: "driver
                    ufo is catalog-only: NO current consumer"). NO tick
                    here: the particle draw is one-shot (field_A = 0 at
                    the draw's head, ufo.c:65) and the emitter cadence
                    is the cutscene state machine (the glass family's
                    event contract). */
        else if (!strcmp(drv, "cutscene"))  a->driver = 7;  /* idle default */
        else if (!strcmp(drv, "static"))   a->driver = 23; /* v40: the static
                    WorldObjects catalog — pose at rot0/pos (the pose fn's
                    default), no tick; the gate hides un-added objects. */
        else continue;                    /* unknown driver: not played */
        a->jsonIdx = k;      /* v43 (E-02-2): the source JSON entry index */
        const JValue *p = jarr(e, "pos");
        if (p && p->count >= 3) {
            a->pos[0] = (float)jat(p, 0)->num;
            a->pos[1] = (float)jat(p, 1)->num;
            a->pos[2] = (float)jat(p, 2)->num;
        }
        /* v31.4: manifest-level entry = the pos is NOT a numeric 3-array
         * ("table:D_*" / None) — the ripper attaches these to every room
         * of the area tag; the room-cell chunk gate must not apply (see
         * the struct comment). Numeric-pos entries stay cell-gated. */
        a->manifestLevel = !(p && p->count >= 3);
        const JValue *r0 = jarr(e, "rot0");
        if (r0 && r0->count >= 3) {
            a->rot0[0] = (float)jat(r0, 0)->num;
            a->rot0[1] = (float)jat(r0, 1)->num;
            a->rot0[2] = (float)jat(r0, 2)->num;
        }
        /* v39: the particles/<waterfall> stream block — the VERBATIM
         * s_MapOverlayHdr_94 emitter table (the v39 ripper's
         * propAnims[].stream; map1_s02.c:1488-1522). The DEFAULTS below
         * are the SAME verbatim raw Q12 values (the C Q12() truncation
         * toward zero: -16.4f->-67174, 0.1f->409, -51.2f->-209715,
         * 1.6f->6553, 0.4f->1638, 0.5f->2048, 0.05f->204; Q12_ANGLE
         * 90deg->1024, 270deg->3072) so pre-v39 GLBs (no stream block)
         * render identically. The terminator slot 2 carries ONLY the
         * fields map1_s02.c:1516-1521 sets (len 0, y 409, width 1638,
         * spread 1638, rampHalf 2048); the rest stay BSS-zero. */
        if (a->driver == 22) {
            static const int defSeg[3][12] = {
                /* x, y, z, len, horiz, heading, width, tileLen, scroll,
                 * spread, rampHalf, flowBase                                */
                {-67174, 409, -209715, 6553, 1, 1024, 1638, 2048, 204,
                 1638, 2048, 204},
                {-60620, 409, -209715, 6553, 1, 3072, 1638, 2048, 204,
                 1638, 2048, 204},
                {0, 409, 0, 0, 1, 0, 1638, 0, 0, 1638, 2048, 0},
                /* ^horiz=1 (audit A6): field_30==0 IS the horizontal
                 * branch — BSS-zero reads as horizontal, not vertical */
            };
            for (int sg = 0; sg < 4; sg++) {
                Sh1xWaterSeg *w = &a->wfSeg[sg];
                const int *d = defSeg[sg < 3 ? sg : 3 - 1];
                w->x = d[0]; w->y = d[1]; w->z = d[2]; w->len = d[3];
                w->horiz = d[4]; w->heading = d[5]; w->width = d[6];
                w->tileLen = d[7]; w->scrollSpd = d[8]; w->spread = d[9];
                w->rampHalf = d[10]; w->flowBase = d[11];
            }
            a->wfSegCount = 2;
            a->wfDrops = 10;
            const JValue *st = jget(e, "stream");
            if (st && st->type == JV_OBJ) {
                const JValue *segs = jarr(st, "segments");
                int nsg = jcount(segs);
                if (nsg > 4) nsg = 4;
                for (int sg = 0; sg < nsg; sg++) {
                    const JValue *s = jat(segs, sg);
                    if (!s) continue;
                    Sh1xWaterSeg *w = &a->wfSeg[sg];
                    /* W189-L: the Q12 quantizations route through jd2i —
                     * jnum is type-gated but NOT range-gated: a hostile
                     * 1e999 field -> inf -> x*4096.0 = inf and the raw
                     * (int) is C11 6.3.1.4 UB. jd2i(x) == (int)x in-range
                     * (bit-for-bit), inf/NaN/out-of-range -> INT_MIN —
                     * the same practical x86-64 cvttsd2si result. */
                    w->x = jd2i(jnum(s, "x", w->x / 4096.0) * 4096.0);
                    w->y = jd2i(jnum(s, "y", w->y / 4096.0) * 4096.0);
                    w->z = jd2i(jnum(s, "z", w->z / 4096.0) * 4096.0);
                    w->len = jd2i(jnum(s, "len", w->len / 4096.0) * 4096.0);
                    /* W119 (the A5/B-B9 class): an authored 0 len reaches
                     * sh_rng_next() % wfSeg[i].len at sh1_tvnoise.c:338
                     * (the water.c:31 'Rng_Rand16() % field_28[i]' port —
                     * the engine's field_28 is never 0 in real data) ->
                     * SIGFPE, the whole-app crash. The same clamp class
                     * as tileLen below and wfSegCount at the count. */
                    if (w->len < 1) w->len = 1;
                    w->horiz = jintb(s, "horizontal", w->horiz);
                    w->heading = jd2i(jnum(s, "heading",
                                            w->heading * 360.0 / 4096.0)
                                       * 4096.0 / 360.0);   /* W189-L */
                    w->width = jd2i(jnum(s, "width",
                                           w->width / 4096.0) * 4096.0);  /* W189-L */
                    w->tileLen = jd2i(jnum(s, "tileLen",
                                             w->tileLen / 4096.0) * 4096.0); /* W189-L */
                    /* v40 audit (B-B9): an authored 0 hangs the surface
                     * scroll `while (wfScroll >= tileLen) -=` loop (the
                     * v39-A5 segmentCount clamp's adjacent zero — the
                     * engine's own field_44 is never 0 in real data,
                     * water.c:704-707). Clamp at parse, the A5 pattern. */
                    if (w->tileLen < 1) w->tileLen = 1;
                    w->scrollSpd = jd2i(jnum(s, "scrollSpeed",
                                              w->scrollSpd / 4096.0)
                                         * 4096.0);   /* W189-L */
                    w->spread = jd2i(jnum(s, "spread",
                                           w->spread / 4096.0) * 4096.0);   /* W189-L */
                    w->rampHalf = jd2i(jnum(s, "rampHalf",
                                              w->rampHalf / 4096.0) * 4096.0);   /* W189-L */
                    w->flowBase = jd2i(jnum(s, "flowBase",
                                              w->flowBase / 4096.0) * 4096.0);   /* W189-L */
                }
                a->wfSegCount = jint(st, "segmentCount", a->wfSegCount);
                a->wfDrops = jint(st, "droplets", a->wfDrops);
                if (a->wfDrops > 16) a->wfDrops = 16;
                if (a->wfSegCount > 3) a->wfSegCount = 3;
                if (a->wfSegCount < 1) a->wfSegCount = 1;  /* audit A5: an
                                             authored 0 would hit Rng%0
                                             (SIGFPE) and OOB wfSeg reads */
            }
            a->wfHasStream = 1;
        }
        a->rate = (float)jnum(e, "rate", jnum(e, "rngBase", 0.0));
        a->rngBase = (float)jnum(e, "rngBase", -180.0);
        a->rngMask = jint(e, "rngMask", 0x1FF);
        /* v27.2 (B-2): spinConst entries carry ONLY rate — the parse
         * defaults (-180/0x1FF) poisoned them (SU00FF run: SPHERE_H at
         * -400.9deg/2s vs the engine's -180; WHEEL_HI -395.6 vs +30).
         * Apply the RNG form ONLY when the fields are AUTHORED. */
        a->hasRng = (jget(e, "rngBase") != NULL) || (jget(e, "rngMask") != NULL);
        a->rattleD = 0;                   /* doorRattle kick state          */
        a->kick = (float)jnum(e, "kick", 0.0);
        a->restAngle = (float)jnum(e, "rest", jnum(e, "restAngle", 0.0));
        a->angVelMax = (float)jnum(e, "angVelMax", 0.0);
        /* v27 raw-unit swing params (engine Q12 angle ints, 4096=360deg) */
        a->rawVyFloor  = jint(e, "vyFloorRaw", -91);
        a->rawAngAccel = jint(e, "angAccelRaw", -113);
        a->rawAngVelFloor = jint(e, "angVelFloorRaw", -56);
        a->rawKickVel  = jint(e, "kickVelRaw", -128);
        a->rawOpenLimit = jint(e, "openLimitRaw", -1920);
        a->rawBounceHi = jint(e, "bounceHiRaw", -1791);
        a->rawSettle  = jint(e, "settleRaw", -1790);
        a->rawRebound = jint(e, "reboundVelRaw", 32);
        a->kickPhase = 0;
        a->sharedLeader = -1;
        a->ferrisLead = -1;   /* W221: set by the post-parse ferris pass */
        a->count = jint(e, "count", jint(e, "arms", jint(e, "bladeCount", 1)));
        /* lightFlicker verbatim (map1_s05.c:287-305 init, 336-360 update):
         * periods D_800D86FC[0..1] = 0x40 = 64, amplitude D_800D86FE = 48;
         * v27.2 (B-3): the v27 parse zeroed both periods (never flickered)
         * and mis-rounded the Q12 constants (5534/2458 vs the engine's
         * truncating Q12(1.35)=5529 / Q12(0.6)=2457 / Q12(0.9)=3686). */
        a->flBase = (float)jnum(e, "base", 1.35);
        a->flAmpA = (float)jnum(e, "ampA", 0.9);
        a->flAmpB = (float)jnum(e, "ampB", 0.6);
        a->flRampThresh = jint(e, "rampThreshRaw", 262144);
        a->flPer0 = jint(e, "per0", 64);
        a->flPer1 = jint(e, "per1", 64);
        a->flAmp  = jint(e, "amp", 48);
        /* movement driver params */
        a->mvMaster = 0; a->mvMaster2 = 0; a->mvWrap = 0; a->mvWrapCount = 0;
        a->mvVel = 0; a->mvState = 0; a->mvTimer = 0;
        for (int q = 0; q < 4; q++) { a->mvPend[q] = 0; a->mvPendVel[q] = 0; }
        a->posPerInstN = 0;
        a->rotY180From = jint(e, "rotY180From", 7);
        /* v27.2: fanArray per-instance split — map4_s02.c:140-149: i<7
         * angle -= dt*Q12_ANGLE(90), i>=7 angle += (per-fan state
         * D_800ED8B0[i], NOT one shared master) */
        a->fanSplit = jint(e, "spinSplit", 7);
        for (int q = 0; q < 16; q++) a->fanAng[q] = 0;
        /* v32 (S18): slideDoor verbatim params (catalog "speed"/"accel"
         * — sharedFunc_800D15F0_3_s01.h:341-353 / map7_s01_2.c:2081-2105) */
        if (a->driver == 16) {
            a->rate = (float)jnum(e, "speed", 0.35);
            a->kick = (float)jnum(e, "accel", 0.8);
        }
        /* v32 (S18): slideDoor per-door index (g_WorldObject_Dr order,
         * sharedFunc_800D15F0_3_s01.h:341-353: vz += dt*(i&1 ? +v : -v)) */
        a->slideIdx = jint(e, "slideIdx", 0);
        a->slideVelRaw = 0; a->fallArmed = 0; a->fallTorque = 0;
        a->fallVel = 0; a->stoneStep = 0; a->stoneData = 0;
        a->stoneVel = 0; a->binAng = 0;
        for (int q = 0; q < 16; q++) {
            a->wrT[q] = 0; a->wrSel[q] = 0; a->wrX[q] = 0; a->wrZ[q] = 0;
            a->wfAlive[q] = 0; a->wfX[q] = 0; a->wfY[q] = 0;
            a->wfZ[q] = 0; a->wfVy[q] = 0; a->wfEm[q] = 0;
        }
        /* v27.2: gate polarity + cutscene-only (audit D1/C-D4) */
        a->eventGateAlt = jint(e, "eventGateAlt", 0);
        a->cutsceneOnly = jintb(e, "cutsceneOnly", 0);
        {
            const char *pol = jstr(e, "eventGatePolarity", "set");
            a->eventGatePol = !strcmp(pol, "clear") ? 1 :
                              !strcmp(pol, "clear-or") ? 2 : 0;
            /* v31: the tvNoise family is LIVE-WHILE-CLEAR in the engine —
             * Map_WorldObjectsInit inits the TV system only while flag
             * 324 is CLEAR (map4_s03.c:1631 !Get(324) -> func_800D7408)
             * and the tick runs ambient while in chunk (3|4,1)
             * (func_800DA3E0:1779-1780). The catalog entry omits the
             * polarity field (a ripper data gap — it writes plain
             * "eventGate": 324); default driver-2 to CLEAR so the state
             * machine is live at engine-fresh exactly like the engine.
             * An explicit polarity field still wins.                      */
            if (a->driver == 2 && jget(e, "eventGatePolarity") == NULL)
                a->eventGatePol = 1;
        }
        /* v31 rngWalk params (catalog: rotBase 0x800, vzBase 19.7,
         * dirMask 0x1F, dirBias 0x20 — map6_s03.c:266-336 verbatim).
         * v45 (audit D-2): the vz base is the ENGINE runtime constant
         * Q12(19.7f) = 80691 — float32(19.7) = 19.700000762939453125,
         * *4096 = 80691.203125 -> (s32) = 80691 (TO_FIXED truncation).
         * map6_s03.c:334 overwrites position.vz = D_800DFEF2 + Q12(19.7f)
         * EVERY in-chunk frame, so the authored WorldObject_Init pose
         * (itself Q12(19.7f) = 80691, map6_s03.c:202) is never what the
         * engine renders. The old v31.4 code preferred the AUTHORED pose
         * and its comment claimed "DRU0100 pos[2] 19.69921875 = 80690
         * raw, the binary value of Q12(19.7f)" — BOTH FALSE:
         * 19.69921875*4096 = 80688 (the ripper's Q8-grid quantization
         * floorf(19.7*4096)>>4<<4 = 80688, i.e. 3 Q12 / 0.73 mm LOW),
         * and the binary value of Q12(19.7f) is 80691. The catalog's
         * "vzBase" 19.7 is the decomp literal itself: *4096 = 80691.  */
        a->rwRotBase = jint(e, "rotBase", 0x800);
        /* W189-L: jd2i gates the Q12 quantize (C11 6.3.1.4 — a hostile
         * vzBase 1e999 -> inf at the raw (int); in-range identical) */
        a->rwVzBaseQ12 = jd2i(jnum(e, "vzBase", 19.7) * 4096.0);
        a->rwMask = jint(e, "dirMask", 0x1F);
        a->rwBias = jint(e, "dirBias", 0x20);
        /* v31 tvNoise TIM slot list (TV1/2/3.TIM — func_800D7450 loads
         * all three; the slot->TIM binding needs the extern-only
         * D_800DB874 table: data-blocked, kept for the paint fix) */
        a->nTims = 0;
        { const JValue *tims = jarr(e, "tim");
            int nt = jcount(tims);
            for (int q = 0; q < nt && q < 3; q++) {
                const JValue *tv = jat(tims, q);
                if (tv && tv->type == JV_STR)
                    snprintf(a->timNames[q], sizeof(a->timNames[q]), "%s",
                             tv->str);
                else a->timNames[q][0] = 0;
                a->nTims++;
            }
        }
        a->isCabin = jintb(e, "cabin", 0);
        /* W221 (R1-A2-F1): the parity filter marker the ripper emits on the
         * two cabin catalog entries (ipd2gltf.py:1885/:1909 "parityMod") —
         * the runtime's LOCAL->ENGINE arm map (sh1_render.c case 14).
         * Absent (-1: the 3 wheel families, pre-V45 GLBs' unfiltered 5-node
         * cabin families) = the animInst is already the engine arm. */
        a->ferrisParity = jint(e, "parityMod", -1);
        /* v43 (rot0 fix): the per-instance init moved HERE, pre-parse —
         * the v36 commit 6a9e8c1 put `rot0PerInstN = 0; instBase = 0;`
         * in the POST-parse init block (next to tvChannel), which KILLED
         * the instRange/rot0PerInst parse just above: the carousel's
         * D_800EBAFC per-horse yaws (map6_s04_2.c:3636) and the UMA1_HID
         * global indices 6..9 (the i>=6 phase branch) never fired — all
         * horses rendered at the family base rot0. Same pattern as
         * posPerInstN's pre-parse init further up. */
        a->rot0PerInstN = 0; a->instBase = 0;   /* v36: sineBob instRange[0] */
        { const JValue *ir = jarr(e, "instRange");
            if (jcount(ir) >= 1)
                /* W189-L: the defined cast — the count gate checks arity,
                 * not range; hostile 1e999 -> inf -> (int) is C11 6.3.1.4
                 * UB; jd2i is (int)x in-range, INT_MIN otherwise. */
                a->instBase = jd2i(jat(ir, 0)->num);
        }
        { const JValue *rpi = jarr(e, "rot0PerInst");
            int nr = jcount(rpi);
            for (int q = 0; q < nr && q < 16; q++) {
                const JValue *rp = jat(rpi, q);
                /* V54: the JV_ARR type gate — a JSON OBJECT with >=3 members
                 * passes the bare count test (JV_OBJ's count = its member
                 * count) and jat(rp, 0) then returns NULL for the non-array,
                 * so jat(rp,0)->num dereferenced NULL (ASan SEGV, the same
                 * class the V45 subcellTable fix closed at :986). A hostile
                 * or hand-edited GLB with rot0PerInst/posPerInst elements
                 * as objects crashed the loader before the guard. */
                if (rp && rp->type == JV_ARR && rp->count >= 3) {
                    a->rot0PerInst[q][0] = (float)jat(rp, 0)->num;
                    a->rot0PerInst[q][1] = (float)jat(rp, 1)->num;
                    a->rot0PerInst[q][2] = (float)jat(rp, 2)->num;
                    a->rot0PerInstN++;
                }
            }
        }
        /* V44 (C-2): rotStepDeg — the per-instance yaw step (deg): 45.0
         * SAK_POL_ (fence sectors, count 7) / 90.0 MGR_DRL_ + DRL2_ILI
         * (dolls, count 4); the ripper writes NO node rotation for posed
         * emissions, so it is the ONLY per-instance carrier. The default
         * reset sits PRE-parse (NOT beside the post-parse defaults reset
         * at the rot0PerInstN/instBase zeroing below): that spot is the
         * post-parse clobber PR #95 fixes — a reset there would zero
         * this parse the same way 6a9e8c1 killed instBase/rot0PerInstN. */
        a->rotStepDeg = 0.0f;
        a->rotStepDeg = (float)jnum(e, "rotStepDeg", 0.0f);
        { const JValue *ppi = jarr(e, "posPerInst");
            int n = jcount(ppi);
            for (int q = 0; q < n && q < 16; q++) {
                const JValue *pp = jat(ppi, q);
                if (pp && pp->type == JV_ARR && pp->count >= 3) {
                    a->posPerInst[q][0] = (float)jat(pp, 0)->num;
                    a->posPerInst[q][1] = (float)jat(pp, 1)->num;
                    a->posPerInst[q][2] = (float)jat(pp, 2)->num;
                    a->posPerInstN++;
                }
            }
            if (a->driver == 1 && !a->posPerInstN && n > 0)
                a->driver = 7;   /* fanArray w/o per-inst pos: no draw */
        }
        a->bladeCount = jint(e, "bladeCount", 16);
        a->alternate = jintb(e, "alternate", 0);
        a->lcgA = juint(e, "lcgA", 0x7169AC35u);
        a->lcgXorA = juint(e, "lcgXorA", 0xA547B39Eu);
        a->lcgB = juint(e, "lcgB", 0x892D719Cu);
        a->lcgXorB = juint(e, "lcgXorB", 0xC65A4B97u);
        a->durationShift = jint(e, "durationShift", 5);
        a->durationBase = jint(e, "durationBase", 0x555);
        a->eventGate = jint(e, "eventGate", 0);
        /* v40: the statics' eventGate "a|b|c" OR-string (map3_s03's
         * colorsPos flags 265-268) + the AND second flag eventGate2. */
        {
            const JValue *egv = jget(e, "eventGate");
            a->eventGateOrN = 0;
            if (egv && egv->type == JV_STR) {
                const char *s = egv->str;
                const char *p = s;
                for (int q = 0; q < 4; q++) {
                    char *end = NULL;
                    long v = strtol(p, &end, 10);
                    if (end == p) break;
                    a->eventGateOr[q] = (int)v;
                    a->eventGateOrN = q + 1;
                    p = (*end == '|') ? end + 1 : end;
                    if (!*p) break;
                }
                if (a->eventGateOrN) a->eventGate = a->eventGateOr[0];
            }
            a->eventGate2 = jint(e, "eventGate2", 0);
            if (a->eventGate2) {
                const char *p2 = jstr(e, "eventGate2Polarity", "set");
                a->eventGate2Pol = !strcmp(p2, "clear") ? 1 : 0;
            }
        }
        /* v44 (C-6): the driveGate PLAYER_NEAR_POS rects — the ripper
         * emits the engine literals verbatim in the driveGate doc string
         * ("!Get(452) && PLAYER_NEAR_POS(vx,8.0,20.0) &&
         * PLAYER_NEAR_POS(vz,-28.0,22.0) && AABB visible", ipd2gltf.py:
         * 1816-1818 — the exact map6_s04_2.c:3493-3495 literals). The
         * !Get(452/453) half is the eventGate (parsed above); the AABB
         * screen test is a camera-frustum check (not ported); the RECTS
         * gate the ride tick (sh1x_anims_tick). Bases/tols quantized to
         * engine Q12 raw counts — the C TO_FIXED(x,12) truncation. */
        a->dgNear = 0;
        {
            const char *dg = jstr(e, "driveGate", "");
            const char *px = strstr(dg, "PLAYER_NEAR_POS(vx,");
            const char *pz = strstr(dg, "PLAYER_NEAR_POS(vz,");
            float bx = 0.0f, tx = 0.0f, bz = 0.0f, tz = 0.0f;
            /* W189-L: the isfinite gate — a hand-edited driveGate string
             * like PLAYER_NEAR_POS(vx,1e999,20.0) feeds sscanf %f inf
             * (glibc's overflow value) and the (int)(inf*4096.0f)
             * quantizations below were C11 6.3.1.4 UB. A non-finite gate
             * coordinate is NOT a gate the engine ever emits — treat the
             * driveGate as unparsed (dgNear stays 0, the !dgNear engine
             * literals below apply for the ride drivers), and the jd2i
             * routing inside catches the finite-out-of-int32 class too
             * (INT_MIN, the practical cvttsd2si result; in-range
             * bit-for-bit identical — jd2i(x) == (int)x). */
            if (px && pz &&
                sscanf(px, "PLAYER_NEAR_POS(vx,%f,%f", &bx, &tx) == 2 &&
                sscanf(pz, "PLAYER_NEAR_POS(vz,%f,%f", &bz, &tz) == 2 &&
                isfinite(bx) && isfinite(tx) &&
                isfinite(bz) && isfinite(tz)) {
                a->dgBaseXQ12 = jd2i(bx * 4096.0f);
                a->dgTolXQ12  = jd2i(tx * 4096.0f);
                a->dgBaseZQ12 = jd2i(bz * 4096.0f);
                a->dgTolZQ12  = jd2i(tz * 4096.0f);
                a->dgNear = 1;
            }
        }
        /* The ripper catalog carries the driveGate field ONLY on the five
         * FERRIS entries (FW1/FW2/FW3WIR/FWBOX1/FWBOX2, ipd2gltf.py:1816/
         * 1827/1839/1864/1888) — the lissajous WHEEL_BA entry (:1892-1902,
         * no driveGate field) was never given one, and pre-field GLBs would
         * lack it entirely.
         * Default BOTH ride families to their ENGINE literals (verbatim,
         * map6_s04_2.c:3494 ferris / :3501 lissajous); an explicit
         * driveGate field always wins (the !dgNear guard above). */
        if (!a->dgNear && (a->driver == 14 || a->driver == 15)) {
            if (a->driver == 14) {          /* ferris: (vx,8.0,20.0)/
                                             * (vz,-28.0,22.0), :3494     */
                a->dgBaseXQ12 = (int)(8.0f * 4096.0f);
                a->dgTolXQ12  = (int)(20.0f * 4096.0f);
                a->dgBaseZQ12 = (int)(-28.0f * 4096.0f);
                a->dgTolZQ12  = (int)(22.0f * 4096.0f);
            } else {                        /* lissajous: (vx,-16.0,20.0)/
                                             * (vz,-64.0,20.0), :3501     */
                a->dgBaseXQ12 = (int)(-16.0f * 4096.0f);
                a->dgTolXQ12  = (int)(20.0f * 4096.0f);
                a->dgBaseZQ12 = (int)(-64.0f * 4096.0f);
                a->dgTolZQ12  = (int)(20.0f * 4096.0f);
            }
            a->dgNear = 1;
        }
        const JValue *cg = jarr(e, "chunkGate");
        a->hasChunkGate = 0;
        if (cg && cg->count >= 2) {
            /* v27: elements are ints OR 'N|M' strings (the engine's
             * PLAYER_IN_MAP_CHUNK_Z(5)||PLAYER_IN_MAP_CHUNK_Z(6) forms —
             * e.g. map0_s00_2.c:1259-1262). A JV_STR ->num is 0 (the
             * v26 defect: '5|6' parsed to 0). */
            for (int q = 0; q < 2; q++) {
                const JValue *v = jat(cg, q);
                if (!v) continue;
                if (v->type == JV_STR) {
                    const char *s = v->str ? v->str : "";
                    int v0 = 0, v1 = 0;
                    if (sscanf(s, "%d|%d", &v0, &v1) >= 1) {
                        a->chunkGate[q] = v0;
                        a->chunkGateAlt[q] = v1;
                        a->hasChunkGate = 1;
                    }
                } else {
                    /* W189-L: the defined cast — the JV_STR branch above
                     * gates the string class; a hostile JV_NUM 1e999
                     * still reaches this raw (int) (C11 6.3.1.4 UB).
                     * jd2i(x) == (int)x in-range; inf/out-of-range ->
                     * INT_MIN — the practical x86-64 result, defined. */
                    a->chunkGate[q] = jd2i(v->num);
                    a->hasChunkGate = 1;
                }
            }
            if (!a->hasChunkGate) { a->chunkGate[0] = -9999; a->chunkGate[1] = -9999; }
        } else { a->chunkGate[0] = -9999; a->chunkGate[1] = -9999; }
        const char *ax = jstr(e, "axis", "z");
        a->axis = !strcmp(ax, "x") ? 0 : !strcmp(ax, "y") ? 1 : 2;
        /* live state init (verbatim drivers start at rot0/pos) */
        a->cur[0] = a->rot0[0];
        a->cur[1] = a->rot0[1];
        a->cur[2] = a->rot0[2];
        /* V44 C-7: driver 0's accumulator is the RAW Q12 angle count
         * (the engine's D_800E3AAC.vz / g_ObjRotC[i].vz /
         * g_WorldObject[i].rotation.vy start at the WorldObject
         * placement rot — Q12_ANGLE of the authored degrees; every
         * shipped entry has rot0[axis]=0 = the engine's 0). The
         * raw counts are exact in the float slot (|counts| < 2^24).
         * Q12_ANGLE(deg) = (int)(deg/360*4096) trunc — fx_q12_angle's
         * body, inlined here (the helper is declared further down). */
        if (a->driver == 0)
            /* W189-L: jd2i gates the inner (int) — rot0 comes from raw
             * (float)jat(...)->num (:1949-1951), so a hostile 1e999 rot0
             * element is float inf here and (int)(inf/360*4096) was C11
             * 6.3.1.4 UB. jd2i == (int)x in-range (the float arg widens
             * to double exactly); inf/NaN/out-of-range -> INT_MIN — the
             * practical x86-64 result, defined. */
            a->cur[a->axis] =
                (float)jd2i(a->rot0[a->axis] / 360.0f * 4096.0f);
        /* v27.2 (B-4): translate/MOVACHES cur[2] starts at the authored
         * PLACEMENT z (60.0667) — the shelf sits static at engine-fresh. */
        if (a->driver == 3) a->cur[2] = a->pos[2];
        /* v32 (S18): the movement drivers start at the authored pose —
         * slideDoor z = resetZ (sharedFunc_800D15F0_3_s01.h:385-391),
         * fallOnce vy = the fence base, stoneChoreo y/z = the ledge pose
         * (map7_s01_2.c:2152 STONE1_H -139.5,-1.35,-140.6 rot (0,90,0))
         * + rotZ slot cur[0] = rot0[2], binSpin vx = rot0[0], the belt
         * base z = pos[2] (g_WorldObject_UnkPos (100,0,-140)). */
        if (a->driver == 16) a->cur[2] = a->pos[2];
        if (a->driver == 18) a->cur[1] = a->pos[1];
        if (a->driver == 10) { a->cur[0] = a->rot0[2];
                               a->cur[1] = a->pos[1];
                               a->cur[2] = a->pos[2]; }
        if (a->driver == 19) a->cur[0] = a->rot0[0];
        if (a->driver == 20) a->cur[2] = a->pos[2];
        /* W189-L: same class as the driver-0 accumulator above — the
         * rawVy quantize feeds (float)rot0[1] into a raw (int); jd2i
         * keeps every in-range value bit-for-bit and defines the
         * inf/NaN/out-of-range path as INT_MIN. */
        a->rawVy = jd2i(a->rot0[1] * 4096.0f / 360.0f);
        a->rawVel = 0;
        /* v27: the dampedSwing demo start = the post-event pose (the
         * engine's vy=91 raw is set when EventFlag_168 fires; fresh
         * saves start at 0 and the driver is cutscene-gated). */
        if (a->driver == 5 && g_animsDemo)
            a->rawVy = jint(e, "postEventVyRaw", 91);
        /* W145: the TV-noise LCG boots with the compiled overlay's .data
         * bytes, extracted from VIN/MAP4_S03.BIN (overlay base 0x800C9578,
         * file-backed .data — no .bss segment, configs/USA/maps/
         * map4_s03.yaml): offset 0x1239C (D_800DB914) = 0, offset 0x123A0
         * (D_800DB918) = 0x0007A120 = 500000. Per func_800D7394's body
         * (map4_s03.c:406-415) lcgS1 <-> D_800DB914 (the returned masked
         * state, computed FROM lcgS2) and lcgS2 <-> D_800DB918; only
         * func_800D7394 writes them (the map init func_800D7408 does NOT
         * reset them). Same law + precedent as the map7 strike LCG
         * (sh1_lightning.c:215-218: D_800ED73C = 0 / D_800ED740 = 500000,
         * BIN-extracted). The old s2=0 made every draw diverge from the
         * engine from the FIRST one (control: draw1/draw2/draw3 =
         * 13214/6976/27002 at s2=0 vs 2282/24948/6992 at s2=500000). */
        a->lcgS1 = 0; a->lcgS2 = 500000;  /* D_800DB914 / D_800DB918     */
        a->tvChannel = 0;
        /* v31.4 (17-FIX1): --anims-demo = the engine state AFTER the story
         * events — with flag 332 set, the engine's chunk-entry hook does
         * func_800D76BC(3) (map4_s03.c:1787-1795), i.e. the town-center
         * TVs run master state 3 (the ON program walk). Precedent: the
         * dampedSwing postEventVyRaw demo seed below. Engine-fresh
         * (no --anims-demo) stays master 0 (off — pre-intro), engine-true. */
        if (g_animsDemo && a->driver == 2)
            a->tvChannel = 3;
        /* v36 tvNoise ALL-TEN-SCREEN state init (func_800D7548 ->
         * func_800D761C per screen: field_21/22/23/24/2C all zero) */
        for (int si = 0; si < 10; si++) {
            a->tvTimer[si] = 0; a->tvSub[si] = 0; a->tvDur[si] = 0;
            a->tvSlot[si] = 0; a->tvU[si] = 0; a->tvV[si] = 0;
            a->tvPat[si] = 0; a->tvPatT[si] = 0; a->tvDone[si] = 0;
        }
        /* v31 rngWalk live state init (Map_WorldObjectsInit:296-299 —
         * D_800DFEF0/2/4/5 all start 0; the base rot/pos come from the
         * authored WorldObject_Init pose ("SITAI_NE", 75, 0.5, 19.7,
         * rot (0,180,0)) = rotBase 0x800 + the walker offset)       */
        a->rwVy = 0; a->rwVelVy = 0; a->rwVz = 0; a->rwVelVz = 0;
        sx->nAnims++;
    }
    /* v27: sharedRot leader resolution — followers use the leader's live
     * state verbatim (the engine adds WHEEL2_H/AXIS2_BA with the SAME
     * rotation vector as the leader; map0_s00_2.c:52-53). MUTUAL pairs
     * (DOOR1_BA<->CHAIN2_1 both name each other — the engine's ONE shared
     * rot vector D_800F538C) are broken: both entries tick their own
     * identical deterministic state (no leader), which is exactly the
     * shared-vector behavior for deterministic drivers. */
    for (int k = 0; k < sx->nAnims; k++) {
        const char *sh_name = NULL;
        /* re-walk the JSON to find sharedRot of entry k — by its SOURCE
         * JSON index (v43 E-02-2: sx->anims[] is COMPACTED, the null and
         * unknown-driver entries at 1959/1991 skip without nAnims++, so
         * indexing the JSON by the compacted k desynced by the number of
         * skipped predecessors and read the WRONG entry's sharedRot) */
        const JValue *pa2 = jarr(sh, "propAnims");
        int npa2 = jcount(pa2);
        int jk = sx->anims[k].jsonIdx;
        if (jk >= 0 && jk < npa2 && jk < 64) {
            const JValue *e2 = jat(pa2, jk);
            sh_name = e2 ? jstr(e2, "sharedRot", "") : NULL;
        }
        if (sh_name && *sh_name) {
            /* v43 (E-02-1): sharedRot targets may carry the ripper's '#N'
             * duplicate suffix (ipd2gltf.py MAP2_S00 drawbridge pair 2
             * emits "AXIS2_BA#2" — the SECOND same-name catalog entry; the
             * same '#' convention the item binder's name match honors).
             * Parse the trailing '#N' into stem + copy index, compare the
             * stem and skip the first N-1 same-stem matches; if the Nth
             * match does not exist, fall back to the FIRST same-stem entry
             * (THRFE08's in-room anims are the pair-2 set only, so the
             * fallback yields AXIS1_HI <-> AXIS2_BA mutual -> the cycle
             * break below gives the engine's one-shared-vector semantics
             * for deterministic drivers, exactly as pair 1 behaves). */
            char stem[64];
            int copyN = 1;
            const char *hash = strrchr(sh_name, '#');
            if (hash) {
                char *end = NULL;
                long n = strtol(hash + 1, &end, 10);
                if (n >= 1 && end && *end == '\0') {
                    size_t sl = (size_t)(hash - sh_name);
                    if (sl >= sizeof(stem)) sl = sizeof(stem) - 1;
                    memcpy(stem, sh_name, sl);
                    stem[sl] = '\0';
                    sh_name = stem;
                    copyN = (int)n;
                }
            }
            int leader = -1, seen = 0;
            for (int m = 0; m < sx->nAnims; m++) {
                if (m != k && !strcmp(sx->anims[m].object, sh_name)) {
                    if (leader < 0) leader = m;   /* fallback: first stem */
                    if (++seen == copyN) { leader = m; break; }
                }
            }
            if (leader >= 0)
                sx->anims[k].sharedLeader = leader;
        }
    }
    /* cycle break: A->B and B->A would infinitely recurse in the pose fn
     * and double-skip in the tick — clear both links (independent equal
     * ticks, engine-shared-state semantics for deterministic drivers). */
    for (int k = 0; k < sx->nAnims; k++) {
        int m = sx->anims[k].sharedLeader;
        if (m >= 0 && m < sx->nAnims && sx->anims[m].sharedLeader == k) {
            sx->anims[k].sharedLeader = -1;
            sx->anims[m].sharedLeader = -1;
        }
    }
    /* W221 (R1-A2-F1): the ferris ONE-SYSTEM link. The engine has ONE ride
     * update — func_800E6CB8, called ONCE per frame while the player is in
     * the near rect + on screen (Map_WorldObjectsUpdate's default case,
     * map6_s04_2.c:3493-3497) — advancing ONE master D_800EBB30 (:3743-3744),
     * ONE wrap counter D_800EBB34 (:3749) and ONE shared pendulum set
     * D_800EBB10[4]/D_800EBB20[4] (file-scope q19_12[4], include/maps/
     * map6/map6_s04.h:199-202; the wrap shift + the 4-slot update with the
     * per-slot Rng_Rand16 draws live in that one function, :3751-3808).
     * The 5 GLB families (FW1_BACK/FW2_BACK/FW3WIR_H wheels + FWBOX1_B/
     * FWBOX2_B cabins) are 5 MODELS of that ONE system — the arm loop adds
     * all 3 wheel models per arm (:3821-3824) and ONE parity-selected
     * cabin (:3838) — not 5 independent tickers. Every driver-14 anim
     * points at the FIRST one (the deterministic state owner; the engine
     * order is the catalog's, FW1_BACK first); the tick runs only on it
     * (sh1_tvnoise.c case 14) and pushes the shared state to the
     * followers, so each family's pose path reads the ONE set. */
    {
        int ferrisLead = -1;
        for (int k = 0; k < sx->nAnims; k++) {
            if (sx->anims[k].driver != 14) continue;
            if (ferrisLead < 0) ferrisLead = k;
            sx->anims[k].ferrisLead = ferrisLead;
        }
    }
    const JValue *ul = jget(sh, "userLight");
    if (ul && ul->type == JV_OBJ) {
        sx->hasUserLight = 1;
        const JValue *lo = jarr(ul, "localOffset");
        if (lo && lo->count >= 3) {
            sx->userLightOffset[0] = (float)jat(lo, 0)->num;
            sx->userLightOffset[1] = (float)jat(lo, 1)->num;
            sx->userLightOffset[2] = (float)jat(lo, 2)->num;
        }
        const JValue *lr = jarr(ul, "rotation");
        if (lr && lr->count >= 3) {
            sx->userLightRot[0] = (float)jat(lr, 0)->num;
            sx->userLightRot[1] = (float)jat(lr, 1)->num;
            sx->userLightRot[2] = (float)jat(lr, 2)->num;
        }
    }
    /* W80 (MapDataRun): SH1X.mapData — the decomp map-overlay tables
     * (mapPoints / collisionTriggers / speedZones / mapEvents +
     * mapEventFuncs / charaSpawns + charaGroupIds) packed verbatim.
     * Static data — before the animsFresh snapshot is irrelevant to it. */
    sh1x_mapdata_parse(sx, sh);
    /* v38: the engine-fresh driver snapshot (the R-restart restore point)
     * + the session-tick clock zero — taken AFTER every parse-time live
     * state init (the dampedSwing demo seeds, the tv/rngWalk zero init). */
    sx->animsLastSessionT = 0.0;
    memcpy(sx->animsFresh, sx->anims,
           sizeof(Sh1xPropAnim) * (size_t)sx->nAnims);
}

typedef struct {
    int texCount, matCount, itemCount, vertCount, idxCount;
    TexInfo *tex;
    MaterialInfo *mat;
    DrawItem *item;
    float *verts;             /* 8 floats per vertex: x y z u v nx ny nz */
    uint32_t *idxs;
    uint8_t *texBlob;         /* concatenated RGBA8 texture data */
    size_t texBlobSize;
    SceneBounds bounds;
    char srcFile[512];
    Sh1x sh1x;                /* v24: WorldMap_Draw window data (may be empty) */
    /* FLEET-5 (W108-a): the merged-neighbour CHUNK TABLE — one row per
     * mapLink neighbour GLB actually MERGED at boot (the merge machinery
     * itself is unchanged: scene_merge still merges everything present,
     * the silent no-op contract for absent files intact). The per-frame
     * proximity gate (sh1x_chunkstream_gate, src/sh1_sh1x_ot.c) reads this
     * table — no alloc churn: the merge is boot-static, only the render
     * draw-mask toggles per frame.
     *   chunkX/chunkZ — the neighbour's own map cell: the room's
     *     SH1X.mapLink chunkX/Z + the extras' neighbour dx/dz (the
     *     absolute cell its geometry sits in — the engine's own
     *     placement law, chunkEdgeX = chunkX * Q8(CHUNK_SIZE),
     *     world/map.c:1371-1372; the ripper bakes the same absolute
     *     position into the GLB, MAP_CELL=10240 = Q8(CHUNK_SIZE 40.0),
     *     ipd2gltf.py:329 — the merge is an IDENTITY transform).
     *   firstItem/itemCount — the DrawItem range scene_merge appended
     *     (every item nbMerged=1, billboard anchors included — the gate
     *     skips anchors the same range way the draw collect skips
     *     masked-out items).
     * A declared neighbour with NO file merges nothing: no row, no gate,
     * no error (the W59/v27 contract). */
    int nbChunkCount;
    struct { int chunkX, chunkZ; int firstItem, itemCount; } nbChunk[8];
} Scene;

/* ---- GLB container --------------------------------------------------- */
typedef struct {
    uint8_t *fileData;        /* whole GLB (owned) */
    JValue *json;             /* parsed JSON chunk (owned) */
    const uint8_t *bin;       /* BIN chunk view into fileData */
    size_t binLen;
} Glb;

/* ==================================================================== */
/* W-PERF2 (the freeze root cause #1): THE PARSE-ONCE GLB CACHE.         */
/*                                                                        */
/* MEASURED (FOGPOC_PERFTRACE + FOGPOC_GLBTRACE, NURSE1@ERFBFC boot):     */
/* the SAME GLB is opened and its WHOLE JSON chunk re-parsed 4-6 times   */
/* per boot — LISA (59 MB) x5, HERO (167 MB) x4, BLISA (8 MB) x6, the    */
/* room x4 — 19 opens of 4 unique files, 1.47 s of pure RE-parsing on   */
/* one cutscene arm (the actor load, the ANM registration, the DMS      */
/* embed probe, the audio corpus scan and the audio-room parse each     */
/* own an independent glb_open).  THE ENGINE'S OWN LAW is one read per  */
/* file: Fs_QueueStartRead(fileIdx, dest) enqueues ONE async read into   */
/* the file's own buffer (fs_queue.c:78-81, Fs_QueueEnqueue) and every   */
/* consumer — the ANM registration (Fs_QueueStartReadAnm :102), the    */
/* DMS boot (map7_s01_2.c:236 Fs_QueueStartRead(FILE_ANIM_NURSE1_DMS,   */
/* FS_BUFFER_11)) — reads the SAME resident bytes; nothing re-reads a  */
/* file its buffer already holds.  THE PORT'S TWIN: the first glb_open  */
/* of a path reads + parses ONCE and the parse stays resident for the    */
/* process (the disc stays in the drive); every later glb_open of the    */
/* same path is a struct copy off the cache — the 19-open boot above     */
/* becomes 4 parses.  glb_close therefore frees NOTHING (the cache      */
/* owns the bytes; the close keeps its caller contract: the struct is   */
/* zeroed).  The parsed tree is IMMUTABLE after json_parse (sh1_json.c  */
/* has no public mutators), so sharing is safe; every consumer already */
/* copies what it keeps before glb_close (the W96 contract the scene    */
/* load's own "before glb_close frees the JSON" comment documents).     */
/* Failures are never cached (a re-open re-reads the file, exactly the  */
/* pre-cache behavior for absent/invalid paths — the DMS candidate      */
/* probe relies on the miss).                                            */
/* ==================================================================== */
typedef struct GlbCacheEnt {
    struct GlbCacheEnt *next;
    char *path;                 /* owned key — the caller's exact string */
    Glb g;                      /* the resident parse (owned by the cache) */
} GlbCacheEnt;
static GlbCacheEnt *s_glbCache = NULL;

static int glb_open(Glb *g, const char *path) {
    /* W-PERF2: the cache hit — the resident parse of an already-opened
     * path (the engine's own file-buffer law: the bytes are already in
     * the buffer; nobody re-reads). */
    for (GlbCacheEnt *e = s_glbCache; e; e = e->next) {
        if (!strcmp(e->path, path)) {
            sh1_perf_enter(SH1_PERF_GLB_OPEN);
            *g = e->g;
            sh1_perf_exit();   /* the hit still counts (it is not free) */
            return 1;
        }
    }
    sh1_perf_enter(SH1_PERF_GLB_OPEN);   /* W128-F: the JSON container parse */
    memset(g, 0, sizeof(*g));
    long len = 0;
    g->fileData = read_whole_file(path, &len);
    if (!g->fileData || (size_t)len < 20) goto fail;
    const uint8_t *d = g->fileData;
    if (memcmp(d, "glTF", 4) != 0) goto fail;      /* magic */
    uint32_t ver = d[4] | (d[5] << 8) | (d[6] << 16) | ((uint32_t)d[7] << 24);
    if (ver != 2) goto fail;                        /* glTF 2.0 */
    /* chunk 0 = JSON */
    uint32_t jlen = d[12] | (d[13] << 8) | (d[14] << 16) | ((uint32_t)d[15] << 24);
    /* v27.2 (audit C-D2): validate the JSON chunk fits the FILE before
     * parsing — a truncated/corrupt <room>.glb next to the active GLB
     * (the mapLink probe path) previously read out of bounds (ASAN
     * heap-buffer-overflow via json_parse). */
    if ((size_t)jlen == 0 || (size_t)jlen > (size_t)len - 20) goto fail;
    if (memcmp(d + 16, "JSON", 4) != 0) goto fail;
    g->json = json_parse((const char *)d + 20, jlen);
    if (!g->json) goto fail;
    size_t p = 20 + jlen;
    if (p & 3) p += 4 - (p & 3);                       /* chunk padding */
    if (p + 8 <= (size_t)len) {
        uint32_t blen = d[p] | (d[p+1] << 8) | (d[p+2] << 16) | ((uint32_t)d[p+3] << 24);
        if (!memcmp(d + p + 4, "BIN\0", 4)) {
            g->bin = d + p + 8;
            g->binLen = blen;
            if (p + 8 + (size_t)blen > (size_t)len) g->binLen = (size_t)len - p - 8;
        }
    }
    sh1_perf_exit();   /* W128-F: GLB_OPEN */
    /* W-PERF2: the resident entry — the process's own copy of the disc */
    {
        GlbCacheEnt *e = (GlbCacheEnt *)malloc(sizeof(*e));
        if (e) {
            e->path = strdup(path);
            if (e->path) {
                e->g = *g;               /* the cache owns fileData + json */
                e->next = s_glbCache;
                s_glbCache = e;
            } else {
                free(e);
            }
        }
        /* an allocation failure degrades to the pre-cache law: the parse
         * stays this caller's own (its glb_close frees it) — correctness
         * never depends on the cache */
    }
    return 1;
fail:
    /* v27.2 (C-D3): self-clean — early failures free what they allocated
     * (the mapLink neighbor probe used to LEAK fileData on
     * present-but-invalid files). */
    jfree(g->json);
    free(g->fileData);
    memset(g, 0, sizeof(*g));
    sh1_perf_exit();   /* W128-F: GLB_OPEN (the fail path) */
    return 0;
}
static void glb_close(Glb *g) {
    /* W-PERF2 (the parse-once cache): the resident parse is the CACHE's
     * own — a close detaches the caller's view, it never frees (the
     * engine's own buffer law: the file's buffer stays loaded; the next
     * read of the same file is the buffer, not the disc).  An uncached
     * parse (the allocation-failure degradation, or a caller holding a
     * pre-cache-era Glb) is impossible by construction: every success
     * path either entered the cache or was never cached only when the
     * ENTRY allocation failed — and that failure left the parse owned by
     * the FIRST caller, whose glb_close frees it exactly as before.  The
     * distinction is carried by the fileData pointer: a cached parse is
     * reachable from s_glbCache. */
    int cached = 0;
    for (GlbCacheEnt *e = s_glbCache; e; e = e->next)
        if (e->g.fileData == g->fileData && g->fileData) { cached = 1; break; }
    if (!cached) {
        jfree(g->json);
        free(g->fileData);
    }
    memset(g, 0, sizeof(*g));
}

/* ---- accessor decoding ------------------------------------------------ */
#define GL_FLOAT 5126
#define GL_UNSIGNED_INT 5125
#define GL_UNSIGNED_SHORT 5123
#define GL_UNSIGNED_BYTE 5121   /* W97: the spec's JOINTS_0 VEC4/UBYTE */

typedef struct {
    const uint8_t *ptr;
    int compType, comps, count;
    int byteStride;             /* 0 = tightly packed */
} AccView;

static int glb_accessor(Glb *g, int accIdx, AccView *out) {
    const JValue *acc = jat(jarr(g->json, "accessors"), accIdx);
    if (!acc) return 0;
    int bvIdx = jint(acc, "bufferView", -1);
    const JValue *bvs = jarr(g->json, "bufferViews");
    const JValue *bv = jat(bvs, bvIdx);
    if (!bv) return 0;
    int bufIdx = jint(bv, "buffer", -1);
    if (bufIdx != 0) return 0;                          /* GLB: buffer 0 = BIN */
    /* V42 D-5 (PR #64, gate EXTENDED): negative JSON integers cast to
     * size_t WRAP to huge values and the sums below can overflow past
     * the bound (a crafted accessor byteOffset -1200000 read 1.2 MB
     * before the BIN — SEGV, ASan-proven). Reject the negatives at the
     * source. The gate re-review found the IDENTICAL wrap hole in the
     * image-decode path (still SEGV on the PR's own build) — the same
     * guards land there too. */
    int bvOffI = jint(bv, "byteOffset", 0);
    int bvLenI = jint(bv, "byteLength", 0);
    int strideI = jint(bv, "byteStride", 0);
    if (bvOffI < 0 || bvLenI < 0 || strideI < 0) return 0;
    size_t bvOff = (size_t)bvOffI;
    size_t bvLen = (size_t)bvLenI;
    if (bvOff + bvLen > g->binLen) return 0;
    out->ptr = g->bin + bvOff;
    out->compType = jint(acc, "componentType", 0);
    const char *ty = jstr(acc, "type", "");
    out->comps = !strcmp(ty, "SCALAR") ? 1 : !strcmp(ty, "VEC2") ? 2 :
                 !strcmp(ty, "VEC3") ? 3 : !strcmp(ty, "VEC4") ? 4 :
                 !strcmp(ty, "MAT4") ? 16 : 0;
    /* W94-F2: MAT4 (16 comps, 64 B/element) - the skinning path's
     * inverseBindMatrices accessor (glTF 2.0 spec 5.24.2; previously
     * rejected with comps 0). Every existing consumer gates on
     * comps==3/2/1, so only the new skin reader sees the change; the
     * byteSize/stride/bound logic below is comps-generic already. */
    out->count = jint(acc, "count", 0);
    int accOffI = jint(acc, "byteOffset", 0);
    int stride = strideI;
    if (accOffI < 0 || out->count < 0) return 0;        /* V42 D-5 */
    size_t accOff = (size_t)accOffI;
    int compSize = out->compType == GL_FLOAT ? 4 : out->compType == GL_UNSIGNED_SHORT ? 2 :
                   out->compType == GL_UNSIGNED_INT ? 4 : out->compType == GL_UNSIGNED_BYTE ? 1 : 0;
    if (!out->comps || !compSize) return 0;
    out->byteStride = stride ? stride : out->comps * compSize;
    out->ptr += accOff;
    /* V45 audit (B-2): the glTF 2.0 spec bound (§5.24.2 + the official
     * validator rule) — an accessor fits iff
     *   byteOffset + (count - 1) * byteStride + components*componentSize
     * fits the bufferView/buffer ("the offset of the element at index i is
     * byteOffset + i * byteStride" — only the LAST element's DATA, not a
     * full final stride, must fit). The old count*byteStride form was
     * over-strict by (stride - elementSize) bytes for every INTERLEAVED
     * accessor (byteStride > elementSize): a conformant
     * VEC3-float/count-105/byteStride-16 accessor whose last element ends
     * exactly at the buffer end (1676 = 104*16+12 bytes) was rejected ->
     * the primitive was silently skipped -> the mesh dropped. Tightly
     * packed accessors (byteStride 0 -> elementSize) are UNCHANGED:
     * (count-1)*elem + elem == count*elem, so every shipped GLB
     * (all byteStride 0, re-verified) parses identically. count==0 spans
     * zero bytes. The V42 D-5 negative guards above are untouched.       */
    {
        size_t accSpan = out->count > 0
            ? (size_t)(out->count - 1) * (size_t)out->byteStride +
              (size_t)out->comps * (size_t)compSize
            : 0;
        if (bvOff + accOff + accSpan > g->binLen) return 0;
    }
    return 1;
}
static double acc_get(const AccView *a, int i, int comp) {
    const uint8_t *p = a->ptr + (size_t)i * (size_t)a->byteStride + (size_t)comp *
                       (size_t)(a->compType == GL_FLOAT ? 4 : a->compType == GL_UNSIGNED_SHORT ? 2 :
                        a->compType == GL_UNSIGNED_BYTE ? 1 : 4);
    if (a->compType == GL_FLOAT) {
        float f;
        memcpy(&f, p, 4);
        return (double)f;
    }
    if (a->compType == GL_UNSIGNED_SHORT) {
        uint16_t v;
        memcpy(&v, p, 2);
        return (double)v;
    }
    if (a->compType == GL_UNSIGNED_BYTE) {   /* W97 */
        return (double)*p;
    }
    if (a->compType == GL_UNSIGNED_INT) {
        uint32_t v;
        memcpy(&v, p, 4);
        return (double)v;
    }
    return 0;
}

/* ---- node transform composition --------------------------------------- */
static mat4 node_matrix(const JValue *node) {
    const JValue *mx = jarr(node, "matrix");
    if (mx && jcount(mx) >= 16) {
        /* W176: strict elements — the W72 cameras law extended here.
         * The raw jat reads had NO element check at all (worse than the
         * shared jvec3, which at least checks the count): a hand-edited
         * ["x",..]/[null,..] matrix coerced to {0,...} and [1e999,..]
         * put inf into the transforms. glTF nodes carry finite numbers;
         * a malformed matrix is SKIPPED (the TRS form + the defaults
         * take over), never coerced. */
        int okm = 1;
        for (int i = 0; i < 16 && okm; i++)
            if (jat(mx, i)->type != JV_NUM || !isfinite(jat(mx, i)->num))
                okm = 0;
        if (okm) {
            mat4 r;
            for (int i = 0; i < 16; i++) r.m[i] = (float)jat(mx, i)->num;
            return r;                                   /* glTF column-major */
        }
    }
    /* TRS */
    float t[3] = {0, 0, 0}, s[3] = {1, 1, 1}, q[4] = {0, 0, 0, 1};
    /* W176: the same strict element law for the TRS fields (the W72
     * cameras precedent — the shared jvec3 only checks the count and
     * coerces non-numeric elements to 0/1): non-JV_NUM / non-finite
     * elements skip the field, the glTF defaults above stand. */
    const JValue *tv = jarr(node, "translation");
    if (tv && jcount(tv) >= 3) {
        int ok = 1;
        for (int i = 0; i < 3 && ok; i++)
            if (jat(tv, i)->type != JV_NUM || !isfinite(jat(tv, i)->num)) ok = 0;
        if (ok) { t[0] = (float)jat(tv, 0)->num;
                  t[1] = (float)jat(tv, 1)->num;
                  t[2] = (float)jat(tv, 2)->num; }
    }
    const JValue *sv = jarr(node, "scale");
    if (sv && jcount(sv) >= 3) {
        int ok = 1;
        for (int i = 0; i < 3 && ok; i++)
            if (jat(sv, i)->type != JV_NUM || !isfinite(jat(sv, i)->num)) ok = 0;
        if (ok) { s[0] = (float)jat(sv, 0)->num;
                  s[1] = (float)jat(sv, 1)->num;
                  s[2] = (float)jat(sv, 2)->num; }
    }
    const JValue *qr = jarr(node, "rotation");
    if (qr && jcount(qr) >= 4) {
        int ok = 1;
        for (int i = 0; i < 4 && ok; i++)
            if (jat(qr, i)->type != JV_NUM || !isfinite(jat(qr, i)->num)) ok = 0;
        if (ok) { q[0] = (float)jat(qr, 0)->num;
                  q[1] = (float)jat(qr, 1)->num;
                  q[2] = (float)jat(qr, 2)->num;
                  q[3] = (float)jat(qr, 3)->num; }
    }
    /* quat -> 3x3 */
    float x = q[0], y = q[1], z = q[2], w = q[3];
    mat4 r; memset(&r, 0, sizeof(r));
    r.m[0]  = (1 - 2 * (y * y + z * z)) * s[0];
    r.m[1]  = 2 * (x * y + w * z) * s[0];
    r.m[2]  = 2 * (x * z - w * y) * s[0];
    r.m[4]  = 2 * (x * y - w * z) * s[1];
    r.m[5]  = (1 - 2 * (x * x + z * z)) * s[1];
    r.m[6]  = 2 * (y * z + w * x) * s[1];
    r.m[8]  = 2 * (x * z + w * y) * s[2];
    r.m[9]  = 2 * (y * z - w * x) * s[2];
    r.m[10] = (1 - 2 * (x * x + y * y)) * s[2];
    r.m[12] = t[0]; r.m[13] = t[1]; r.m[14] = t[2];
    r.m[15] = 1.0f;
    return r;
}

/* growable buffers for scene assembly */
typedef struct {
    float *v;    size_t n, cap;        /* verts, 8 floats each: xyz uv nxyz */
    uint32_t *i; size_t in, icap;      /* indices */
    DrawItem *it; size_t itn, itcap;
    int failed;   /* W189-M (the W176 OOM law): set by the first push whose
                   * grow realloc refused; every later push no-ops and
                   * scene_load_glb_q refuses the load cleanly — the old
                   * unchecked form wrote through the NULL realloc result
                   * (and LOST the old block: the assignment overwrote the
                   * only live pointer before the NULL-deref). */
} SceneBuild;

static void sb_push_vert(SceneBuild *b, float x, float y, float z,
                         float u, float v, float nx, float ny, float nz) {
    if (b->failed) return;
    if (b->n + 8 > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 4096 * 8;
        float *nv = (float *)realloc(b->v, ncap * sizeof(float));
        if (!nv) { b->failed = 1; return; }   /* W189-M: the W176 OOM law */
        b->v = nv; b->cap = ncap;
    }
    b->v[b->n++] = x; b->v[b->n++] = y; b->v[b->n++] = z;
    b->v[b->n++] = u; b->v[b->n++] = v;
    b->v[b->n++] = nx; b->v[b->n++] = ny; b->v[b->n++] = nz;
}
static void sb_push_idx(SceneBuild *b, uint32_t idx) {
    if (b->failed) return;
    if (b->in >= b->icap) {
        size_t ncap = b->icap ? b->icap * 2 : 8192;
        uint32_t *ni = (uint32_t *)realloc(b->i, ncap * sizeof(uint32_t));
        if (!ni) { b->failed = 1; return; }   /* W189-M: the W176 OOM law */
        b->i = ni; b->icap = ncap;
    }
    b->i[b->in++] = idx;
}
static void sb_push_item(SceneBuild *b, DrawItem it) {
    if (b->failed) return;
    if (b->itn >= b->itcap) {
        size_t ncap = b->itcap ? b->itcap * 2 : 128;
        DrawItem *nit = (DrawItem *)realloc(b->it, ncap * sizeof(DrawItem));
        if (!nit) { b->failed = 1; return; }  /* W189-M: the W176 OOM law */
        b->it = nit; b->itcap = ncap;
    }
    b->it[b->itn++] = it;
}

