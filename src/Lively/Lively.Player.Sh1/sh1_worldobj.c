/* ==================================================================== */
/* W115 (Content_Agent_r44_WorldObjects) — THE WORLDOBJ RUNTIME:        */
/* the ADOO DOOR + the collision-trigger/map-event/speed-zone            */
/* consumption.                                                          */
/* ==================================================================== */
/* This component is #included from the tail of sh1_mapdata.c (the      */
/* unity-TU position: after every component it reads — sh1_dms.c's      */
/* dms_character_transform_get + g_cutPlayer, sh1_scene.c's Sh1xMapData  */
/* and kSineTable/sh_sin_q12/sh_cos_q12, sh1_lens_flare.c's fx_div_fast */
/* and fx_q12_angle, sh1_render.c's sh1x_rot_matrix_zxy_neg,             */
/* sh1_anm.c's g_anmInsts — and before sh1_vcam.c/sh1_main.c). The ONE  */
/* frame entry is sh1_worldobj_frame_tick(Scene*) — the call line in      */
/* sh1x_anims_draw_apply (sh1_render.c, right after the propAnim apply  */
/* loop, where the FOGPOC_DOORHACK TEMP EXP sits — the reported one-line */
/* wiring; see the W115 report).                                        */
/*                                                                      */
/*  (a) THE WorldObject_Door CONSUMPTION — the owner's ADOO gap. ADOO   */
/*      in NURSE2 is NOT a chara: it drives g_WorldObject_Door           */
/*      (map7_s01_2.c:559). The door law, all decomp-verbatim:          */
/*        boot:  WorldObject_Init(&g_WorldObject_Door, "DOOR_HID",      */
/*                182.5247f, 0.0f, -106.064f, 0,0,0)  (map7_s01_2.c:    */
/*                2155) — the room GLB's own static DOOR_HID rows (the   */
/*                ripper's catalog; ER04FD carries it with chunkGate     */
/*                4,-3).                                                */
/*        arm:  D_800E1671 = 0 at case 0 (map7_s01_2.c:419), = 1 at     */
/*              case 6 (:458) — the step that runs when the case-5       */
/*              Event_CutsceneTimerAdvance(60 -> 76) completes, i.e.     */
/*              the drive arms at timer >= Q12(76.0). The MAP7_S02       */
/*              twin driver is the same law under its own flag           */
/*              D_800E9ECD (map7_s02_2.c:594/:692-695) — both drivers    */
/*              load NURSE2.DMS (the only roster with an ADOO entry).   */
/*        drive: the driver tail (map7_s01_2.c:555-560):                 */
/*              if (D_800E1671 != 0) Dms_CharacterTransformGet(          */
/*                  &g_WorldObject_Door.position,                        */
/*                  &g_WorldObject_Door.rotation, "ADOOR",              */
/*                  g_Cutscene_Timer, FS_BUFFER_11)                     */
/*              — dms.c:54-93 (the 4-char name match; the ADOOR entry    */
/*              of NURSE2: 26 kfs, holds [0,75]->kf0 closed and          */
/*              [100,152]->kf25 closed, the swing 76..100 = 7.6..10.0 s, */
/*              peak rotY ~55.9 deg at kf12).                            */
/*        draw: WorldObjects_Add (draw.c:463-538: posX/Y/Z = Q12_TO_Q8,   */
/*              rotX/Z = Q12_TO_Q10, rotY RAW Q12) + WorldObjects_Draw   */
/*              (draw.c:557-579: Q10_TO_Q12 on x/z, rotY raw,            */
/*              Math_RotMatrixZxyNeg, the Q8 translation) — the matrix    */
/*              law sh1x_anim_apply already mirrors; this port reuses    */
/*              it (the S*M*S glTF flip + the Q8/Q10 grids).             */
/*                                                                      */
/*  (b) THE COLLISION-TRIGGER + MAP-EVENT + SPEED-ZONE CONSUMPTION —     */
/*      the owner's list, engine-verbatim:                              */
/*        triggers: Collision_NearbyTriggersGet (collision.c:44-81,     */
/*              the ±16 m AABB_BUFFER collect — already ported at        */
/*              sh1_mapdata.c:550-568) + the trigger-flags state         */
/*              machine: the Map base (collision.c:20), the location     */
/*              rects (Collision_TriggerFlagsLocationUpdate,             */
/*              world/draw.c:39-66 — THR 191.6..198.8 x -96..-90.3,      */
/*              SPR/SPU -100..-94.5 x -70.3..-62, both -> (f &           */
/*              ~Objects)|Block), the per-frame restore                  */
/*              (Collision_TriggerFlagsUpdate draw.c:68-70). The map's    */
/*              own per-chunk bits (map2_s00.c:2408-2410                 */
/*              Clear(All)+Set(flags)) are savegame-gated — a render     */
/*              engine with a fresh session carries the Map bit only      */
/*              (documented; the gate needs the controller).            */
/*        events: Event_Update (events_main.c:15-212) — the walk to the   */
/*              EndOfArray terminator, the requiredFlag/completeFlag      */
/*              gates (fresh: none set), Tick fires immediately,         */
/*              Button activation needs the pad (skipped, documented),   */
/*              the four touch shapes VERBATIM (TouchAabb :125-140,       */
/*              TouchFacing :215-262 incl. the cached 1/8 m anchor,      */
/*              TouchObbFacing :267-345, TouchObb :349-395), the         */
/*              Exclusive hold, the Item registration, the fire = the    */
/*              event's sysState + eventParam (the EventCallback func    */
/*              game_sys_states.c:806-813). Logged EDGE-TRIGGERED on     */
/*              the walk verdict change (the engine's g_MapEventData     */
/*              hold). The subject: the engine's PLAYER_CHARA()           */
/*              stand-in — the staged player instance's live TRS (the     */
/*              DMS HERO track during a cutscene, the charaSpawns/       */
/*              --chara-pos pose otherwise; no instance = the walk       */
/*              idles, the documented no-player case).                   */
/*        zones: Map_SpeedZoneTypeGet (draw.c:146-175 — already ported    */
/*              sh1_mapdata.c:576-589) + GET_MOVE_SPEED                 */
/*              (player_control.c:4603-4605 — sh1_mapdata.c:591-593):    */
/*              the zone verdict at the subject + the run cap, logged    */
/*              on the verdict change. The zone's own consumer is the    */
/*              player controller (the walk speed) — the render engine   */
/*              reads + logs the law only (REPORTED, not a PoC defect).  */
/* ==================================================================== */

/* ---- the engine's fixed-point helpers (all visible earlier in the    */
/* unity TU: kSineTable/sh_sin_q12/sh_cos_q12 (sh1_scene.c),             */
/* fx_div_fast/fx_q12_angle (sh1_lens_flare.c),                          */
/* r2_ratan2 (sh1_playback_selfview.c),                                  */
/* sh1x_rot_matrix_zxy_neg (sh1_render.c)) ---------------------------- */

/* SQUARE (arithmetic.h:9-11) — the RAW square, no shift: the engine's
 * TouchFacing compare is raw Q24 on both sides (events_main.c:246:
 * (SQUARE(deltaX) + SQUARE(deltaZ)) > SQUARE(Q12(0.8f)), SQUARE(x)=x*x).
 * The old Q12_MULT form floored each square >>12 — a different
 * lattice that flips the verdict at the 0.8 m boundary (e.g. dx=3276,
 * dz=1: the engine rejects 10732177 > 10732176, the floored form passed
 * 2620 > 2620 false). |operands| <= 3276 (the 0.8 m abs gates above):
 * 3276^2 = 10,732,176, the sum <= 21.5M — the int32 raw multiply is
 * the MIPS mult exact. (The old WOBJ_Q12_MULT helper is gone: SQUARE
 * was its only user.) */
#define WOBJ_SQUARE(x) ((int32_t)(x) * (int32_t)(x))
/* ABS (abs.h:12) */
#define WOBJ_ABS(x) (((x) >= 0) ? (x) : (-(x)))

/* the walk/fire state (module statics)                                  */
static int64_t wobj_frame_no = 0;   /* the TouchFacing anchor's tick    */
static int     wobj_evt_last = -2;  /* -2 = never walked yet             */
static int     wobj_evt_item_last = -2;
static int     wobj_zone_last = -1;
static int     wobj_subject_logged = 0;

/* ==================================================================== */
/* (a) THE WorldObject_Door — the ADOO consumption                       */
/* ==================================================================== */

/* the D_800E1671 arm law: the case-6 step (map7_s01_2.c:458, the       */
/* completion of the case-5 60->76 advance) — the drive arms at          */
/* timer >= Q12(76.0) (311296). The MAP7_S02 twin (D_800E9ECD,            */
/* map7_s02_2.c:594) arms at the same boundary.                          */
#define WOBJ_DOOR_ARM_Q12 ((int32_t)(76.0f * 4096.0f))

/* the door rows of the room's propAnim catalog: the static driver's      */
/* DOOR_HID entries (the ripper's WorldObject catalog — ER04FD carries   */
/* the map7_s01 row with the verbatim WorldObject_Init pose + chunkGate   */
/* 4,-3). Returns the anims[] index, -1 = none.                          */
static int wobj_door_anim_row(const Sh1x *sx) {
    for (int k = 0; k < sx->nAnims; k++)
        if (sx->anims[k].driver == 23 &&        /* "static" */
            !strncmp(sx->anims[k].object, "DOOR_HID", 8))
            return k;
    return -1;
}

/* The door write: the ADOOR sample -> the item's model matrix. The       */
/* engine feeds the WorldObject pose through WorldObjects_Add            */
/* (draw.c:477-486: posX/Y/Z = pos >> 4 (Q8), rotX/Z = rot >> 2 (Q10),   */
/* rotY RAW Q12) and WorldObjects_Draw (:557-579: Q10_TO_Q12 (<<2) on    */
/* x/z + the Q8 translation meters) — the same law sh1x_anim_apply       */
/* carries (the S*M*S glTF frame flip: entry (r,c) negated iff exactly   */
/* one of r,c in {1,2}).                                                 */
static void wobj_door_item_write(DrawItem *it,
                                 const int32_t posQ12[3],
                                 const int32_t rotQ12[3]) {
    int rq[3];
    rq[0] = rotQ12[0]; rq[1] = rotQ12[1]; rq[2] = rotQ12[2];
    /* draw.c:479-481 rotX/rotZ -> Q12_TO_Q10 (>>2); draw.c:570-571 the   */
    /* Q10_TO_Q12 (<<2) round-trip (the 0.3515625 deg grid); rotY        */
    /* raw (:480, drawn unchanged :572)                                   */
    rq[0] = (rq[0] >> 2) * 4;
    rq[2] = (rq[2] >> 2) * 4;
    int m9[9];
    sh1x_rot_matrix_zxy_neg(rq, m9);
    mat4 M;
    memset(&M, 0, sizeof(M));
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++) {
            float sgn = ((r == 1 || r == 2) ^ (c == 1 || c == 2)) ? -1.0f : 1.0f;
            M.m[c * 4 + r] = sgn * (float)m9[r * 3 + c] / 4096.0f;
        }
    M.m[15] = 1.0f;
    /* draw.c:475-477 posX = Q12_TO_Q8(pos->vx) = q12>>4; the coord       */
    /* matrix t[] feeds the Q8 counts unchanged (:561-563) — meters =    */
    /* (q12>>4)/256. glTF y/z negated (the standing axis map).           */
    M.m[12] = (float)(posQ12[0] >> 4) * 16.0f / 4096.0f;
    M.m[13] = -(float)(posQ12[1] >> 4) * 16.0f / 4096.0f;
    M.m[14] = -(float)(posQ12[2] >> 4) * 16.0f / 4096.0f;
    it->model = M;
}

/* the arm edge log (once per arm; the engine's case-6 step)             */
static int wobj_door_armed = 0;

static void sh1_worldobj_door_tick(Scene *sc) {
    if (!sc) return;
    const Sh1Dms *d = &g_cutPlayer.dms;
    if (!d->buf) return;                 /* no cutscene armed            */
    /* the map7 drivers' call (map7_s01_2.c:559):                         */
    /* Dms_CharacterTransformGet(.., "ADOOR", g_Cutscene_Timer, ...) —   */
    /* dms.c:54-93 resolves the name by the 4-char strncmp; the PoC port */
    /* is dms_character_transform_get (sh1_dms.c:652-660). NURSE2 is the  */
    /* only roster with an ADOO entry (the corpus scan), so this is the  */
    /* whole domain of the law.                                           */
    int32_t pos[3], rot[3];
    if (!dms_character_transform_get(pos, rot, "ADOOR",
                                     g_cutPlayer.timerQ12, d))
        return;
    /* the D_800E1671 gate (map7_s01_2.c:557 `if (D_800E1671 != 0)`,     */
    /* armed :458 at the 60->76 completion): pre-arm the DOOR stays at   */
    /* its WorldObject_Init pose — the static row the propAnim apply     */
    /* already wrote (the ADOOR kf0 == that pose anyway: the hold        */
    /* [0,75] -> kf0).                                                    */
    if (g_cutPlayer.timerQ12 < WOBJ_DOOR_ARM_Q12) {
        if (wobj_door_armed) wobj_door_armed = 0;   /* scrub-safe */
        return;
    }
    if (!wobj_door_armed) {
        wobj_door_armed = 1;
        printf("[worldobj] door: ADOOR drive armed at t=%.2f "
               "(D_800E1671 = 1, map7_s01_2.c:458; rotY %.2f deg)\n",
               (double)g_cutPlayer.timerQ12 / 4096.0,
               (double)rot[1] * 360.0 / 4096.0);
    }
    /* the draw: WorldObjects_Add(&g_WorldObject_Door.object, ...) at     */
    /* the chunk (4,-3) case (map7_s01_2.c:2441-2443) — every item        */
    /* bound to the door's static row takes the live pose. The name       */
    /* fallback covers the pre-catalog GLBs (the TEMP EXP's own match     */
    /* law: strncmp(name, "DOOR_HID", 8) — covers 'DOOR_HID_m0').        */
    const Sh1x *sx = &sc->sh1x;
    int row = wobj_door_anim_row(sx);
    for (int i = 0; i < sc->itemCount; i++) {
        DrawItem *it = &sc->item[i];
        if (row >= 0 ? (it->animIdx == row)
                     : !strncmp(it->name, "DOOR_HID", 8))
            wobj_door_item_write(it, pos, rot);
    }
}

/* ==================================================================== */
/* (b) THE COLLISION-TRIGGER + MAP-EVENT + SPEED-ZONE CONSUMPTION         */
/* ==================================================================== */

/* the trigger-flags state machine (draw.c:31 g_CollisionTriggerFlags;   */
/* the Map base collision.c:20; the location law draw.c:39-66)           */
typedef enum {
    WOBJ_CTF_MAP     = 1 << 0,   /* CollisionTriggerFlag_Map     */
    WOBJ_CTF_OBJECTS = 1 << 1,   /* CollisionTriggerFlag_Objects */
    WOBJ_CTF_BLOCK   = 1 << 2   /* CollisionTriggerFlag_Block   */
} WObjCtf;

static unsigned wobj_ctf = WOBJ_CTF_MAP;
static int wobj_ctf_logged = 0;

/* Collision_TriggerFlagsLocationUpdate (world/draw.c:39-66, 0x8003BD48) */
/* — VERBATIM: the two hardcoded rects swap the Objects bit for Block.   */
static unsigned wobj_ctf_location_update(unsigned flags, int posX,
                                          int posZ,        /* q19_12 */
                                          const char *mapType) {
    if (!strcmp(mapType, "THR")) {
        if (posX >= sh1x_q12f(191.6) && posX <= sh1x_q12f(198.8) &&
            posZ >= sh1x_q12f(-96.0) && posZ <= sh1x_q12f(-90.3))
            flags = (flags & ~WOBJ_CTF_OBJECTS) | WOBJ_CTF_BLOCK;
    } else if (!strcmp(mapType, "SPR") || !strcmp(mapType, "SPU")) {
        if (posX >= sh1x_q12f(-100.0) && posX <= sh1x_q12f(-94.5) &&
            posZ >= sh1x_q12f(-70.3) && posZ <= sh1x_q12f(-62.0))
            flags = (flags & ~WOBJ_CTF_OBJECTS) | WOBJ_CTF_BLOCK;
    }
    return flags;
}

/* Event_CollideFacingCheck (events_main.c:215-262, 0x800378D4) —       */
/* VERBATIM: the cached 1/8 m heading anchor + the 0.8 m circle + the    */
/* 30 deg facing window. The anchor statics D_800A9A20/24/28 refresh     */
/* when the tick advances (:226-232); the PoC's frame counter stands     */
/* for g_TickCount.                                                     */
static int wobj_collide_facing(const Sh1xMapPoint *pt, int32_t posX,
                               int32_t posZ, int32_t rotYQ12) {
    static int32_t anchorX = 0, anchorZ = 0;
    static int64_t lastTick = -1;
    if (wobj_frame_no != lastTick) {
        lastTick = wobj_frame_no;
        anchorX = posX - fx_div_fast(sh_sin_q12(rotYQ12), 8);
        anchorZ = posZ - fx_div_fast(sh_cos_q12(rotYQ12), 8);
    }
    int32_t deltaX = pt->x - anchorX;
    if (WOBJ_ABS(deltaX) > sh1x_q12f(0.8f)) return 0;
    int32_t deltaZ = pt->z - anchorZ;
    if (WOBJ_ABS(deltaZ) > sh1x_q12f(0.8f)) return 0;
    if (WOBJ_SQUARE(deltaX) + WOBJ_SQUARE(deltaZ) >
        WOBJ_SQUARE(sh1x_q12f(0.8f)))
        return 0;
    int32_t deltaRotY = rotYQ12 - r2_ratan2(deltaX, deltaZ);
    if (deltaRotY >= fx_q12_angle(180.0f))      /* Q12_ANGLE(180) = 2048 */
        deltaRotY -= fx_q12_angle(360.0f);
    if (WOBJ_ABS(deltaRotY) > fx_q12_angle(30.0f)) return 0;
    return 1;
}

/* Event_CollideObbCheck (events_main.c:349-395, 0x80037C5C) — VERBATIM */
static int wobj_collide_obb(const Sh1xMapPoint *pt, int32_t posX,
                            int32_t posZ) {
    int tp0 = (int)(signed char)((pt->packed4 >> 16) & 0xFF);
    int tp1 = (int)((pt->packed4 >> 24) & 0xFF);
    int shift8Field_7 = tp1 << 8;
    int32_t deltaX = posX - pt->x;
    if ((tp1 << 9) < WOBJ_ABS(deltaX)) return 0;
    int32_t deltaZ = posZ - pt->z;
    if ((shift8Field_7 * 2) < WOBJ_ABS(deltaZ)) return 0;
    /* the engine's own odd conversion: angle = -(tp0 << 20) >> 16       */
    int32_t angle = -(tp0 << 20) >> 16;
    int sinAngle = sh_sin_q12(angle);
    /* W119 (the shift-law audit): the engine SUMS the two raw 32-bit
     * products and shifts the SUM once (events_main.c:377-384:
     * temp    = FP_FROM((-deltaX * sinAngle) + (deltaZ * Math_Cos(angle)), Q12_SHIFT);
     * temp_v0 = FP_FROM((deltaX * cosAngle) + (deltaZ * Math_Sin(angle)), Q12_SHIFT)
     * — FP_FROM(x,12) = x >> 12, fixed_point.h:39-40). The old port
     * shifted EACH product >>12 then summed — a different lattice
     * (floor-of-parts vs floor-of-sum) that flips verdicts exactly on
     * the Q12(4)/shift8 boundaries. temp is u32 in the engine (:356
     * 'u32 temp') — the >>12 of a NEGATIVE sum wraps huge and the
     * compare rejects (the 'behind the plane' class); the signed int
     * let negatives pass. |dx|,|dz| <= tp1<<9 <= 130560 and the trig
     * terms <= 4096: each product <= 534,773,760, the sum <= ~1.07B —
     * the raw int32 multiply is the MIPS mult exact (no int64 needed). */
    int sumT = (-deltaX) * sinAngle + deltaZ * sh_cos_q12(angle);
    unsigned temp = (unsigned)(sumT >> 12);
    if (temp > 0x4000u) return 0;          /* Q12(4.0f) = 16384, u32 compare */
    int cosAngle = sh_cos_q12(angle);
    int temp_v0 = (deltaX * cosAngle + deltaZ * sinAngle) >> 12;
    if (shift8Field_7 < WOBJ_ABS(temp_v0)) return 0;
    return 1;
}

/* Event_CollideObbFacingCheck (events_main.c:267-345, 0x80037A4C) —    */
/* VERBATIM (the decompiled control flow, condition-for-condition).      */
static int wobj_collide_obb_facing(const Sh1xMapPoint *pt, int32_t posX,
                                   int32_t posZ, int32_t rotYQ12) {
    int tp0 = (int)(signed char)((pt->packed4 >> 16) & 0xFF);
    int tp1 = (int)((pt->packed4 >> 24) & 0xFF);
    /* Q12_ANGLE_FROM_Q8(tp0) = tp0 << 4 (fixed_point.h)                  */
    int halfSinRotY = fx_div_fast(sh_sin_q12(rotYQ12), 2);
    /* W119 (the P1 extent audit): the engine's product is RAW 32-bit
     * (events_main.c:283: scaledCosRotY = -Math_Cos(...) * tp1 — NO
     * Q12_MULT/shift; compare :222 where the decomp writes Q12_MULT
     * explicitly when it means it). The Q16 product is reduced ONCE by
     * DIV_FAST(x,16) = >>4 at the temp_a0 site (:285/:307) -> Q12
     * meters. The OLD port pre-shifted >>12 here as well: the extents
     * came out ~4096x too small (temp_a0 ~ 2 instead of ~2048 for
     * tp1=8/cos=4096) and the whole TouchObbFacing walk rejected
     * everything outside a ~0.5mm window — the trigger class was
     * dead. |cos*tp1| <= 4096*255 = 1,044,480 — fits int32 raw. */
    int scaledCosRotY = -(int)(sh_cos_q12(tp0 << 4) * tp1);
    int clamped = halfSinRotY > 0 ? halfSinRotY : 0;   /* MAX(h, 0) */
    int32_t deltaX = pt->x - posX;
    int temp_a0 = fx_div_fast(scaledCosRotY, 16);
    int32_t temp_s2 = deltaX - temp_a0;
    int32_t temp_s4 = deltaX + temp_a0;
    int cond;
    if (temp_s4 >= temp_s2)
        cond = clamped < temp_s2;
    else
        cond = clamped < temp_s4;
    if (cond) return 0;
    int mn = halfSinRotY < 0 ? halfSinRotY : 0;        /* MIN(h, 0)  */
    int mx = temp_s2 > temp_s4 ? temp_s2 : temp_s4;   /* MAX(s2,s4) */
    if (!(mn <= mx)) return 0;
    int halfCosRotY = fx_div_fast(sh_cos_q12(rotYQ12), 2);
    /* W119: the same raw-product law (events_main.c:308-309:
     * scaledSinPlayerRotY = Math_Sin(...) * tp1 — raw; DIV_FAST(x,16)
     * at :313). */
    int scaledSinRotY = (int)(sh_sin_q12(tp0 << 4) * tp1);
    int clamped2 = halfCosRotY > 0 ? halfCosRotY : 0;  /* MAX(c, 0)  */
    int temp_a0z = fx_div_fast(scaledSinRotY, 16);
    int32_t deltaZ = pt->z - posZ;
    int32_t temp_v1 = deltaZ - temp_a0z;
    int32_t temp_a2 = deltaZ + temp_a0z;
    if (temp_a2 >= temp_v1)
        cond = clamped2 < temp_v1;
    else
        cond = clamped2 < temp_a2;
    if (cond) return 0;
    int mn2 = halfCosRotY < 0 ? halfCosRotY : 0;
    int mx2 = temp_v1 > temp_a2 ? temp_v1 : temp_a2;
    if (!(mn2 <= mx2)) return 0;
    if (((temp_s2 * halfCosRotY) - (halfSinRotY * temp_v1)) > 0)
        return 0;
    if (((temp_s4 * halfCosRotY) - (halfSinRotY * temp_a2)) < 0)
        return 0;
    if (((-temp_s2 * (temp_a2 - temp_v1)) +
         ((temp_s4 - temp_s2) * temp_v1)) < 0)
        return 0;
    return (((halfSinRotY - temp_s2) * (temp_a2 - temp_v1)) -
            ((temp_s4 - temp_s2) * (halfCosRotY - temp_v1))) < 1;
}

/* the trigger shape names (map.h:149-157) for the fire log             */
static const char *wobj_trigger_name(int tt) {
    switch (tt) {
    case 0:  return "Tick";
    case 1:  return "TouchAabb";
    case 2:  return "TouchFacing";
    case 3:  return "TouchObbFacing";
    case 4:  return "TouchObb";
    default: return "?";
    }
}
/* the e_SysState names (game.h:136-152 — the sh1_mapdata.c table)      */
static const char *wobj_sys_state_name(int ss) {
    switch (ss) {
    case 0:  return "Gameplay";
    case 1:  return "OptionsMenu";
    case 2:  return "StatusMenu";
    case 3:  return "MapScreen";
    case 4:  return "Fmv";
    case 5:  return "LoadOverlay";
    case 6:  return "LoadRoom";
    case 7:  return "ReadMessage";
    case 8:  return "SaveMenu0";
    case 9:  return "SaveMenu1";
    case 10: return "EventCallback";
    case 11: return "EventSetFlag";
    case 12: return "EventPlaySound";
    case 13: return "GameOver";
    case 14: return "GamePaused";
    case 15: return "Invalid";
    default: return "?";
    }
}

/* the map-event walk: Event_Update (events_main.c:15-212) — the         */
/* verbatim gate order. Returns the fired event index, -1 = idle.        */
static int wobj_event_walk(const Sh1xMapData *md, int32_t posX,
                           int32_t posZ, int32_t rotYQ12) {
    for (int k = 0; k < md->nEvents; k++) {
        const Sh1xMapEvent *ev = &md->events[k];
        int tt = (int)(ev->f4 & 0xF);
        /* the walk terminator (events_main.c:33-36 `if (mapEvent->     */
        /* triggerType == NO_VALUE) break` — NO_VALUE in the 4-bit       */
        /* triggerType field is 0xF; the GLB carries the record)         */
        if (tt == 15) break;
        /* requiredFlag gate (:47-51): a fresh session carries NO        */
        /* flags — every non-None requirement skips (engine-fresh)       */
        if (ev->requiredFlagIdx != 0) continue;
        /* completeFlag gate (:53-62): fresh = clear -> not skipped      */
        /* (the MapMark re-trigger exception is flag-state domain)      */
        /* Tick fires immediately (:70-77) */
        if (tt == 0) return k;
        /* Button activation needs the pad (:79-84 + the                */
        /* WorldEnv_IsWorldLit gate :181-190) — a render engine has      */
        /* no pad: skipped, documented                                  */
        if (((ev->f4 >> 4) & 0xF) == 2) continue;
        const Sh1xMapPoint *pt =
            ev->mapPointIdx < (unsigned)md->nPoints
                ? &md->points[ev->mapPointIdx] : NULL;
        if (!pt) continue;
        int tp0 = (int)(signed char)((pt->packed4 >> 16) & 0xFF);
        int tp1 = (int)((pt->packed4 >> 24) & 0xFF);
        int hit = 0;
        switch (tt) {
        case 1: {   /* TouchAabb (:125-140): |d| <= param * Q12(0.25)   */
            int32_t rX = (int32_t)tp0 * sh1x_q12f(0.25f);
            int32_t rZ = (int32_t)tp1 * sh1x_q12f(0.25f);
            hit = WOBJ_ABS(posX - pt->x) <= rX &&
                  WOBJ_ABS(posZ - pt->z) <= rZ;
            break;
        }
        case 2:     /* TouchFacing (:215-262) */
            hit = wobj_collide_facing(pt, posX, posZ, rotYQ12);
            break;
        case 3:     /* TouchObbFacing (:267-345) */
            hit = wobj_collide_obb_facing(pt, posX, posZ, rotYQ12);
            break;
        case 4:     /* TouchObb (:349-395) */
            hit = wobj_collide_obb(pt, posX, posZ);
            break;
        }
        if (!hit) continue;
        /* Exclusive activation (:158-165): the ACTIVE event holds —    */
        /* the engine keeps g_MapEventData while the subject stays in   */
        /* the zone (the walk returns Invalid but the event remains the  */
        /* held one); the fire log dedupes on the same verdict           */
        if (((ev->f4 >> 4) & 0xF) == 1 && k == wobj_evt_last)
            return k;
        /* Item activation (:167-179): registers the required item for   */
        /* the inventory use — the render engine LOGS the armed trigger  */
        /* (edge-gated; the inventory use is the controller domain)     */
        if (((ev->f4 >> 4) & 0xF) == 3) {
            if (k != wobj_evt_item_last) {
                wobj_evt_item_last = k;
                printf("[worldobj] event #%d: item trigger armed "
                       "(requiredItemId %d, activationType Item) — the "
                       "inventory use is the controller domain\n",
                       k, (int)ev->requiredItemId);
            }
            continue;
        }
        /* the fire (:192-210): the sysState + eventParam (the           */
        /* EventSetFlag class fires here too — the render engine logs    */
        /* it; the savegame write is the controller domain)              */
        return k;
    }
    return -1;
}

/* the fire log (edge-triggered — the walk verdict change)              */
static void wobj_event_fire_log(const Sh1xMapData *md, int k) {
    if (k == wobj_evt_last) return;   /* the hold — already logged     */
    wobj_evt_last = k;
    if (k < 0) return;                 /* the idle release: silent       */
    const Sh1xMapEvent *ev = &md->events[k];
    const Sh1xMapPoint *pt =
        ev->mapPointIdx < (unsigned)md->nPoints
            ? &md->points[ev->mapPointIdx] : NULL;
    int ss = (int)(ev->w8 & 0x1F);
    int param = (int)((ev->w8 >> 5) & 0xFF);
    int tflags = (int)((ev->w8 >> 13) & 0x3F);
    int mapIdx = (int)((ev->w8 >> 25) & 0x3F);
    printf("[worldobj] event fire #%d: %s @ mapPoint[%d]%s -> sysState %s "
           "param %d",
           k, wobj_trigger_name((int)(ev->f4 & 0xF)),
           (int)ev->mapPointIdx,
           pt ? "" : " (pt OOB)",
           wobj_sys_state_name(ss), param);
    if (pt)
        printf(" (pt %.2f,%.2f)", (double)pt->x / 4096.0,
               (double)pt->z / 4096.0);
    if (ss == 10 && ev->eventFunc[0])
        printf(" func %s", ev->eventFunc);
    if (ss == 5 || ss == 6)
        printf(" mapIdx %d transitionFlags %d", mapIdx, tflags);
    printf("\n");
}

static void sh1_worldobj_mapdata_tick(Scene *sc) {
    if (!sc) return;
    const Sh1xMapData *md = &sc->sh1x.mapData;
    if (!md->hasMapData) return;
    /* the subject: the engine's PLAYER_CHARA() stand-in — the staged     */
    /* player instance's live TRS (the DMS HERO track during a cutscene,   */
    /* the charaSpawns/--chara-pos pose otherwise). No instance = the     */
    /* walk idles (the render engine's no-player case).                   */
    int32_t posX = 0, posZ = 0, rotYQ12 = 0;
    int have = 0;
    for (int i = 0; i < g_anmInstCount && !have; i++) {
        const AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || !inst->c->isPlayer) continue;
        posX = inst->posQ12[0];
        posZ = inst->posQ12[2];
        rotYQ12 = inst->rotQ312[1];
        have = 1;
    }
    if (!have) {
        if (!wobj_subject_logged) {
            wobj_subject_logged = 1;
            printf("[worldobj] mapdata: no player subject (stage a chara "
                   "or a cutscene) — the event/trigger walk idles\n");
        }
        return;
    }
    wobj_subject_logged = 0;

    /* ---- (1) the collision-trigger flags + the nearby collect ------- */
    /* Collision_TriggerFlagsLocationUpdate (draw.c:39-66) + the         */
    /* per-frame restore (Collision_TriggerFlagsUpdate draw.c:68-70 —    */
    /* the base map state the location law rewrites). Engine-fresh       */
    /* flags = the Map bit (collision.c:20); the map's own per-chunk     */
    /* bits (map2_s00.c:2408-2410) are savegame-gated — documented.      */
    {
        unsigned f = WOBJ_CTF_MAP;
        f = wobj_ctf_location_update(f, (int)posX, (int)posZ,
                                     md->mapType);
        if (f != wobj_ctf) {
            wobj_ctf = f;
            printf("[worldobj] collision trigger flags -> 0x%x "
                   "(Map 1 | Objects 2 | Block 4; the location law "
                   "draw.c:39-66)\n", f);
        } else if (!wobj_ctf_logged) {
            wobj_ctf_logged = 1;
            printf("[worldobj] collision trigger flags: 0x%x (the Map "
                   "base, collision.c:20 — the per-chunk bits are "
                   "savegame-gated)\n", f);
        }
        /* Collision_NearbyTriggersGet (collision.c:44-81) — the ±16 m   */
        /* AABB_BUFFER collect at the subject (the port:                 */
        /* sh1_mapdata.c:550-568). Logged on the count change.           */
        static int lastNearby = -1;
        int nearTrig[16];
        int n = sh1x_collision_triggers_nearby(md, (int)posX, (int)posZ,
                                               nearTrig, 16);
        if (n != lastNearby) {
            lastNearby = n;
            printf("[worldobj] collision triggers nearby: %d of %d "
                   "(the Q12(16) AABB_BUFFER collect, collision.c:44-81)\n",
                   n, md->nCollTriggers);
            if (n > 0) {
                printf("[worldobj]   trigger idx:");
                for (int q = 0; q < n; q++) printf(" %d", nearTrig[q]);
                printf(" (x %d..%d z %d..%d h %.2f)\n",
                       sh1x_ct_x(md->collTriggers[nearTrig[0]].raw),
                       sh1x_ct_x(md->collTriggers[nearTrig[0]].raw) +
                           sh1x_ct_size_x(md->collTriggers[nearTrig[0]].raw),
                       sh1x_ct_z(md->collTriggers[nearTrig[0]].raw),
                       sh1x_ct_z(md->collTriggers[nearTrig[0]].raw) +
                           sh1x_ct_size_z(md->collTriggers[nearTrig[0]].raw),
                       sh1x_ct_ceiling_m(md->collTriggers[nearTrig[0]].raw));
            }
        }
    }

    /* ---- (2) the map-event walk (Event_Update, events_main.c:15-212) - */
    {
        int k = wobj_event_walk(md, posX, posZ, rotYQ12);
        wobj_event_fire_log(md, k);
    }

    /* ---- (3) the speed-zone verdict at the subject -------------------- */
    /* Map_SpeedZoneTypeGet (draw.c:146-175, ported sh1_mapdata.c:576-    */
    /* 589) + GET_MOVE_SPEED (player_control.c:4603-4605, ported         */
    /* :591-593): the zone + the run cap, logged on the change. The      */
    /* zone's consumer is the player controller (the walk speed) — the   */
    /* render engine reads + logs the law only (REPORTED).               */
    {
        float x = (float)posX / 4096.0f, z = (float)posZ / 4096.0f;
        int zt = sh1x_speed_zone_type_get(md, x, z);
        if (zt != wobj_zone_last) {
            wobj_zone_last = zt;
            printf("[worldobj] speed zone: %s -> run cap %.1f m/s "
                   "(Map_SpeedZoneTypeGet draw.c:146-175 + GET_MOVE_SPEED "
                   "player_control.c:4603-4605; the walk-speed consumer "
                   "needs the player controller)\n",
                   zt == 2 ? "Fast" : zt == 0 ? "Slow" : "Normal",
                   sh1x_speed_zone_run_mps(zt));
        }
    }
}

/* ==================================================================== */
/* THE FRAME ENTRY — one call per rendered frame (the reported wiring    */
/* line in sh1x_anims_draw_apply, after the propAnim apply loop: the     */
/* engine's own order — the map driver's tail (the DMS reads) runs       */
/* BEFORE the draw's WorldObjects_Add, and Event_Update runs on the      */
/* game tick; here both land at the pre-draw point, once per frame.      */
/* ==================================================================== */
void sh1_worldobj_frame_tick(Scene *sc) {
    wobj_frame_no++;
    sh1_worldobj_door_tick(sc);
    sh1_worldobj_mapdata_tick(sc);
}
