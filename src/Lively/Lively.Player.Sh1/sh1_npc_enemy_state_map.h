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
};
#define K_NPC_ENEMY_STATE_MAP_N ((int)(sizeof(k_npcEnemyStateMap)/sizeof(k_npcEnemyStateMap[0])))
