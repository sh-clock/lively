/* ==================================================================== */
/* W115 (Content_Agent_r44_WorldObjects) — THE WORLDOBJ RUNTIME:        */
/* the ADOO DOOR + the collision-trigger/map-event/speed-zone            */
/* consumption.                                                          */
/* ==================================================================== */
/* This component is #included from the tail of sh1_mapdata.c (the      */
#include "sh1_log.h" /* W155: the canonical log law */
/* unity-TU position: after every component it reads — sh1_dms.c's      */
/* dms_character_transform_get + g_cutPlayer, sh1_scene.c's Sh1xMapData  */
/* and kSineTable/sh_sin_q12/sh_cos_q12, sh1_lens_flare.c's fx_div_fast */
/* and fx_q12_angle, sh1_render.c's sh1x_rot_matrix_zxy_neg,             */
/* sh1_anm.c's g_anmInsts — and before sh1_vcam.c/sh1_main.c). The ONE  */
/* frame entry is sh1_worldobj_frame_tick(Scene*) — the call line in      */
/* sh1x_anims_draw_apply (sh1_render.c:3082, right after the propAnim    */
/* apply loop; the W117 ADOO block (:3111-3149) and the FOGPOC_DOORHACK  */
/* TEMP EXP (:3150-3169) sit BELOW the call in the same function — the  */
/* reported one-line wiring; see the W115 report).                        */
/*                                                                      */
/*  (a) THE WorldObject_Door CONSUMPTION — the owner's ADOO gap —        */
/*      RETIRED HERE (W130): the W117 inline law at sh1x_anims_draw_     */
/*      apply (sh1_render.c, the g_cutPlayer.dms.buf block) IS the live  */
/*      port (sh1_dms_worldobj_sample — the k_dmsWorldObj driver table   */
/*      with the verbatim 77.0 clamp-up latch: map7_s01_2.c:458 the      */
/*      case-6 arm + :555-560 the `if (D_800E1671 != 0)` ADOOR query;    */
/*      the NURSE2 roster's ADOOR entry, 26 kfs, the 76..100 swing).    */
/*      The W115 variant (armed at the 76.0 boundary itself — the case-5 */
/*      completion tick) was the SUPERSEDED form of the same write; a    */
/*      second door_tick here would double-write the DOOR_HID items       */
/*      against the W117 law's own latch boundary, so the W130 wiring    */
/*      carries ONLY the mapdata half (the door code is retired).        */
/*                                                                      */
/*  (b) THE COLLISION-TRIGGER + MAP-EVENT + SPEED-ZONE CONSUMPTION —     */
/*      the owner's list, engine-verbatim:                              */
/*        triggers: Collision_NearbyTriggersGet (collision.c:44-81,     */
/*              the ±16 m AABB_BUFFER collect — already ported at        */
/*              sh1_mapdata.c:560-583) + the trigger-flags state         */
/*              machine: the Map base (collision.c:20), the location     */
/*              rects (Collision_TriggerFlagsLocationUpdate,             */
/*              world/draw.c:39-66 — THR 191.6..198.8 x -96..-90.3,      */
/*              SPR/SPU -100..-94.5 x -70.3..-62, both -> (f &           */
/*              ~Objects)|Block), the per-NPC restore                   */
/*              (Collision_TriggerFlagsUpdate draw.c:68-70 — the law   */
/*              runs inside the NPC update, npc_main.c:354-358; the     */
/*              player is never a subject). The map's own per-chunk    */
/*              bits (map2_s00.c:2408-2410                               */
/*              Clear(All)+Set(flags)) are savegame-gated — a render     */
/*              engine with a fresh session carries the Map bit only      */
/*              (documented; the gate needs the controller).            */
/*        events: Event_Update (events_main.c:14-213) — the walk to the   */
/*              EndOfArray terminator, the requiredFlag/completeFlag      */
/*              gates (W183-E1b: BOTH consult the in-session event-flag  */
/*              state g_sh1xEventFlags — the plain EventFlag_NNN rows    */
/*              fire under their set flags, NAMED stay -1 = never set;   */
/*              the completeFlag gate carries the MapMark re-trigger    */
/*              exception :85-93), Tick fires immediately, Button        */
/*              activation takes the synthesized click (the               */
/*              FOGPOC_EVENT_BUTTON latch — the :182-191 world-lit       */
/*              second gate stays unported, no flashlight surface),      */
/*              the four touch shapes VERBATIM (TouchAabb :119-134,       */
/*              TouchFacing :215-265 incl. the cached 1/8 m anchor,      */
/*              TouchObbFacing :267-344, TouchObb :346-393), the         */
/*              Exclusive hold, the Item registration, the fire = the    */
/*              event's sysState + eventParam (the EventCallback func    */
/*              game_sys_states.c:806-813). Logged EDGE-TRIGGERED on     */
/*              the walk verdict change (the engine's g_MapEventData     */
/*              hold). W183-E1b (the E-SPLIT surface): the fire ACTION   */
/*              — EventCallback rows call sh1_dms_esplit_arm (the        */
/*              follow-up fn's re-arm), Fmv rows log the movie id +     */
/*              set the completeFlag (the documented no-playback        */
/*              substitution), LoadOverlay/LoadRoom rows log the       */
/*              mapIdx transition (no room swap — one-room residency,  */
/*              DISCLOSED), the EventSetFlag fire WRITES the flag state  */
/*              (:197-201's own law). The subject: the engine's           */
/*              PLAYER_CHARA() stand-in — the staged player instance's   */
/*              live TRS (the DMS HERO track during a cutscene, the       */
/*              charaSpawns/--chara-pos pose otherwise; no instance =   */
/*              the walk idles, the documented no-player case; the      */
/*              FOGPOC_EVENT_SUBJECT seam overrides the loop — the       */
/*              E2E harness's stand-in for the player at the door).     */
/*        zones: Map_SpeedZoneTypeGet (draw.c:146-175 — already ported    */
/*              sh1_mapdata.c:591-604) + GET_MOVE_SPEED                 */
/*              (player_control.c:4603-4605 — sh1_mapdata.c:605-608):    */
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
static int     wobj_evt_setflag_last = -2;  /* the EventSetFlag fire edge */
static int     wobj_zone_last = -1;
static int     wobj_subject_logged = 0;

/* W183-E1b: THE SYNTHESIZED ACTION CLICK — the FOGPOC_EVENT_BUTTON
 * latch (the harness seam). The engine's Button activation needs the
 * pad's Pad_ButtonClickedBind(action) edge (events_main.c:108-113); a
 * render engine has no pad, so the seam stands the click in when the
 * env var is set (present every tick the latch is on — the walk's own
 * completeFlag gate and the fire-action's verdict edge carry the
 * once-only law; the engine's own second press re-fires only under the
 * flag gates). Unset = the old form (no pad, the row skips). */
/* W183-E1c: THE GAMEPLAY-TICK PLACEMENT. The engine runs Event_Update
 * once per SysState_Gameplay tick (events_main.c:14-213, called from
 * game_sys_states.c:197) — the port's only tick site was the RENDER
 * frame (W130's placement), so the dump/shot modes (ONE render at the
 * window's end) armed the E-SPLIT follow-up fn only at the LAST frame:
 * the re-armed walk never ticked. The playback advance (the port's
 * gameplay tick) now ticks the machine too, through the scene the
 * render binds each frame (the double-tick in the live window is inert
 * by the hold law — the same verdict k returns before acting). */
static Scene *s_wobjScene;
void sh1_worldobj_scene_bind(Scene *sc) { s_wobjScene = sc; }
void sh1_worldobj_frame_tick_bound(void) {
    if (s_wobjScene) sh1_worldobj_frame_tick(s_wobjScene);
}

static int wobj_button_click(void) {
    static int parsed = -1;
    if (parsed < 0) parsed = getenv("FOGPOC_EVENT_BUTTON") ? 1 : 0;
    return parsed;
}

/* ==================================================================== */
/* (b) THE COLLISION-TRIGGER + MAP-EVENT + SPEED-ZONE CONSUMPTION         */
/* ==================================================================== */

/* the trigger-flags state machine (draw.c:31 g_CollisionTriggerFlags;
 * the Map base collision.c:20; the location law draw.c:39-66).
 * Collision_TriggerFlagsLocationUpdate has ONE call site — the NPC
 * update loop (npc_main.c:354), with Collision_TriggerFlagsUpdate restoring
 * the base at :358 before the next NPC; the flags are PER NPC and
 * TRANSIENT, never a player-facing state. */
typedef enum {
    WOBJ_CTF_MAP     = 1 << 0,   /* CollisionTriggerFlag_Map     */
    WOBJ_CTF_OBJECTS = 1 << 1,   /* CollisionTriggerFlag_Objects */
    WOBJ_CTF_BLOCK   = 1 << 2   /* CollisionTriggerFlag_Block   */
} WObjCtf;

/* the last logged per-NPC flag (the engine sets/restores per NPC every
 * tick; the log fires on the state change, 0 = unset) */
static unsigned char wobj_ctf_last[ANM_MAX_INSTANCES];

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

/* Event_CollideFacingCheck (events_main.c:215-265, 0x800378D4) —       */
/* VERBATIM: the cached 1/8 m heading anchor + the 0.8 m circle + the    */
/* 30 deg facing window. The anchor statics D_800A9A20/24/28 refresh     */
/* when the tick advances (:226-232); the PoC's frame counter stands     */
/* for g_TickCount. DISCLOSURE: the window compare's ratan2 operand      */
/* (:251) is the PoC's r2_ratan2 — the double atan2 truncation standing   */
/* in for libgte's table ratan2 (ratan_tbl; the decomp ships no source —  */
/* lib/libgte/ratan.o, libgte.h:446); sub-unit lattice differences can    */
/* flip the ±341 window verdict (:257) at the boundary (the same         */
/* disclosure as clk_ratan2, sh1_camera.c:919-925).                        */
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

/* Event_CollideObbCheck (events_main.c:346-393, 0x80037C5C) — VERBATIM */
static int wobj_collide_obb(const Sh1xMapPoint *pt, int32_t posX,
                            int32_t posZ) {
    int tp0 = (int)((pt->packed4 >> 16) & 0xFF);   /* q24_8 UNSIGNED (map.h:372) */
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

/* Event_CollideObbFacingCheck (events_main.c:267-344, 0x80037A4C) —    */
/* VERBATIM (the decompiled control flow, condition-for-condition).      */
static int wobj_collide_obb_facing(const Sh1xMapPoint *pt, int32_t posX,
                                   int32_t posZ, int32_t rotYQ12) {
    int tp0 = (int)((pt->packed4 >> 16) & 0xFF);   /* q24_8 UNSIGNED (map.h:372) */
    int tp1 = (int)((pt->packed4 >> 24) & 0xFF);
    /* Q12_ANGLE_FROM_Q8(tp0) = tp0 << 4 (fixed_point.h)                  */
    int halfSinRotY = fx_div_fast(sh_sin_q12(rotYQ12), 2);
    /* W119 (the P1 extent audit): the engine's product is RAW 32-bit
     * (events_main.c:284: scaledCosRotY = -Math_Cos(...) * tp1 — NO
     * Q12_MULT/shift; compare the TouchAabb radii at :122-123, where the
     * decomp writes the scaled multiply explicitly when it means it).
     * The Q16 product is reduced ONCE by
     * DIV_FAST(x,16) = >>4 at the temp_a0 site (:288/:314) -> Q12
     * meters. The OLD port pre-shifted >>12 here as well: the extents
     * came out ~4096x too small (temp_a0 = 8 — a ~2mm extent — instead
     * of the raw 32768 for tp1=8/cos=4096) and the whole TouchObbFacing
     * walk rejected everything outside a ~2mm window — the trigger
     * class was dead. |cos*tp1| <= 4096*255 = 1,044,480 — fits int32 raw. */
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
    /* W119: the same raw-product law (events_main.c:309-310:
     * scaledSinPlayerRotY = Math_Sin(...) * tp1 — raw; DIV_FAST(x,16)
     * at :314). */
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

/* the map-event walk: Event_Update (events_main.c:14-213) — the         */
/* verbatim gate order. Returns the fired event index, -1 = idle.        */
static int wobj_event_walk(const Sh1xMapData *md, int32_t posX,
                           int32_t posZ, int32_t rotYQ12) {
    for (int k = 0; k < md->nEvents; k++) {
        const Sh1xMapEvent *ev = &md->events[k];
        int tt = (int)(ev->f4 & 0xF);
        /* the walk terminator (events_main.c:67-70 `if (mapEvent->     */
        /* triggerType == NO_VALUE) break` — NO_VALUE in the 4-bit       */
        /* triggerType field is 0xF; the GLB carries the record)         */
        if (tt == 15) break;
        /* requiredFlag gate (events_main.c:80-83 VERBATIM): a required
         * flag that is not EventFlag_None and not set -> continue. The
         * W115 draft gated on `requiredFlagIdx != 0` — WRONG twice over:
         * the parse maps an ABSENT token to -1 (the C table's zero-init
         * = EventFlag_None; gen_map_data emits only the written fields)
         * and a NAMED flag ("EventFlag_M2S00_...") also to -1, so EVERY
         * zero-initialized event (the MAJORITY of the table) skipped as
         * if gated and NO event ever fired — the walk had never run
         * (the wiring was missing) so the bug was invisible. W115 gated
         * on the TOKEN (a non-empty tokReq != "EventFlag_None" = skipped
         * at engine-fresh); W183-E1b consults the REAL flag state
         * (g_sh1xEventFlags): the plain EventFlag_NNN tokens resolve and
         * FIRE under their set flags (the E-SPLIT chains' own arms:
         * row [18] requires 306, PARK's rows their 44x). The ABSENT token
         * (tokReq empty — the C table's zero-init EventFlag_None) is no
         * gate at all; a NAMED token keeps idx -1 = never set = the
         * engine-faithful fresh-session skip (savegame.h:148-149's bit-law,
         * the -1 guard inside sh1x_event_flag_get). */
        if (ev->tokReq[0] != '\0' && ev->requiredFlagIdx != 0 &&
            !sh1x_event_flag_get(ev->requiredFlagIdx)) continue;
        /* completeFlag gate (events_main.c:85-93 VERBATIM, now LIVE with
         * the flag state): the row already completed -> skip, UNLESS the
         * MapMark re-trigger exception (completeFlag >=
         * EventFlag_MapMark_Begin 867, event_flags.h:800, && activation-
         * Type != Exclusive && sysState != EventSetFlag). This is the
         * gate that keeps a fired E-SPLIT row from re-arming forever:
         * AQRM's row [17] writes 306 at the arm (its transitionFlags
         * law) and at fn1's END — the next walk skips it (306 set). */
        if (ev->tokCmp[0] != '\0' && ev->completeFlagIdx != 0 &&
            sh1x_event_flag_get(ev->completeFlagIdx) &&
            !(ev->completeFlagIdx >= 867 &&
              ((ev->f4 >> 4) & 0xF) != 1 && (int)(ev->w8 & 0x1F) != 11))
            continue;
        /* Tick fires immediately (:98-105) */
        if (tt == 0) return k;
        /* Button activation (:108-113): the engine needs the pad's action
         * CLICK — the port takes the synthesized click, the
         * FOGPOC_EVENT_BUTTON latch (the harness seam: set = the click
         * is present, the documented stand-in for Pad_ButtonClickedBind
         * (action); unset = no pad = the old skip). The engine's OTHER
         * two operands of the same gate (events_main.c:108-113) stay
         * structurally always-false stand-ins (no attack-received /
         * busy surface in the render engine): disableButtonEvents
         * (= player->attackReceived != NO_VALUE, game_sys_states.c:197)
         * and Player_IsBusy(). The :182-191
         * WorldEnv_IsWorldLit second gate stays unported (no flashlight/
         * lit-state surface in the render engine; the engine's own
         * post-fn0 world IS lit — Game_TurnFlashlightOn at fn0's case 0
         * — so the gate passes for the E-SPLIT chains anyway). */
        if (((ev->f4 >> 4) & 0xF) == 2 && !wobj_button_click()) continue;
        const Sh1xMapPoint *pt =
            ev->mapPointIdx < (unsigned)md->nPoints
                ? &md->points[ev->mapPointIdx] : NULL;
        if (!pt) continue;
        int tp0 = (int)((pt->packed4 >> 16) & 0xFF);   /* q24_8 UNSIGNED (map.h:372) */
        int tp1 = (int)((pt->packed4 >> 24) & 0xFF);
        int hit = 0;
        switch (tt) {
        case 1: {   /* TouchAabb (:119-134): |d| <= param * Q12(0.25)   */
            int32_t rX = (int32_t)tp0 * sh1x_q12f(0.25f);
            int32_t rZ = (int32_t)tp1 * sh1x_q12f(0.25f);
            hit = WOBJ_ABS(posX - pt->x) <= rX &&
                  WOBJ_ABS(posZ - pt->z) <= rZ;
            break;
        }
        case 2:     /* TouchFacing (:215-265) */
            hit = wobj_collide_facing(pt, posX, posZ, rotYQ12);
            break;
        case 3:     /* TouchObbFacing (:267-344) */
            hit = wobj_collide_obb_facing(pt, posX, posZ, rotYQ12);
            break;
        case 4:     /* TouchObb (:346-393) */
            hit = wobj_collide_obb(pt, posX, posZ);
            break;
        }
        if (!hit) continue;
        /* Exclusive activation (:160-165): the ACTIVE event holds —    */
        /* the engine keeps g_MapEventData while the subject stays in   */
        /* the zone (the walk returns Invalid but the event remains the  */
        /* held one); the fire log dedupes on the same verdict           */
        if (((ev->f4 >> 4) & 0xF) == 1 && k == wobj_evt_last)
            return k;
        /* Item activation (:172-179): registers the required item for   */
        /* the inventory use — the render engine LOGS the armed trigger  */
        /* (edge-gated; the inventory use is the controller domain)     */
        if (((ev->f4 >> 4) & 0xF) == 3) {
            if (k != wobj_evt_item_last) {
                wobj_evt_item_last = k;
                LOG_DBG("[worldobj] event #%d: item trigger armed "
                       "(requiredItemId %d, activationType Item) — the "
                       "inventory use is the controller domain\n",
                       k, (int)ev->requiredItemId);
            }
            continue;
        }
        /* the EventSetFlag fire (events_main.c:197-201): the engine SETS */
        /* completeFlag (Savegame_EventFlagSetAlt — the inline twin of */
        /* the macro, savegame.h:182-191) and BREAKS the WHILE LOOP —  */
        /* the trigger switch closed at :156, so the :200 break is NOT  */
        /* a case break; the walk TERMINATES and falls to the loop-exit  */
        /* clear (:210-212: g_MapEventData = NULL, g_MapEventSysState = */
        /* SysState_Invalid, eventParam = 0 — the fired set-flag does   */
        /* not hold the event and no later event is checked this tick,  */
        /* the decomp's own :95-97 note). W183-E1b: the write is now     */
        /* REAL — the in-session event-flag state (g_sh1xEventFlags)    */
        /* carries it, the same state the required/complete gates read; */
        /* the render engine stops the walk and reports the clear       */
        /* verdict (-1), verbatim.                                       */
        if (((ev->w8 & 0x1F)) == 11) {   /* SysState_EventSetFlag */
            if (k != wobj_evt_setflag_last) {
                wobj_evt_setflag_last = k;
                sh1x_event_flag_set(ev->completeFlagIdx);
                LOG_DBG("[worldobj] event fire #%d: EventSetFlag -> set "
                       "EventFlag_%d (events_main.c:197-201 + the :210-212 "
                       "loop-exit clear; WRITTEN to the in-session flag "
                       "state, savegame.h:182-191's own law)\n",
                       k, ev->completeFlagIdx);
            }
            return -1;   /* the break->clear law: no held event this tick */
        }
        /* the fire (:203-210): g_MapEventData/sysState/eventParam —     */
        /* the render engine logs it; the state change is the           */
        /* controller domain                                           */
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
    LOG_DBG("[worldobj] event fire #%d: %s @ mapPoint[%d]%s -> sysState %s "
           "param %d",
           k, wobj_trigger_name((int)(ev->f4 & 0xF)),
           (int)ev->mapPointIdx,
           pt ? "" : " (pt OOB)",
           wobj_sys_state_name(ss), param);
    if (pt)
        LOG_DBG(" (pt %.2f,%.2f)", (double)pt->x / 4096.0,
               (double)pt->z / 4096.0);
    if (ss == 10 && ev->eventFunc[0])
        LOG_DBG(" func %s", ev->eventFunc);
    if (ss == 5 || ss == 6)
        LOG_DBG(" mapIdx %d transitionFlags %d", mapIdx, tflags);
    LOG_DBG("\n");
}

/* ==================================================================== */
/* W183-E1b: THE FIRE ACTION — the fired row's own side effects.          */
/* ==================================================================== */
/* The engine's fire is a STATE TRANSITION (events_main.c:203-210 sets
 * g_MapEventData/sysState/eventParam; SysState_Gameplay_Update then
 * dispatches the state, game_sys_states.c:238-241). The W115 port only
 * LOGGED the verdict; the E-SPLIT surface needs the transitions that
 * arm the follow-up fns:
 *   - SysState_EventCallback (10): SysState_EventCallback_Update calls
 *     g_MapOverlayHdr.mapEventFuncs[g_MapEventParam]() (game_sys_states.
 *     c:805-813) — the port's arm surface (sh1_dms_esplit_arm) re-arms
 *     the walk at the armed driver's fn group. THE E-SPLIT.
 *   - SysState_Fmv (4): the movie (open_main over file
 *     FILE_XA_ZC_14392 - eventParam, game_sys_states.c:576-578), and
 *     after playback Savegame_EventFlagSetAlt(g_MapEventData->
 *     completeFlag) (:587-588) — the render engine has no FMV
 *     playback: the DOCUMENTED SUBSTITUTION logs the movie id and
 *     writes the completeFlag now (the chain's own next-row gate).
 *   - SysState_LoadOverlay (5) / LoadRoom (6): the area transition
 *     (SysState_LoadArea_Update's own mapPoint/mapIdx read, :600-618)
 *     — the render engine keeps ONE room resident (the --glb boot's
 *     own room): the transition is LOGGED, no room swap (DISCLOSED).
 * Edge-triggered on the walk verdict (its own latch, the fire log's
 * own law — a held row acts once; the completeFlag gate holds the
 * re-fire law above). The mid-flight refusal lives in the arm surface
 * itself (the engine's Event_Update never runs outside Gameplay). */
static int wobj_evt_action_last = -2;

static void wobj_event_fire_action(const Sh1xMapData *md, int k) {
    if (k == wobj_evt_action_last) return;   /* the hold — already acted */
    if (k < 0) { wobj_evt_action_last = k; return; }  /* the idle release: silent */
    const Sh1xMapEvent *ev = &md->events[k];
    int ss = (int)(ev->w8 & 0x1F);
    int param = (int)((ev->w8 >> 5) & 0xFF);
    int mapIdx = (int)((ev->w8 >> 25) & 0x3F);
    if (ss == 10) {
        /* THE E-SPLIT ARM — the follow-up fn's own re-arm. The REFUSED arm
         * does NOT latch the hold: the engine's scan re-arms EVERY
         * SysState_Gameplay tick while the row's conditions hold (the
         * mid-flight refusal is the state law, not a consumed fire — the
         * row re-fires the tick after the fn's own END). The SUCCESSFUL
         * arm latches (its own transitionFlags completeFlag gate holds
         * the row off afterwards — events_main.c:85-93). */
        if (!sh1_dms_esplit_arm(&g_cutPlayer, param, ev->eventFunc))
            return;
        wobj_evt_action_last = k;
    } else {
    wobj_evt_action_last = k;
    if (ss == 4) {
        /* Fmv: log the movie id + set the completeFlag (the :587-588
         * law's substitution — no FMV playback in the render engine) */
        sh1x_event_flag_set(ev->completeFlagIdx);
        LOG_INFO("[worldobj] event fire #%d: Fmv movie %d (file %d, "
               "game_sys_states.c:576-578) — the completeFlag "
               "EventFlag_%d WRITTEN (the :587-588 law at the movie's "
               "end; the render engine's documented substitution — no "
               "FMV playback, the flag sets now)\n",
               k, param, 14392 - param, ev->completeFlagIdx);
    } else if (ss == 5 || ss == 6) {
        /* LoadOverlay / LoadRoom: the area transition logged, no swap */
        LOG_INFO("[worldobj] event fire #%d: %s param %d -> mapIdx %d "
               "(the area transition, SysState_LoadArea_Update :600-618) "
               "— LOGGED, no room swap: the render engine keeps one room "
               "resident (the --glb boot's own room; DISCLOSED — the "
               "engine's overlay load is the load-state family's own "
               "lane)\n",
               k, ss == 5 ? "LoadOverlay" : "LoadRoom", param, mapIdx);
    }
    }
}

static void sh1_worldobj_mapdata_tick(Scene *sc) {
    if (!sc) return;
    const Sh1xMapData *md = &sc->sh1x.mapData;
    if (!md->hasMapData) return;
    /* the subject: the engine's PLAYER_CHARA() stand-in — the staged     */
    /* player instance's live TRS (the DMS HERO track during a cutscene,   */
    /* the charaSpawns/--chara-pos pose otherwise). No instance = the     */
    /* walk idles (the render engine's no-player case). W183-E1b: the     */
    /* FOGPOC_EVENT_SUBJECT="X,Z,headingDeg" seam OVERRIDES the loop —   */
    /* the E2E gate's stand-in for the player standing at the door       */
    /* (the engine's PLAYER_CHARA() at the mapPoint; the render engine    */
    /* has no player controller to walk him there — the harness seam,     */
    /* the FOGPOC_EVENT_BUTTON latch's own class).                          */
    int32_t posX = 0, posZ = 0, rotYQ12 = 0;
    int have = 0;
    {
        static int seamParsed = -1;
        static int32_t seamX = 0, seamZ = 0, seamRot = 0;
        if (seamParsed < 0) {
            seamParsed = 0;
            const char *e = getenv("FOGPOC_EVENT_SUBJECT");
            if (e && e[0]) {
                double x = 0.0, z = 0.0, deg = 0.0;
                if (sscanf(e, "%lf,%lf,%lf", &x, &z, &deg) == 3) {
                    seamX = (int32_t)(x * 4096.0);
                    seamZ = (int32_t)(z * 4096.0);
                    seamRot = (int32_t)(deg * (4096.0 / 360.0)) & 0xFFF;
                    seamParsed = 1;
                    LOG_INFO("[worldobj] the staged subject seam: "
                           "FOGPOC_EVENT_SUBJECT (%.2f, %.2f) m, heading "
                           "%.1f deg — the E2E harness's PLAYER_CHARA() "
                           "stand-in (the render engine has no player "
                           "controller; the walk's own subject law holds "
                           "the rest)\n", x, z, deg);
                } else {
                    LOG_INFO("[worldobj] bad FOGPOC_EVENT_SUBJECT (need "
                           "X,Z,HEADINGDEG) — the seam stands down\n");
                }
            }
        }
        if (seamParsed > 0) {
            posX = seamX;
            posZ = seamZ;
            rotYQ12 = seamRot;
            have = 1;
            wobj_subject_logged = 0;
        }
    }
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
            LOG_INFO("[worldobj] mapdata: no player subject (stage a chara "
                   "or a cutscene) — the SHAPE rows idle; the Tick rows "
                   "still fire (the engine's Event_Update runs regardless "
                   "of the player presence, events_main.c:14-213)\n");
        }
        /* W183-E1c: NO subject = the shape rows can't hit, but the FLAG-
         * only rows still walk — the engine's Tick cascade (PARK's
         * 441->Fmv->442->fn-group chain) never consults the player. */
        posX = -(1 << 30);   /* an impossible position: every OBB misses */
        posZ = -(1 << 30);
        rotYQ12 = 0;
    } else {
        wobj_subject_logged = 0;
    }

    /* ---- (1) the collision-trigger flags + the nearby collect ------- */
    /* Collision_TriggerFlagsLocationUpdate runs PER NPC inside the NPC
     * update (npc_main.c:354), and Collision_TriggerFlagsUpdate restores
     * the base at :358 before the next NPC — the flags are transient per
     * NPC, never a player-facing state (there is NO player call site). The
     * base is the live Collision_TriggerFlagsGet(); a fresh render session
     * carries the Map bit only (collision.c:20) — the map's own per-chunk
     * bits (map2_s00.c:2408-2410) are savegame-gated. */
    for (int i = 0; i < g_anmInstCount; i++) {
        const AnmCharaInst *inst = &g_anmInsts[i];
        if (!inst->c || inst->c->isPlayer) continue;
        unsigned f = wobj_ctf_location_update(
            WOBJ_CTF_MAP, (int)inst->posQ12[0], (int)inst->posQ12[2],
            md->mapType);
        if (i < ANM_MAX_INSTANCES && f != wobj_ctf_last[i]) {
            wobj_ctf_last[i] = (unsigned char)f;
            LOG_DBG("[worldobj] NPC %s: collision trigger flags -> 0x%x "
                   "(Map 1 | Objects 2 | Block 4; the per-NPC location law "
                   "draw.c:39-66, npc_main.c:354-358)\n",
                   inst->c->name, f);
        }
    }
    {
        /* Collision_NearbyTriggersGet (collision.c:44-81) — the ±16 m   */
        /* AABB_BUFFER collect at the subject (the port:                 */
        /* sh1_mapdata.c:560-583). Logged on the count change.           */
        static int lastNearby = -1;
        /* the engine scratch is s_ActiveCollisionTriggers.             */
        /* collisionTriggers[20] (trigger.h:50); the collect walk is     */
        /* UNCAPPED (collision.c:54-78: collisionTriggers[count++]) —   */
        /* outMax is the ONLY cap, so it must carry the engine's 20     */
        int nearTrig[20];
        int n = sh1x_collision_triggers_nearby(md, (int)posX, (int)posZ,
                                               nearTrig, 20);
        if (n != lastNearby) {
            lastNearby = n;
            LOG_DBG("[worldobj] collision triggers nearby: %d of %d "
                   "(the Q12(16) AABB_BUFFER collect, collision.c:44-81)\n",
                   n, md->nCollTriggers);
            if (n > 0) {
                LOG_DBG("[worldobj]   trigger idx:");
                for (int q = 0; q < n; q++) LOG_DBG(" %d", nearTrig[q]);
                LOG_DBG(" (x %d..%d z %d..%d h %.2f)\n",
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

    /* ---- (2) the map-event walk (Event_Update, events_main.c:14-213) - */
    {
        int k = wobj_event_walk(md, posX, posZ, rotYQ12);
        wobj_event_fire_log(md, k);
        /* W183-E1b: the fire ACTION — the state transition the fired row
         * carries (the E-SPLIT arm on EventCallback rows, the Fmv
         * substitution, the load-row disclosure log) */
        wobj_event_fire_action(md, k);
    }

    /* ---- (3) the speed-zone verdict at the subject -------------------- */
    /* Map_SpeedZoneTypeGet (draw.c:146-175, ported sh1_mapdata.c:591-    */
    /* 604) + GET_MOVE_SPEED (player_control.c:4603-4605, ported         */
    /* :605-608): the zone + the run cap, logged on the change. The      */
    /* zone's consumer is the player controller (the walk speed) — the   */
    /* render engine reads + logs the law only (REPORTED).               */
    {
        float x = (float)posX / 4096.0f, z = (float)posZ / 4096.0f;
        int zt = sh1x_speed_zone_type_get(md, x, z);
        if (zt != wobj_zone_last) {
            wobj_zone_last = zt;
            LOG_DBG("[worldobj] speed zone: %s -> run cap %.1f m/s "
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
    /* W130: the door write is the W117 inline law (sh1x_anims_draw_apply's
     * g_cutPlayer.dms.buf block — the 77.0 latch, the superseding form);
     * only the mapdata walk runs here (see the header's (a) note). */
    sh1_worldobj_mapdata_tick(sc);
}
