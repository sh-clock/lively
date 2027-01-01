/* sh1_anm.h — THE ANM RUNTIME'S PUBLIC API (the sh1_dms.c driver face).
 *
 * W134-A3 (runtime half): the header exists so the driver (sh1_dms.c) and
 * the boot (sh1_main.c) wire the alias-ANM + finale-swap surface through
 * ONE declared face instead of the scattered local `extern` declarations
 * (sh1_dms.c:738/:829-849 — replace those with #include "sh1_anm.h"
 * at the primary's wiring pass; sh1_anm.c itself includes this header so
 * every definition is signature-checked against it at build time).
 *
 * THE LAWS (the A3 ground truth, PoC/docs/cutscene_map/A3_anm_chara.md):
 *   RC-2 — the host chara GLBs fold the per-chara variant ANM rows
 *          (EndingCybil=SBL2/EndingDahlia=DA2/EndingKaufmann=KAU2 —
 *          chara_file_infos.c:35/:39/:47) as extras.chara.aliasAnms[]
 *          payloads + the charaIds row metadata; the runtime decodes EVERY
 *          entry into its own ANM parse and stages the rows as their own
 *          AnmChara-registry identity (the name-keyed lookup binds their
 *          own anim-info tables — EndingCybil 64 / EndingDahlia 52 /
 *          EndingKaufmann 46 rows in src/sh1_anm_npc_infos.h).
 *   RC-1 — the finale's runtime rewrite of CHARA_FILE_INFOS[...].animFileIdx
 *          to the four *_LAST.ANM files (func_800E94C0,
 *          map7_s03_3.c:8106-8117: EndingCybil->SBL_LAST,
 *          BloodyIncubator->BAR_LAST, EndingKaufmann->KAU_LAST,
 *          Incubator->MAR_LAST; the restore is func_800E94F4 :8122-8140)
 *          is sh1_anm_chara_anim_file_swap()/..._restore() below: the
 *          per-instance "current ANM set" pointer is the indirection the
 *          engine's CHARA_FILE_INFOS[.animFileIdx] read models.
 *   RC-5 — the NPC SetState write seeds anim.time = Q12(row kfStart)
 *          (Model_AnimStatusKeyframeSet, model.h:129-136 — the fc48 law,
 *          player_control.c:8852-8886) on every table-resolved set path,
 *          primary or alias/LAST.
 */
#ifndef SH1_ANM_H
#define SH1_ANM_H

#include <stdint.h>

/* ---- the name-keyed SetState/playback surface (the driver's face) ---- */
void sh1_anm_npc_set_status(const char *charaName, int packedStatus);
/* W160-F6: ModelAnim_StatusIncrement — anim.status++ only (no time seed) */
void sh1_anm_npc_status_increment(const char *charaName);
/* W174: ModelAnim_StatusDecrement — anim.status-- only (no time seed) */
void sh1_anm_npc_status_decrement(const char *charaName);
int  sh1_anm_npc_playback_end(const char *charaName);
int  sh1_anm_npc_rebind(const char *from, const char *to);
void sh1_anm_player_set_status(int packedStatus);
/* W190: Player_AnimLock/Unlock — AnimFlag_Unlocked cleared/set on both
 * halves (player.c:636-649; the timestep gate anim.c:17-29). */
void sh1_anm_player_set_unlocked(int set);
int  sh1_anm_player_playback_end(void);
/* W219-A1: the current player anim keyframe (the model's own read the
 * engine's case bodies poll — map6_s04_2.c:2349). */
int  sh1_anm_player_keyframe(void);
/* W187: the hero's OWN anim clock — the engine's
 * g_Cutscene_Timer = PLAYER_CHARA().model.anim.time -
 * Q12(Player_AnimGetSomething()) (map7_s02_2.c:1489; Player_AnimGetSomething
 * = HARRY_BASE_ANIM_INFOS[status].startKeyframeIdx, player_control.c:
 * 8561-8564). 1 = a player instance is staged (the Q12 clock + the LIVE
 * status's ACTIVE bit); 0 = none. */
int  sh1_anm_player_anim_clock_q12(int32_t *outClockQ12,
                                   int *outStatusActiveBit);
int  sh1_anm_player_map_load_glb(const char *name, int baseKf);
int  sh1_anm_player_map_table_arm_only(const char *mapAnmFile);   /* W203-A */
void sh1_anm_player_map_clip_served(const char *mapAnmFile, int status);
const char *sh1_anm_dms_chara_name(const char *dmsName);
const char *sh1_anm_dms_glb_stem(const char *dmsName);
const char *sh1_anm_chara_glb_stem(const char *charaName);
int  sh1_chara_inst_list(int maxOut, int32_t posQ12[][3], int *charaIds);
int  sh1_anm_player_bone_world(int boneIdx, int32_t outR[9], int32_t outT[3]);
int  sh1_anm_player_anim_status(int *outLower);
/* W181-S5: the PLAYER instance's current engine-frame TRS — the
 * PLAYER_CHARA().position/.rotation reads of WorldGfx_CloseRangeChunksInit
 * (draw.c:327-342/:386-391). 0 = no player instance staged (free-roam). */
int  sh1_anm_player_pos(int32_t outPosQ12[3], int32_t outRotQ312[3]);
void sh1_anm_vert_dump_open(const char *path);

/* ---- W135-A3: the WEAPON ANM region (statuses 56..75, kf 568..675) ------
 * GameFs_WeaponInfoUpdate's twin (player_control.c:8306-8468): arms the
 * named weapon's 20 HARRY_WEAPON_ANIM_INFOS rows into
 * HARRY_BASE_ANIM_INFOS[56..75] (the copy law :8409-8412) and reads its
 * HB_WEP file's raw keyframes into the FS_BUFFER_12 mirror (the wepBuf,
 * global kf 568 — the Fs_QueueStartRead sites :8427-8464). The name
 * accepts the AttackType enum name ("Handgun"/"AttackType_Handgun"), the
 * HB_WEP file ("HB_WEP4.ANM") or the bare stem ("HB_WEP4"); the bytes
 * resolve GLB-first from the player chara GLB's extras.chara.mapAnims
 * (the same W127 order the map loader uses). Returns 1 = armed+loaded,
 * 0 = the loud reject. NO cutscene driver fires these statuses (the A3
 * census) — the twin is the port's arming surface (the CLI --anm-weapon,
 * sh1_main.c) until a driver row exists. */
int  sh1_anm_player_weapon_load_glb(const char *name);

/* ---- W134-A3 RC-2: the alias-ANM staging queries ---------------------- */

/* 1 = the (charaName, anmStem) alias set is staged on a live chara — the
 * alias decode proof (the extras.chara.aliasAnms payload parsed into its
 * own Sh1Anm). anmStem names the FILE ("SBL2" or "SBL2.ANM" — the .ANM
 * suffix is optional, case-insensitive). 0 = no such set (never staged,
 * or staged under another chara name — the reject, not a crash). */
int  sh1_anm_chara_alias_staged(const char *charaName, const char *anmStem);

/* the chara row's CURRENTLY-resolved ANM file ("SBL2.ANM" / "SBL_LAST.ANM"
 * / the row's static file) — the CHARA_FILE_INFOS[charaId].animFileIdx read
 * the engine's load chain walks (fs_queue.c:102-112). NULL = no staged
 * chara/row of that name. The string is owned by the registry (valid until
 * the next swap/restore or shutdown). */
const char *sh1_anm_chara_anim_file_current(const char *charaName);

/* ---- W134-A3 RC-1: the finale's runtime animFileIdx swap -------------- */

/* func_800E94C0 (map7_s03_3.c:8106-8117): rewrites the resolved anim set
 * for charaName's row to the named alias set (the engine's four rows:
 * EndingCybil->SBL_LAST, BloodyIncubator->BAR_LAST, EndingKaufmann->
 * KAU_LAST, Incubator->MAR_LAST). Every live instance of that row is
 * re-pointed (its "current ANM set") so its SUBSEQUENT SetState decodes
 * from the named file's keyframes, and the row's resolution stays swapped
 * until sh1_anm_chara_anim_file_restore(). Returns 1 = swapped, 0 = the
 * loud reject (no staged row of that name / no staged set of that stem —
 * the aliasAnms payload carries none). */
int  sh1_anm_chara_anim_file_swap(const char *charaName, const char *anmStem);

/* func_800E94F4 (map7_s03_3.c:8122-8140): restores every swapped row to
 * its static animFileIdx file (SBL2/BAR/KAU2/MAR...) — the engine restores
 * the four rows in one call; live instances re-point back with it (the
 * port's synchronous form — the engine's own FS queue loads inside the
 * 94C0..94F4 window; a driver wanting the baked-LAST slot past a restore
 * wires the swap AFTER the Chara_Load-step rebind instead). */
void sh1_anm_chara_anim_file_restore(void);

/* ---- W135-A5: the slot spawn's row-keyed instance staging -------------- */

/* func_800E9444 (map7_s03_3.c:8078-8085) — the god-birth's SLOT SPAWN
 * (bzero + model.charaId = the row + AnimFlag_Visible): the engine's
 * renderer walks the NPC array and draws the slot's charaId through the
 * REGISTERED model (npc_main.c:364 WorldGfx_CharaDraw); the port's
 * renderer walks the instance list, so the spawn stages the chara's
 * IDENTITY ROW on a live instance of the row's HOST (the incubator.c
 * controller form: the spawn -> the model bind -> the SetState -> the
 * swap rebind).  A charaName that IS its host's primary is already
 * staged (the same-ILM class); an alias-row name (Incubator/Ending*)
 * takes the row-keyed rebind (sh1_anm_npc_rebind's same-host branch:
 * the identity row + the current ANM set re-pointed, the zeroed spawn
 * state).  Returns 1 = the row's instance is live, 0 = the loud
 * refusal (no staged chara row / no live host instance). */
int  sh1_anm_chara_slot_spawn(const char *charaName);
/* W207 (the spawnmap/twin salvage): THE CONTROLLER TWIN STATE — the
 * engine's charaUpdateFuncs[Chara_Incubator] entry (charaId 36, MAR.ILM
 * — the same model on both ending paths). func_800E9498() writes
 * MonsterIncubator_Update (map7_s03_3.c:8092-8095), func_800E94AC()
 * writes Incubator_Update (:8097-8100); the dispatch-table default is
 * the incubator twin (map7_s03/header.c:152). The walk side (sh1_dms.c's
 * sem_ctrltwin_apply) fires the swap at the engine's own sites and
 * carries the same bit here — the twin picks WHICH controller's law
 * answers for the Chara_Incubator slot (the walk's SetState resolution
 * consults it through sh1_dms.c's sem_setstate_apply; the 9444 spawn
 * seed consult is the boss-seeds front's own seam, PR #1082). */
void sh1_anm_incubator_twin_set(int monsterTwin);
/* W188: the Chara_Spawn position law (spawn.c:111-115): the slot write
 * (the _at form calls sh1_anm_chara_slot_spawn) + posX/posZ/rotY on the
 * row's instances -- the floor via the room-plane datum (the
 * Collision_SurfaceGet substitute, the charaSpawn fallback's own law). */
int  sh1_anm_chara_slot_spawn_at(const char *charaName, int32_t xQ12,
                                 int32_t zQ12, int32_t rotYQ312);
/* W159: THE DESPAWN — Chara_ModelCharaIdClear (spawn.c:139) and
 * func_800E9490 (map7_s03_3.c:8089) are both the single write
 * `chara->model.charaId = Chara_None;`, and Chara_None is what removes
 * the character: Game_NpcUpdate's per-NPC loop continues past such a slot
 * (npc_main.c:256-260) so its charaUpdateFunc never runs (no animation
 * advance) and WorldGfx_CharaDraw never draws it (npc_main.c:362-364).
 * slot_despawn() sets the instance flag; chara_is_despawned() is the
 * name-keyed query; item_despawned() is the render item's gate. */
int  sh1_anm_chara_slot_despawn(const char *charaName);
int  sh1_anm_chara_is_despawned(const char *charaName);
int  sh1_anm_item_despawned(int vbase);
/* W187: THE Chara_Spawn PAYLOAD LAW (spawn.c:35-127) — the kind-0 walk
 * row's engine writes the port used to drop. spawn_pending(): the boot's
 * staged instances of a chara with a kind-0 spawn row start despawned
 * (the engine's NPC slot is Chara_None until Chara_Spawn —
 * npc_main.c:256-260) and the row's fire (sh1_anm_chara_slot_spawn's
 * W170 despawn-undo) makes them live. spawn_place(): the row's
 * position/rotation (spawn.c:107-113, x/z q19_12 + rotY q3_12; vy from
 * the port's g_mapdataPlaneY floor datum) + the CONTROLLER SEED ANIM
 * (spawn.c:96's model.stateStep -> the chara's own first-tick law —
 * Stalker-family/Bloodsucker stateStep 17, the Parasite/MonsterCybil/Cat
 * init forms; see ANM_SPAWN_SEEDS in sh1_anm.c for the verbatim cites).
 * hasPos 0 = a non-literal driver argument (NURSE2's
 * PLAYER_CHARA().position.vx class) — the TRS write is skipped, the seed
 * anim still applies. */
void sh1_anm_chara_spawn_pending(const char *charaName);
void sh1_anm_chara_spawn_place(const char *charaName, int hasPos,
                               int32_t xQ12, int32_t zQ12,
                               int32_t rotYQ312, int stateStep);
/* W205: THE 9444 CONTROLLER SEED (func_800E9444, map7_s03_3.c:8078-8085) —
 * the zeroed-slot spawn class's anim seed, the chara's OWN controller Init's
 * first-tick write (incubus.c:115 / monster_incubator.c:468 /
 * little_incubus.c:16 — the W201-ENEMY audit's PR-1). charaName selects the
 * WRITE TARGET (the spawn row's own chara — the alias-row instances the
 * slot spawn's re-bind took); controllerName selects the ANM_SPAWN_SEEDS
 * row (the controller charaUpdateFuncs actually runs at the spawn — the
 * chain's case-8 else branch passes "MonsterIncubator" for the god because
 * func_800E9498 swaps the slot's controller in the same case body,
 * map7_s03_3.c:5453-5454; the walk/embed fires pass the chara's own name).
 * stateStep: the 9444 bzero always passes 0 — the -1 (stateStep-agnostic)
 * rows match (the Init's seed is stateStep-unconditional). */
void sh1_anm_chara_spawn_seed(const char *charaName,
                              const char *controllerName, int stateStep);
/* W179: THE REGISTERED-MODEL TRANSPARENCY — WorldGfx_CharaModel
 * TransparentSet/CharaModelMaterialSet's port twin (draw.c:1034-1070 /
 * :1072-1079). transparent_set: the whole-model semi-transparency state
 * (-1 never touched / 0 false / 1 true — see AnmChara.transpState);
 * blend_mode_set: the ONE MaterialSet ABR write (0 Average / 1
 * Additive / 2 Subtractive); transparent_clear: the map-exit reset
 * (sem_end); item_transparent / item_abr_override: the render item's
 * owning-chara state (the timerC6 lookup pattern). */
void sh1_anm_chara_transparent_set(const char *charaName, int state);
void sh1_anm_chara_blend_mode_set(const char *charaName, int abr);
void sh1_anm_transparent_clear(void);
int  sh1_anm_transparent_active(void);
int  sh1_anm_item_transparent(int vbase);
int  sh1_anm_item_abr_override(int vbase);

#endif /* SH1_ANM_H */
