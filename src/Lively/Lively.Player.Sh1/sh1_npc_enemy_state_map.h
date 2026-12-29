/* sh1_npc_enemy_state_map.h — W130: THE CONTROLLER STATE-MAP SUPPLEMENT
 * (the gen_npc_state_map.py filter gaps), HAND-AUDITED against the decomp
 * with a per-row file:line cite. NEVER machine-regenerated — the rows were
 * read out of the decomp sources by hand; the gate
 * tools/tests/enemy_state_map_gate.py re-derives every row from the decomp
 * text and FAILS on drift (the same fresh-sweep law cutscene_clock_gate.py
 * Layer A uses).
 *
 * WHY A SUPPLEMENT: gen_npc_state_map.py (which emitted src/
 * sh1_npc_state_map.h — the 135-row switch-class table) skips three real
 * classes of controller rows, all verified in the decomp:
 *   (1) THE BARE-NUMERIC CASE LABEL — alessa.c:155 writes the decomp's own
 *       `case 6:` (the enum name AlessaControl_6 is never spelled); the
 *       generator's `"Control" not in labels[0]` filter drops the case
 *       group. AMUSE2B case 48 + HALLWAY case 1 fire SetState(6) on
 *       Alessa (driver_semantics.json charaStates) — the map had NO row.
 *   (2) THE NUMERIC ANIM ARG — monster_cybil.c's control switch writes
 *       `Model_AnimStatusKeyframeSet(monsterCybil->model, 14, true,
 *       MONSTER_CYBIL_ANIM_INFOS, 0)` — the anim index is the bare int,
 *       never the enum name; the generator's ANIM_CALL regex (built for
 *       `<Prefix>Anim_<X>` names) matches nothing, so ALL NINE direct
 *       MonsterCybil rows were dropped ("no case mapped" in
 *       tools/npc_state_map.json's skipped list). AMUSE1 (states 8/5/6) and
 *       PARK (states 9/10/11/7) fire them.
 *   (3) THE NON-SWITCH CONTROLLER — ghost_doctor.c has no
 *       `switch (xProps.controlState)` at all: the Still branch of
 *       GhostDoctor_CoordRotationUpdate is the whole controller. HIDDEN1's
 *       twin doctors (NPC2/NPC3) take SetState(0) at step 1.
 * THE NEXT WAVE: fold these three classes into the generator (the gate's
 * fresh sweep already contains the working extraction) and merge this
 * table into sh1_npc_state_map.h's regenerated output.
 *
 * THE LAW (identical to the generated table's): Chara_AnimStateSet writes
 * properties.npc.controlState (src/maps/common/chara_util.c:58-66); the
 * chara's OWN controller maps it to Model_AnimStatusSet(model,
 * <P>Anim_M, active) / Model_AnimStatusKeyframeSet(model, M, active, ...)
 * -> the packed ANIM_STATUS(M, active) = M*2+active (model.h:144-151 +
 * anim.h:50-51). The consumer: sh1_dms.c's sem walk consults this table
 * when k_npcStateMap has no row (the enemy controllers' law — the W123
 * "wave-2" gap closed).
 */
typedef struct { const char *chara; int control; int status; const char *cite; } Sh1NpcEnemyStateMapRow;
static const Sh1NpcEnemyStateMapRow k_npcEnemyStateMap[] = {
    /* Alessa — the bare-numeric case label class (alessa.c:155 `case 6:`
     * -> AlessaAnim_CrumpleLookUp/false = 6*2+0; alessa.h:48 the anim
     * idx, alessa.c:156 the write). */
    { "Alessa", 6, 12, "src/maps/common/characters/alessa.c:155-158 (case 6, AlessaAnim_CrumpleLookUp, false)" },
    /* GhostDoctor — the non-switch controller class (ghost_doctor.c:36-50
     * GhostDoctor_CoordRotationUpdate: the Still branch's one-shot write,
     * :41 = ANIM_STATUS(GhostDoctorAnim_1, false) = 1*2+0; the enum
     * ghost_doctor.h:9-14, the table's row 2). GhostDoctorControl_1 (the
     * other state) writes NO anim — the table's standing status owns it
     * (the honest no-row, same as the engine). */
    { "GhostDoctor", 0, 2, "src/maps/common/characters/ghost_doctor.c:36-47 (GhostDoctor_CoordRotationUpdate, GhostDoctorControl_Still)" },
    /* MonsterCybil — the numeric-anim-arg class (the control switch at
     * monster_cybil.c:501, func_800D8D7C; each case's direct
     * Model_AnimStatus*Set(model, <animIdx>, <active>) — the packed
     * status = animIdx*2+active, model.h:144-151). Control None/1/2/3 are
     * the DELEGATED-AI class (func_800D9AB4/func_800DA9C8's own sub-state
     * machines write the anim by their AI logic — no static row, the same
     * honest no-map the engine's runtime AI owns). */
    { "MonsterCybil", 4,  9, "src/maps/common/characters/monster_cybil.c:511-515 (case 4, animIdx 4, true)" },
    { "MonsterCybil", 5, 29, "src/maps/common/characters/monster_cybil.c:540-547 (case 5, animIdx 14, true)" },
    { "MonsterCybil", 6, 30, "src/maps/common/characters/monster_cybil.c:552-559 (case 6, animIdx 15, false)" },
    { "MonsterCybil", 7, 33, "src/maps/common/characters/monster_cybil.c:629-636 (case 7, animIdx 16, true)" },
    { "MonsterCybil", 8, 35, "src/maps/common/characters/monster_cybil.c:639-646 (case 8, animIdx 17, true)" },
    { "MonsterCybil", 9, 41, "src/maps/common/characters/monster_cybil.c:579-586 (case 9, animIdx 20, true)" },
    { "MonsterCybil", 10, 37, "src/maps/common/characters/monster_cybil.c:591-598 (case 10, animIdx 18, true)" },
    { "MonsterCybil", 11, 39, "src/maps/common/characters/monster_cybil.c:612-619 (case 11, animIdx 19, true)" },
    { "MonsterCybil", 12, 43, "src/maps/common/characters/monster_cybil.c:571-573 (case 12, animIdx 21, true)" },
    /* Incubus — W207 (the spawnmap/twin salvage): THE HELPER-DISPATCH
     * class — the generator's filter gaps this controller twice: the
     * control switch (func_800DEC74, incubus.c:855-906) routes every
     * case to a HELPER fn, and the helpers write `model.anim.status =
     * ANIM_STATUS(IncubusAnim_N, active)` DIRECTLY (incubus.c:214/:227/
     * :277/:286 — not the Model_AnimStatusSet call form the ANIM_CALL
     * regex matches). The rows are the entry writes — each helper's
     * `stateStep == 0` one-shot (the engine's case-entry gate,
     * model.h:145-152), consumed the same tick the control state lands:
     * Incubus_Update runs the dispatch AFTER Init on the SAME first
     * tick (incubus.c:1036-1061 — the Init gate at :1038-1040 arms the
     * controlState from the armed stateStep at :103-113, then the
     * dispatch :1045 runs). The walk sites that reach them: the
     * controller-arm rows (#1087) — func_800DD9B0 -> Control_2 (the
     * intro, map7_s03_3.c:5416/:6507), func_800DD9F8 -> Control_3 (the
     * writhe, :6648); Control_4/5 are the writhe's own tail
     * (func_800DDDD8's anim-hit advance at incubus.c:264-268 hands 4
     * -> 5) and the fight's bolt stance. Status = ANIM_STATUS(idx<<1|
     * active) (anim.h:50-51; IncubusAnim_1/2/4 = 1/2/4, incubus.h:26-31). */
    { "Incubus", 2, 2, "src/maps/common/characters/incubus.c:210-217 (IncubusControl_2 -> func_800DDDB0, ANIM_STATUS(IncubusAnim_1, false) = 1*2+0, the intro anim)" },
    { "Incubus", 3, 4, "src/maps/common/characters/incubus.c:219-231 (IncubusControl_3 -> func_800DDDD8, ANIM_STATUS(IncubusAnim_2, false) = 2*2+0, the writhe)" },
    { "Incubus", 4, 8, "src/maps/common/characters/incubus.c:273-280 (IncubusControl_4 -> func_800DDEEC, ANIM_STATUS(IncubusAnim_4, false) = 4*2+0)" },
    { "Incubus", 5, 8, "src/maps/common/characters/incubus.c:282-289 (IncubusControl_5 -> func_800DDF14, ANIM_STATUS(IncubusAnim_4, false) = 4*2+0)" },
    /* Incubus 12/13 (the death states, func_800DEBA8 :815-840 and
     * func_800DEC38 :842-853) are GUARDED writes — `stateStep == 0 &&
     * anim.status != ANIM_STATUS(IncubusAnim_3, true)` (:819-824/:844-
     * 849): the write is conditional on the anim HISTORY, not the entry
     * one-shot a static table expresses; they stay rows-off (the
     * fight-side damage law reaches them, never a walk row). Incubus 1
     * (idle, incubus.c:859-860 — the bare break), 10 (the fight start,
     * func_800DEA54 :760-767 writes no anim), 11 (the wait,
     * func_800DEAF4 :785-813) and the attack machines 6/7/8
     * (func_800DDF3C/func_800DE2A4/func_800DE68C) write NO anim — the
     * honest no-map, like the engine's own runtime. */
    /* MonsterIncubator — W207: THE HONEST NO-MAP (zero rows, the file's
     * own census): monster_incubator.c's ONLY anim-status write is Init's
     * Chara_AnimSet(ANIM_STATUS(MonsterIncubatorAnim_2, false), 115) at
     * :468 (the spawn seed — the boss-seeds front's own row, PR #1082);
     * the dispatch func_800E05DC (:848-875) routes Control 1 (idle, the
     * case-1 break :872-873), 2 (the wait, func_800E0528 :819-846), 3
     * (the attack, func_800DFF60 :585-817), 4 (the rise, func_800DFEF0
     * :554-567 — WAITS for the anim-link chain to reach Anim_4 at :562,
     * writes nothing), 5/6 (func_800DFF28/func_800DFF44, the stateStep++
     * only) — NONE writes an anim status. A post-swap MAR SetState
     * therefore lands the control word and changes NO anim: the engine's
     * god keeps the Init's Anim_2 float (the port's print-only no-map is
     * the same law). The twin-swap resolution (sh1_dms.c's
     * sem_setstate_apply) routes the Chara_Incubator slot's consult here
     * when the monster twin is armed (map7_s03_3.c:8092-8100). */
};
#define K_NPC_ENEMY_STATE_MAP_N ((int)(sizeof(k_npcEnemyStateMap)/sizeof(k_npcEnemyStateMap[0])))
