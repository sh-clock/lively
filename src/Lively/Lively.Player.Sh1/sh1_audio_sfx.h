/* ==================================================================== */
/* sh1_audio_sfx.h — W134-A9: THE SFX RUNTIME DISPATCH API SURFACE        */
/* ==================================================================== */
/*
 * THE OWNER'S BUG: "sound effects are not here" + "Fix the sound effects
 * and voiceline production!" — the PoC retained the embedded VAB banks
 * (W118) but had NO runtime SFX dispatch: no SdVoKeyOn twin, so the ~420
 * SFX ids (doors, footsteps, weapons, one-shots, the cutscene sfxCalls)
 * never played. This header is the call surface sh1_audio.c now exposes
 * (the module itself: src/sh1_audio.c — the unity build's sh1_audio.c
 * includes this header, so the compiler enforces the signatures).
 *
 * THE ENGINE LAW (silent-hill-decomp, verbatim cites in sh1_audio.c):
 *   SD_Call(task)          sd_call.c:105-149    the task map
 *   Sd_SfxPlay             sd_call.c:406-500    sfxId-1280 ->
 *                          g_Vab_InfoTable[id] -> {type, prog, note,
 *                          volumeMin} -> the volume switch chains
 *   SdVoKeyOn              smf_snd.c:1217-1295  the ALL-TONES-IN-RANGE
 *                          walk + the first-SPU_OFF voice allocation
 *   SdUtKeyOnV             smf_snd.c:1371-1450  the VAG address law
 *                          (the size-table prefix sum * 8), the ADSR
 *                          pair verbatim, the pan/mvol volume chain,
 *                          Note2Pitch
 *   Sfx_DistanceAttenuatedVolumeGet  sfx.c:98-149  the 2^-x dual
 *                          distance attenuation
 *
 * THE WIRING POINT (the primary's side — sh1_dms.c is NOT touched by
 * W134-A9 by contract): the cutscene walk's SD_Call dispatch
 * (src/sh1_dms.c sem_enter_step, the "[cutscene] step %d: SD_Call(%d)"
 * site) routes the task through sh1_audio_sd_call(task) — the twin
 * carries the whole map: the XA stop task 19 + the XA play family
 * [4096,5887] (the W122 forms), the SFX play family [1280,1791], the
 * stop family [1792,2303] (the target sfxId = task - 0x200), the
 * last-sfx stop [2816,3327], the stop-all tasks 16/17.  A bank that is
 * not loaded REJECTS with a print (the engine's own failed-task form —
 * never a crash).
 */

#ifndef SH1_AUDIO_SFX_H
#define SH1_AUDIO_SFX_H

/* ---- THE SFX PLAY FAMILY (Sd_SfxPlay, sd_call.c:406-500) ------------
 * sh1_audio_sfx_play: the SD_Call form. Returns the voices fired (the
 * engine returns the key-on voice index; the port fires EVERY tone of
 * the program whose key range covers the note — the ALL-TONES-IN-RANGE
 * law, smf_snd.c:1250-1257 — so the count is the faithful form).
 *   sfxId    1280..1699 (Sfx_Base = 1280, sfx_ids.h:7; 420 rows)
 *   sdVol    Sd_SfxPlay's q0_8 attenuation arg — SUBTRACTED
 *            (targetVol = 127 + volumeMin; targetVol -= targetVol*sdVol/
 *            255 — sd_call.c:427-428; SD_Call passes 0)
 *   balance  the q0_7 stereo arg (0 = centered; the opposite channel
 *            loses (L*|balance|)>>7, sd_call.c:432-443) */
int sh1_audio_sfx_play(int sfxId, int sdVol, int balance);

/* The positional form (Sfx_WithFlagsPlay, sfx.c:151-204): the 2^-x dual
 * distance attenuation — camera-to-player beyond 2.5 units (÷10) ×
 * source-to-player beyond 6 units (÷4), sfx.c:98-149 — then the
 * ~adjVol u8 complement into Sd_SfxPlay's subtraction arg (sfx.c:202),
 * and the W136-T3 PAN law: Vc_StereoBalanceGet's balance (vc_util.c:
 * 361-388 — the normalize + the view-matrix first-column dot +
 * CLAMP(-127,127), Math_MultiplyMatrix math.h:137-140) feeds
 * Sd_SfxPlay's balance arg (sfx.c:168 -> :202).
 *   volQ8  the source volume in the engine's loudness domain
 *          (255 = 1.0; the SFX layer's own volume)
 *   x,y,z  the source position (the PoC's listener is the camera, so
 *          the engine's camera-to-player term collapses to its own
 *          >= Q12(1.0) clamp — the source term carries the law) */
int sh1_audio_sfx_play_at(int sfxId, int volQ8, double x, double y, double z);

/* W136-T3: the pan law's listener basis — the view matrix's FIRST
 * COLUMN (the camera right axis; Vc_StereoBalanceGet's own input,
 * vc_util.c:384-385). The audio module's fire sites carry the
 * camera-relative offset, so the pan needs only this column; staging
 * it arms the pan law (an un-staged basis keeps the mono default —
 * the engine's own form at vc_util.c:371-374). This is the future
 * wiring point for the vcam/render side (the game's vwGetViewCoord
 * twin). */
void sh1_audio_sfx_listener_view(double colX, double colY, double colZ);

/* ---- THE STOP FAMILY ------------------------------------------------ */
/* Sd_SfxStopStep (sd_call.c:663-678 -> SdVoKeyOff): releases the voices
 * bound to the sfxId (the port records the fired binds — the twin of
 * g_Sd_AudioPlayingIdxList, sd_call.c:477-484). */
void sh1_audio_sfx_stop(int sfxId);

/* Sd_LastSfxStop (sd_call.c:653-656 = SdUtKeyOffV(23)): stops the LAST
 * fired sfxId's binds (the radio-static reserved-voice form). */
void sh1_audio_sfx_stop_last(void);

/* Sd_AllSfxWithRRStop (sd_call.c:690-698): keys off every SPU voice —
 * the port's pool twin over every playing voice EXCEPT the serial-XA
 * dialogue lines (the engine's XA rides the CD serial input, not an
 * SPU voice — the distinction is exact). */
void sh1_audio_sfx_stop_all(void);

/* ---- THE SD_Call TASK MAP TWIN (sd_call.c:105-149) -------------------
 * One surface for the walk / the harness / any future caller; see the
 * banner for the task families it carries. Load/control/BGM families
 * are outside the SFX dispatch (the BGM lives in sh1_bgm.c). */
void sh1_audio_sd_call(int task);

/* ---- THE BGM CROSSFADE / NEW-SONG ROWS (W135-A6, bgm_utils.c) --------
 * The driver walk's Bgm_* rows: Bgm_CrossfadeToTrack (law 0, the
 * mute-request + SD_Call(23) fade-then-switch law) and Bgm_NewSongPlay
 * (law 1, the immediate Sd_BgmSet). The engine's own already-active
 * branch (Sd_ActiveBgmCheck, song_control.c:0x800358A8) fires nothing
 * when the target IS the armed song; the target's payload rides the
 * room GLB's audio.cutscenes[NAME].crossfades[] rows (the ripper-
 * resolved KDT event stream, staged into sh1_bgm's pending slot at the
 * cutscene ARM); a row whose payload is not staged fires as the
 * trace-only event (the data-only contract). */
void sh1_audio_bgm_track_switch(const char *track, int law);

/* ---- THE VOICELINE PRODUCTION FIX (the page-gate law) ----------------
 * The decoded payload's duration — frames/rate, populated at REGISTRA-
 * TION time (never lazily mid-cutscene: the eager speaker pass pulls
 * the corpus scan at the room/cutscene BOOT — the A4 root-cause-D
 * 266 MB re-scan freeze/OOM family). Returns the seconds (0.0 when the
 * line is data-only/absent — the caller's gate treats 0 as "no length
 * evidence: keep the extracted ~J seconds"). */
double sh1_audio_dialogue_xa_length(int sfxId);

/* The existing W122 dialogue surface (declared here for the one-header
 * contract; defined in sh1_audio.c): the XA one-stream play/stop pair. */
int sh1_audio_dialogue_xa_fire(int sfxId);
void sh1_audio_dialogue_xa_stop(void);

#endif /* SH1_AUDIO_SFX_H */
