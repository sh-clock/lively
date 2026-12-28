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
 *   SdUtKeyOnV             smf_snd.c:1371-1537  the VAG address law
 *                          (the size-table prefix sum * 8, :1428-1439),
 *                          the ADSR pair verbatim (:1443-1446), the
 *                          pan/mvol volume chain (:1469-1501),
 *                          Note2Pitch (:1512)
 *   Sfx_DistanceAttenuatedVolumeGet  sfx.c:98-149  the 2^-x dual
 *                          distance attenuation
 *
 * THE WIRING POINT (the primary's side — sh1_dms.c is NOT touched by
 * W134-A9 by contract): the cutscene walk's SD_Call dispatch
 * (src/sh1_dms.c sem_enter_step, the "[cutscene] step %d: SD_Call(%d)"
 * site) routes the task through sh1_audio_sd_call(task) — the twin
 * carries the engine's WHOLE task map (W153-A, sd_call.c:105-149): the
 * high-byte category switch with the raw BranchCTRL tasks 1/2/3/4/
 * 16/17/18/19/20/21/22/23 (the fall-through chains verbatim, sd_call.
 * c:194-262), the [768,1279] channel-set family, the SFX play family
 * [1280,1791], the stop family [1792,2303] (the target sfxId =
 * task - 0x200), the last-sfx stop [2816,3327], and the XA play
 * family [4096,5887] ONLY — a task > 5887 is the engine's own SILENT
 * no-op (no default arm, sd_call.c:148).
 * A bank that is not loaded REJECTS with a print (the engine's own
 * failed-task form — never a crash).
 */

#ifndef SH1_AUDIO_SFX_H
#define SH1_AUDIO_SFX_H

/* ---- THE SFX PLAY FAMILY (Sd_SfxPlay, sd_call.c:406-500) ------------
 * sh1_audio_sfx_play: the SD_Call form. Returns the voices fired (the
 * engine returns the key-on voice index; the port fires EVERY tone of
 * the program whose key range covers the note — the ALL-TONES-IN-RANGE
 * law, smf_snd.c:1250-1257 — so the count is the faithful form).
 *   sfxId    1281..1699 (1280 = Sfx_Base, NO_VALUE; the 420-row table)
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
 *   x,y,z  the camera(listener)-relative offset (soundPos - camPos,
 *          vc_util.c:378-380); the port uses |offset| and its direction
 *          directly (the engine's camera-to-player term collapses to
 *          its own >= Q12(1.0) clamp — the source term carries the law) */
int sh1_audio_sfx_play_at(int sfxId, int volQ8, double x, double y, double z);

/* W155: Sfx_WithFlagsPlay(sfxId, &pos, vol, flags) (sfx.c:151-204) in the
 * cutscene's own domain. The engine's TWO listeners differ:
 *   * the distance attenuation is SOURCE-to-PLAYER (sfx.c:122-126:
 *     `offset = PLAYER_CHARA().position - pos`), gated by the
 *     camera-to-player curve (sfx.c:106-119, `camPos - playerPos`);
 *   * the stereo balance is SOURCE-to-CAMERA (sfx.c:168 ->
 *     Vc_StereoBalanceGet(pos), vc_util.c:377-380: `pos - camPos`).
 * So the source position alone is not enough — pass all three. The
 * SfxFlag bitmask follows sfx.h:9-12 (Mono 1, NoDistAtten 2,
 * UpdateAttribs 4). */
int sh1_audio_sfx_play_at_world(int sfxId, int volQ8,
                                double sx, double sy, double sz,
                                double px, double py, double pz,
                                double cx, double cy, double cz,
                                int flags);

/* W197/FOOTSTEP: Sfx_WithPitchPlay(sfxId, &pos, vol, pitch) (sfx.c:206-238)
 * — the Npc_FootstepSoundPlay family's fire.  The engine chain:
 * Sfx_WithPitchPlay -> Sd_SfxWithPitchPlay (sd_call.c:594-651 — the
 * DIRECT-tone SdUtKeyOn dispatch: note += (s8)((pitch*5)/127), the
 * pitch>0 ? ABS(pitch*5)%127 : 127-(ABS(pitch*5)%127) fine form) ->
 * SdUtKeyOn (smf_snd.c:1539-1581, the 2-pass voice allocation) ->
 * SdUtKeyOnV (the direct index + the VAG address law + Note2Pitch).
 * The attenuation/pan laws are Sfx_DistanceAttenuatedVolumeGet +
 * Vc_StereoBalanceGet exactly as the WithFlags twin above. */
int sh1_audio_sfx_pitch_play_at_world(int sfxId, int volQ8,
                                      double sx, double sy, double sz,
                                      double px, double py, double pz,
                                      double cx, double cy, double cz,
                                      int pitch);

/* W136-T3: the pan law's listener basis — the view matrix's FIRST
 * COLUMN (the camera right axis; Vc_StereoBalanceGet's own input,
 * vc_util.c:384-385). The audio module's fire sites carry the
 * camera-relative offset, so the pan needs only this column; staging
 * it arms the pan law (an un-staged basis keeps the mono default —
 * the engine's own form at vc_util.c:371-374). Since W171 the camera
 * side stages it per tick at the engine's vwSetViewInfoDirectMatrix
 * push point (vc_set_data_to_vw_system, sh1_vcam.c — vc_main.c:2904/
 * :2926/:2930; the W80 cutscene compose twin in
 * sh1_playback_selfview.c); this setter remains the staging surface
 * (and the FOGPOC_SFXVIEW test override). */
void sh1_audio_sfx_listener_view(double colX, double colY, double colZ);

/* ---- THE STOP FAMILY ------------------------------------------------ */
/* Sd_SfxStopStep (sd_call.c:663-678 -> SdVoKeyOff): releases the voices
 * bound to the sfxId (the port records the fired binds — the twin of
 * g_Sd_AudioPlayingIdxList, sd_call.c:477-484). */
void sh1_audio_sfx_stop(int sfxId);

/* Sd_LastSfxStop (sd_call.c:653-656 = SdUtKeyOffV(23)): releases the
 * RADIO-STATIC reserved voice (Sfx_RadioStaticLoop 1322; the special-case
 * key-on at sd_call.c:463-469 binds voice 23), NOT the last fired sfx. */
void sh1_audio_sfx_stop_last(void);

/* Sd_AllSfxWithRRStop (sd_call.c:690-698): keys off every SPU voice —
 * the port's pool twin over every playing voice EXCEPT the serial-XA
 * dialogue lines (the engine's XA rides the CD serial input, not an
 * SPU voice — the distinction is exact). */
void sh1_audio_sfx_stop_all(void);

/* ---- THE SD_Call TASK MAP TWIN (sd_call.c:105-149) -------------------
 * One surface for the walk / the harness / any future caller; see the
 * banner for the task families it carries. W153-A: the map is COMPLETE —
 * the engine's own high-byte category switch (sd_call.c:108): case 0 ->
 * SD_BranchCTRL (the raw tasks 1/2/3/4/16/17/18/19/20/21/22/23, the
 * fall-through chains verbatim), case 3/4 -> the [768,1279] channel-set
 * family (sh1_bgm_setup_midi_channels), case 5/6 / 7/8 / 11/12 -> the
 * SFX play/stop/last-stop families, and case 16..22 -> the XA play
 * family [4096,5887] ONLY. > 5887: the engine's own silent no-op (no
 * default arm, sd_call.c:148). The BGM rows route to sh1_bgm.c's own
 * laws (W135-A7 + the W153-A block); the load families ([32,72) KDT,
 * [160,245) VAB) are the PoC's staged-payload arm's own surface. */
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
 * TION time. The eager speaker pass pulls the corpus scan at the room/
 * cutscene BOOT (the A4 root-cause-D 266 MB re-scan freeze/OOM family);
 * the fire-time scan remains for a genuine payload gap (W128-F).
 * Returns the seconds (0.0 when the line is data-only/absent — no
 * production consumer yet; the walk's ~J gate remains). */
double sh1_audio_dialogue_xa_length(int sfxId);

/* The existing W122 dialogue surface (declared here for the one-header
 * contract; defined in sh1_audio.c): the XA one-stream play/stop pair. */
int sh1_audio_dialogue_xa_fire(int sfxId);
void sh1_audio_dialogue_xa_stop(void);

/* W166: THE Sd_AudioStreamingCheck TWIN (sd_call.c:151-186) — the
 * engine's exact per-tick ladder, driven by the XA task-pool timeline
 * (the xaAudioIdx sync-set at the fire :840, the queued stop task's
 * Cleanup clearing it :1127, the load walk's EnableAudio re-setting it
 * :968). The returned class:
 *   0 = None            (the pool idle, no pending task)
 *   1 = XaPlaying       (xaAudioIdx != 0 — a line's fire..Cleanup window,
 *                        then its EnableAudio..end window)
 *   2 = XaLoadPending   (xaAudioIdx == 0, XaTaskPending — between the
 *                        stop Cleanup and the load's StartRead)
 *   3 = AudioTaskPending(idx == 0, no pending, a task still walks —
 *                        the load's StartRead..EnableAudio tail)
 * The engine's VabPlaying (a VAB/KDT load in flight) and XaLoading (the
 * preload walk, xaPreLoadState) are NOT modelled on the dialogue path
 * (no driver gate tests them; the documented deviation — the preload
 * twin is the follow-up). */
enum {
    SH1_XA_CHK_NONE = 0,
    SH1_XA_CHK_PLAYING = 1,
    SH1_XA_CHK_LOAD_PENDING = 2,
    SH1_XA_CHK_TASK_PENDING = 3
};
int sh1_audio_dialogue_xa_check(void);

/* W197-XABOOT: the dialogue XA drive's standing BOOT form — SD_Init's
 * own XA block (sd_call.c:306-380; volumeXa = 84 at :374). Called at
 * every fresh-session re-entry (cutscene_rewind: the K_R restart's W137
 * contract + the multi-shot loop's V47 contract) so the replay's walk
 * equals the fresh boot's — the first dialogue fire's stop walk queues
 * from the STANDING volumeXa (sd_call.c:838-842). */
void sh1_audio_dialogue_xa_boot_form(void);

/* ---- THE W155 LAZY-VOICE SCAN CONTROL ---------------------------------
 * --scan-all: force the UNFILTERED chara-GLB corpus sweep (the pre-W155
 * behavior on demand — the targeted scan is the default; the sweep stays
 * the automatic fallback whenever a needed id is not in the voice index
 * or is still missing after the targeted pass). */
void sh1_audio_scan_all_set(int on);


/* W203-B: Sd_SfxAttributesUpdate (sd_call.c:502-592) — the LIVE-voice
 * attribute write: the bind-table voice lookup (the no-op-if-not-playing
 * law), the key-on-latched base pitch + pitch*2, the inverted-attenuation
 * volume (vol=255 MUTE, vol=0 full), the stereo balance, the SPU-domain
 * mono gain + the pitch/rate writes. The UFO hum family's core. */
int sh1_audio_sfx_attributes_update(int sfxId, int balance, int vol,
                                     int pitch);

#endif /* SH1_AUDIO_SFX_H */
