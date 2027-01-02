/* sh1_bgm.c — the KDT BGM playback sequencer (W99-G: schema w99-bgm-1)
 *
 * THE CONTRACT (the ripper's emission, tools/ipd2gltf.py:3950-3955 —
 * _room_bgm, tools/ipd2gltf.py:3950-4240; the event stream = kdt_bgm.py
 * render_events, tools/kdt_bgm.py:1006-1071):
 *   extras.SH1X.audio.bgm = {
 *     schema: "w99-bgm-1",
 *     src:  { kdt, vab, task, bgmCmd, bgmIdx, kdtRow, vabRow,
 *             division, tracks, tickLaw, chain, citations,
 *             loop: { startTick, endTick, count } },
 *     events: [ { track, tick, time, type, channel, note, vel, prog,
 *                voices: [ { vag, tone, center, shift, keyRange,
 *                            toneVol, pan, adsr, pitch, sampleRate,
 *                            rateLaw, vagBytes } ] } ] }
 *
 * events: the timed KDT walk. "time" is the ABSOLUTE second of the tick
 * on the tempo timeline — the 60*10*tempo2/256 Hz law (kdt_bgm.py
 * tick_time; smf_main.c:131-157 x10-per-vsync + the tempo2 integration,
 * smf_mid.c:873-887; default tempo2 = 104 = 243.75 Hz, smf_mid.c:827).
 * This player CONSUMES the emitted times — it never re-derives them.
 * "type": "noteOn" (carries voices[] — the per-note resolved VAG tones,
 * the SdVoKeyOn every-tone law, smf_snd.c:1250-1257, resolved by the
 * ripper's tones_for_note), "noteOff"/"keyOff" (the key-off pair), and
 * the data-only kinds (controlChange — incl. the NRPN loop markers,
 * tempo, programChange, pitchBend, midiChannel, endOfTrack). The current
 * ripper emits events in track/file order; the scheduler's monotone
 * one-pass walk requires time order, so parse stable-sorts by time
 * (ties keep file order — the engine's track order).
 *
 * THE PLAYBACK LAWS (every constant cited at its use site):
 *   - the ADPCM decode is the DuckStation SPU::Voice::DecodeBlock port
 *     the ripper itself uses (ipd2gltf.py:3194-3221) — byte-equivalent
 *     by construction (the FOGPOC_BGMDUMP harness proves it against the
 *     Python on the real VAB data).
 *   - the gain: (vel/127)*(toneVol/127)*(1/32) — the documented player
 *     simplification of the key_on volume law (smf_io.c:1148-1151:
 *     volume_calc * the seq mvol >> 7) with the BGM layer-volume cap
 *     (bgm_update.c:260-264): the engine cap is Q12(0.0312f) = 127/4096
 *     (0.031006; fixed_point.h TO_FIXED truncation); the documented
 *     player/ripper simplification uses 1/32 (0.03125) — +0.79%
 *     (0.07 dB), sub-audible — the same law tools/kdt_bgm.py render_wav
 *     documents (kdt_bgm.py:1096-1098/:1122).
 *   - 24 live voices, oldest-steal (the documented deviation from the
 *     engine's drop — PORT smf_port[24], smf_io.c:14; voice_check's
 *     4-pass DROP law, smf_io.c:818-879/:1036-1043).
 *   - the loop: the NRPN marker wrap (smf_mid.c:438-476 + the jump at
 *     smf_mid.c:931-973): play to the end marker's time, jump the
 *     clock to the start marker's time, rewind the cursor past the
 *     song head; loop_count 127 = infinite (smf_mid.c:939-953). A
 *     10-minute wall-clock viewer cap (BGM_SESSION_CAP) stops the
 *     session — the documented viewer convenience.
 *   - the mix: the W110 SPU output stage — the same pitch-counter walk
 *     as the bed's mix_frame_at (sh1_audio.c: the SPU::Voice::Interpolate
 *     4-tap Gaussian, swanstation spu.c:607-614 (the table :242), + the
 *     counter law spu.c:665-676), ADDITIVE onto the caller's per-frame int
 *     ACCUMULATOR (the bed owns the zero-init; the integrator sums
 *     bed + BGM and saturates ONCE — the DAC Clamp16 law, spu.c:1112-1113).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ==================================================================== */
/* the unity seam (the sh1_audio.c:103-110 pattern)                   */
/* ==================================================================== */
/* This TU is a unity-build fragment: fog_poc.c includes sh1_json.c (the
 * JValue parser + accessors) and sh1_scene.c (sh_b64_decode) BEFORE this
 * file, so the helpers are same-TU statics. The re-typedef of JValue
 * below is the identical-typedef form (C11 6.7.3p3; cc/gcc/clang accept
 * it in c99 mode too): COMPLETE in the unity, INCOMPLETE standalone.
 * W109: the layer-law parse reads ARRAY ELEMENT VALUE NODES directly
 * (el->type / el->num — the int-array rows have no keys for the
 * object-keyed accessors), the sh1_camdat.c:429-439 value-node precedent
 * — which REQUIRES the sh1_json.c-before-sh1_bgm.c include order the
 * unity already guarantees (fog_poc.c:31 before :44). A standalone .o
 * compile of this TU without that order breaks on the incomplete type
 * (documented; the Makefile builds the unity only — no per-TU check
 * exists, same as sh1_camdat.c).                                      */
typedef struct JValue JValue;
extern const JValue *jget(const JValue *obj, const char *key);
extern const JValue *jarr(const JValue *obj, const char *key);
extern const JValue *jat(const JValue *arr, int i);
extern int jcount(const JValue *arr);
extern double jnum(const JValue *obj, const char *key, double def);
extern int jint(const JValue *obj, const char *key, int def);
extern const char *jstr(const JValue *obj, const char *key, const char *def);
extern int sh_b64_decode(const char *s, unsigned char *out, int outMax);

/* ---- the public API (declared before use — the sh1_audio.c:1021-1030
 * style; the integrator wires these into the scene/audio lifecycle) ---- */
int  sh1_bgm_parse(const JValue *aud);   /* aud = the extras.SH1X.audio node */
void sh1_bgm_free(void);
void sh1_bgm_start(void);                 /* clock = 0, note-off all       */
void sh1_bgm_stop(void);
void sh1_bgm_tick(double dt);             /* fire due events + the loop wrap */
void sh1_bgm_mix(int *acc, int nOut);    /* additive onto acc[] (W110: the
                                           * wide int accumulator — the
                                           * integrator clamps once) */
int  sh1_bgm_playing(void);
/* W135-A6: THE CROSSFADE / NEW-SONG SURFACE (the ending family's
 * Bgm_* driver rows, bgm_utils.c):
 *   sh1_bgm_pending_parse  — parse the TARGET track's payload (the
 *       room GLB's audio.cutscenes[NAME].crossfades[].bgm node) into
 *       the pending QUEUE (W181: two slots — the corpus's max; the
 *       EAGER arm-side parse stages EVERY crossfade target the armed
 *       program carries), keeping the armed bed untouched (the
 *       parse-twice form: the armed song is stashed out, the payload
 *       parsed in, then swapped back — the W134-A9 never-mid-cutscene
 *       law);
 *   sh1_bgm_pending_is     — any staged slot's target identity (the
 *       Sd_ActiveBgmCheck compare, song_control.c:0x800358A8);
 *   sh1_bgm_pending_select — the fire's own slot splice (W181): the
 *       FIRED target's slot moves to the queue's front (the engine's
 *       case-2 Sd_BgmSet argument is the fired bgmIdx, bgm_utils.c:56);
 *   sh1_bgm_crossfade_begin — Bgm_CrossfadeToTrack's fade law: the
 *       mute request + SD_Call(23) (bgmFadeSpeed = 2 on the 0..40
 *       volumeBgm scale = 2/40 per task tick @30 Hz = 1.5/s on the
 *       0..1 master, sd_call.c:238-240 + :1739-1750), then the pending
 *       song STARTS at the fade's zero (the Sd_BgmSet moment);
 *   sh1_bgm_new_song_now  — Bgm_NewSongPlay's immediate law (the
 *       Sd_BgmSet with no fade, bgm_utils.c:14-22);
 *   sh1_bgm_track        — the armed song's bgmCmd identity. */
int  sh1_bgm_pending_parse(const JValue *aud);
int  sh1_bgm_pending_is(const char *track);
void sh1_bgm_pending_select(const char *track);
void sh1_bgm_crossfade_begin(void);
void sh1_bgm_new_song_now(void);
const char *sh1_bgm_track(void);
/* W153-A: the SD_BranchCTRL BGM rows + the [768,1279] family — the task
 * map's own dispatch (sh1_audio_sd_call routes here):
 *   sh1_bgm_stop_task_add          — task 18 (Sd_BgmStopTaskAdd ->
 *       the pool task 8's -Q7(1/32)/update ramp, sd_call.c:733-755);
 *   sh1_bgm_fade_to_silence_speed1 — task 22 (bgmFadeSpeed = 1 — the
 *       0.75/s master ramp, sd_call.c:232-236);
 *   sh1_bgm_setup_midi_channels    — the [768,1279] family (Sd_Setup-
 *       BgmMidiChannels -> the pool task 7's song-start step,
 *       sd_call.c:711-731). */
void sh1_bgm_stop_task_add(void);
void sh1_bgm_fade_to_silence_speed1(void);
void sh1_bgm_setup_midi_channels(int task);

/* the FOGPOC_BGMDUMP self-check (the last section) — called from
 * sh1_bgm_parse before its definition */
static void bgm_selfcheck(void);
static void bgm_all_off(void);   /* W2-D: the stop-fade tick lands it early */
static void bgm_stat_reset(void);  /* W234: the trace walk's cleanup */
/* W135-A6: the pending-song machinery (defined in the lifecycle section
 * below) — the tick's crossfade-completion branch consumes them */
static int  g_bgmHavePending(void);
static void bgm_pending_swap(void);

/* ==================================================================== */
/* the constants                                                        */
/* ==================================================================== */
#define BGM_MAX_VOICES   24     /* PORT smf_port[24] — smf_io.c:14 (the SPU
                                 * voice count the sequencer allocates;
                                 * the DECODE cache below is a separate
                                 * memory cap — NOT the live voice law) */
#define BGM_CACHE_MAX    128    /* the vagBytes decode cache cap (LRU-free:
                                 * full = no new entries, never evicted).
                                 * W107: the measured corpus worst case is
                                 * 66 distinct (vag,pitch) pairs in ONE song
                                 * (OPEN.DMS Track3 — 6709 events); the old
                                 * 64 cap silently dropped its last 2 payloads
                                 * (payload-less voices on every platform). */
#define BGM_SESSION_CAP  600.0   /* the 10-minute wall-clock viewer cap: the
                                 * KDT loop is infinite (loop_count 127,
                                 * smf_mid.c:939-953) — the session ends */
#define BGM_DUMP_WALK_S  10.0   /* the FOGPOC_BGMDUMP self-check walk      */

/* the SPU ADPCM predictor taps — the ripper's own tables verbatim
 * (_VADPCM_FILTER_POS/_VADPCM_FILTER_NEG, ipd2gltf.py:3189-3191) =
 * DuckStation spu.c:569-570 (the game's SPU hardware filters).       */
static const int bgm_vad_pos[5] = { 0, 60, 115, 98, 122 };
static const int bgm_vad_neg[5] = { 0, 0, -52, -55, -60 };

/* ==================================================================== */
/* the decoded-PCM cache (one entry per distinct (vag,pitch) voice)     */
/* ==================================================================== */
typedef struct {
    int vag;            /* the cache key, part 1 (the VAG id)            */
    int pitch;          /* the cache key, part 2 (Note2Pitch units)      */
    short *pcm;         /* PCM16 mono frames (28 per 16-byte block)      */
    int frames;
    int loopStart;      /* frames; -1 = no loop-start flag (0x04)        */
    int loopEnd;        /* frames; -1 = no loop-end flag (0x01)          */
    int sustain;        /* loop_end|loop_repeat (flag 0x02) — the SPU
                         * sustain loop that key-off releases             */
    int vagBytes;       /* the payload byte count (the dump)             */
} BgmPcm;

/* ==================================================================== */
/* the event stream                                                     */
/* ==================================================================== */
enum { BGMEV_NOTEON = 0, BGMEV_NOTEOFF, BGMEV_KEYOFF, BGMEV_OTHER };

typedef struct {
    int cacheIdx;       /* the decode-cache entry; -1 = no payload       */
    int vag, tone;      /* provenance (the dump)                         */
    int pitch;          /* Note2Pitch units (smf_io.c:27-57)             */
    double rate;        /* the SPU playback rate (sampleRate field)      */
    double gain;        /* (vel/127)*(toneVol/127)*(1/32)                */
    int adsr1, adsr2;   /* W111: the tone's VagAtr pair (0,0 = flat)     */
} BgmEventVoice;

typedef struct {
    double time;        /* ABSOLUTE seconds (the emitted time field)     */
    int type;
    int idx;            /* the file-order index (the stable sort key)     */
    int track, tick;
    int channel, note, vel;
    int cc7;            /* W137: a stream CC7 (ctrl 0x07) event's value,
                         * masked to 0x7F; -1 = not a CC7 (the tracker's
                         * fire-time input, control_change case 0x7,
                         * smf_io.c:1548-1552)                           */
    int express;        /* W219: a stream CC11 (ctrl 0x0B, expression)
                         * event's value; -1 = not a CC11. The engine
                         * latches it per-channel as express_5
                         * (smf_io.c:1568-1572) and multiplies it into
                         * EVERY key-on volume product (the smf_io.c:310
                         * term) + re-volumes the channel's sounding
                         * voices (the vol_flag law, smf_io.c:1783-1793) */
    int firstVoice;     /* into g_bgmEventVoices[]                       */
    int nVoices;
} BgmEvent;

/* ==================================================================== */
/* the live voice bank (the smf_port[24] mirror, smf_io.c:14)           */
/* ==================================================================== */
typedef struct {
    int inUse;
    int channel, note;  /* the key-off identity — smf_port[vo].midi_ch_3
                         * / note_6 (smf_io.c:1231)                    */
    int evSeq;          /* the key-on ordinal (same-key-on voices take
                         * distinct slots — see bgm_voice_alloc)         */
    int startSeq;       /* the allocation order (the oldest-steal key)   */
    const BgmPcm *pcm;  /* the shared decode-cache entry                 */
    unsigned pitch;     /* W110: the SPU pitch register (capped 0x3FFF —
                         * the counter advance, spu.c:672-673)          */
    double gain;
    double gainBase;    /* W219: the key-on evv->gain (vel/toneVol/32) —
                         * the vol_flag re-volume recomputes the product
                         * from the CURRENT trackers (smf_io.c:1783-1793:
                         * volume_calc re-runs the whole smf_io.c:310
                         * product on the sounding voice)              */
    Sh1Adsr adsr;        /* W111: the live envelope (sh1_audio.c's port —
                         * the unity includes it before this file)      */
    unsigned long long counter; /* W110: the SPU pitch counter (12-bit
                         * fraction — the walk law, spu.c:665-676)      */
    int looping;        /* the sustain loop while unreleased            */
    int playing;
    int held;           /* W219: the stat_16 mirror (smf_io.c:14) — 1
                         * while the note is HELD (set at key-on,
                         * cleared at key_off :1245); the engine's
                         * vol_flag re-volume (:1783-1793) walks ONLY
                         * the held voices — a release-tail voice keeps
                         * its pre-CC11 volume. Corpus-exact without
                         * the CC64 pedal gate (0 ctrl-0x40 rows in all
                         * 40 KDTs — the pedal's deferred-key-off
                         * branch is the corpus-dead class)          */
    /* W234: the LIVE bend law's per-voice PORT state (key_on writes
     * center_1E/shift_1F/bend_min_1D/bend_max_1C/note_wk_8 at
     * smf_io.c:1085-1095; pitch_calc :448-474 re-reads them per bend
     * event). The baked path never writes them (its pitchBend rows are
     * data-only) — 0/0x40 keeps a baked voice's re-pitch a no-op.    */
    int bendMin, bendMax;    /* VagAtr.pbmin/pbmax (smf_io.c:1089-1090) */
    int center, shift;       /* VagAtr.center/shift (:1087-1088)       */
    int noteWk;              /* the key-on note (:1095)               */
} BgmLiveVoice;

/* ==================================================================== */
/* the state                                                            */
/* ==================================================================== */
static BgmPcm g_bgmCache[BGM_CACHE_MAX];
static int g_bgmCacheCount = 0;

static BgmEventVoice *g_bgmEventVoices = NULL;
static int g_bgmEventVoiceCount = 0;

static BgmEvent *g_bgmEvents = NULL;
static int g_bgmEventCount = 0;
static int g_bgmNoteOnCount, g_bgmNoteOffCount, g_bgmKeyOffCount,
           g_bgmOtherCount, g_bgmVoiceCount, g_bgmSilentVoices;

static BgmLiveVoice g_bgmVoice[BGM_MAX_VOICES];
static int g_bgmSeq = 0;             /* the voice allocation sequence    */
static int g_bgmKeyOnSeq = 0;        /* the key-on ordinal               */

static int g_bgmPlaying = 0;
static int g_bgmDisabled = 0;        /* FOGPOC_AUDIO=0 (sh1_audio.c:69)   */
#include "sh1_log.h" /* W155: the canonical log law */
static double g_bgmClock = 0.0;
/* W2-D: the Sd_BgmStop fade — the engine's BGM stop is a TASK step that
 * ramps volumeBgmToSet down by Q7(1/32) = 4 units per task update and
 * only hard-stops (Sd_BgmStopStep: Sd_BgmVolumeSet(0,0) + SdSeqStop)
 * when it reaches 0 (sd_call.c:739-754). The PoC cut the song instantly.
 * g_bgmStopVol is the ABSOLUTE master volume the stop task drives while
 * armed — the engine's own `volumeBgm = volumeBgmToSet` per update: the
 * ramp starts from the CURRENT master, NOT from full scale; the mixer
 * uses it INSTEAD of the layer master while stopping.
 *
 * W125: the two domain facts the old comment got wrong.
 *  (1) volumeBgmToSet's full scale is 40, not Q7(1.0)=128: the CC7 route
 *      is `volumeBgm = (vol*40)/127` (Sd_MidiChannelsVolumeSet,
 *      sd_call.c:804) and the default is 40 (sd_call.c:375). The PoC's
 *      layer-0 master is 0..1 where 1.0 == CC7 127 == volumeBgm 40, so
 *      the fade is 4/40 = 0.1 master units per task update.
 *  (2) the task update is one Sd_TaskPoolExecute per MainLoop iteration
 *      (game_main.c:214), and in gameplay the loop waits
 *      g_IntervalVBlanks = 2 vblanks (game_sys_states.c:90) = 30 Hz, so
 *      the engine's 10 updates take 10/30 = 0.333 s. In the 0..1 master
 *      domain that is 0.1 * 30 = 3.0/s. (The old 1.875/s was
 *      4/128 * 60 — the wrong full scale AND the wrong cadence.)       */
static double g_bgmStopVol = 1.0;
static double g_bgmStopRate = 3.0;  /* W135-A6: the fade rate per law —
                                         * the Sd_BgmStop stop Q7(1/32)=4/40
                                         * @30Hz = 3.0/s; the CROSSFADE's
                                         * SD_Call(23) speed 2 = 2/40 @30Hz
                                         * = 1.5/s (sd_call.c:238-240) */
static int g_bgmStopping = 0;

/* ==================================================================== */
/* W149: THE XA VOICE-LINE DUCK — THE MISSING volumeBgm PAIR            */
/*                                                                      */
/* The engine's BGM master is a two-variable pair, NOT one volume:      */
/*   gSDVolConfig.volumeBgm      — the TARGET                            */
/*   gSDVolConfig.volumeBgmToSet — the SMOOTHED value, moved toward the  */
/*                                 target one unit per task update      */
/* (sd_call.h:211-212; the smoothing is Sd_TaskPoolExecute's tail,      */
/* sd_call.c:1764-1781, VOL_EPSILON = Q7(1/64) = 2 units of the 0..40  */
/* scale, sd_call.c:1688). The full scale is 40 (SD_InitStruct's        */
/* volumeBgmToSet = volumeBgm = 40, sd_call.c:375-376; Sd_MidiChannels- */
/* VolumeSet's CC7 127 -> 40 route, sd_call.c:804).                     */
/*                                                                      */
/* TWO sites drive the TARGET and the port implemented NEITHER:         */
/*   sd_call.c:861-866  Sd_XaAudioPlay / XaLoadState_Initialize —       */
/*     `if (g_Sd_AudioWork.bgmFadeSpeed == 0) volumeBgm = 24;` — EVERY  */
/*     XA voice line that actually starts DUCKS the whole BGM to 24/40  */
/*     (60%, ≈ -4.4 dB) while it streams;                             */
/*   sd_call.c:1128-1133 Sd_XaAudioStop / XaStopState_Cleanup —         */
/*     `if (bgmFadeSpeed == 0) volumeBgm = 40;` — the restore when the  */
/*     XA stop task completes.                                          */
/* The guard is the SD fade variable: while SD_Call(22)/(23) has armed  */
/* bgmFadeSpeed (1/2, sd_call.c:233/:239) the fade consumer owns        */
/* volumeBgmToSet (sd_call.c:1739-1763) and the duck stays out. A new   */
/* song resets BOTH to 40 (func_80046A70's SdSeqPlay path,              */
/* sd_call.c:726-727) — that reset lands in sh1_bgm_start below.        */
/*                                                                      */
/* The port played the bed at full level under every line: the owner's  */
/* "voice lines and background music" mix complaint. The duck is        */
/* modelled on the engine's own 0..1 master domain (volumeBgm/40):      */
/* g_bgmVolTarget is volumeBgm, g_bgmVolSet is volumeBgmToSet, the ramp */
/* is the engine's 1-unit-per-30 Hz-task-update (1/40 × 30 = 0.75/s)    */
/* with VOL_EPSILON's 2/40 snap. The Sd_BgmStop / crossfade ramps start */
/* from the CURRENT (possibly ducked) master, exactly as the engine's   */
/* ToSet does (sd_call.c:741-745: it decrements whatever stands).       */
/* ==================================================================== */
#define BGM_VOL_FULL 40              /* sd_call.c:375-376               */
#define BGM_VOL_XA   24              /* sd_call.c:865 (the duck)        */
#define BGM_VOL_EPS  2               /* VOL_EPSILON = Q7(1/64), :1688   */
/* The pair lives on the ENGINE's OWN integer 0..40 scale (not a 0..1
 * double): the smoothing is a whole-unit step per task update, so the
 * integer domain is the only one that reproduces it tick for tick (a
 * float 1/40 accumulator drifts into the VOL_EPSILON snap one update
 * early — measured: 14 vs the engine's 15 updates for 40 -> 24).     */
static int    g_bgmVolTarget = BGM_VOL_FULL;  /* volumeBgm               */
static int    g_bgmVolSet    = BGM_VOL_FULL;  /* volumeBgmToSet          */
static double g_bgmVolAccum  = 0.0;           /* the 30 Hz update clock  */
/* the decomp's own bgmFadeSpeed (sd_call.h:187) — SD_Call(22) = 1,     */
/* SD_Call(23) = 2, cleared by Sd_BgmStopStep (sd_call.c:762). This is  */
/* NOT g_bgmFadeSpeed above (the KDT layer fade speed, bgm_update.c).   */
static int g_bgmSdFadeSpeed = 0;

/* W153-A: the [768,1279] family's work pair — the engine's own g_Sd_
 * AudioWork.midiChannelsVolTask / midiChannelsVolTaskToSet (SD_InitStruct
 * zeroes both, sd_call.c:368-369): Sd_SetupBgmMidiChannels's guard reads
 * the pair (sd_call.c:713) and the pool task 7's body Sd_MidiChannelTask-
 * Update writes them (:704-708). The PoC's corpus BGM switches ride the
 * W135-A6 surface (sh1_audio_bgm_track_switch — the engine's own Bgm_*
 * driver rows, bgm_utils.c), so at sh1_audio_sd_call's surface the family
 * is corpus-LATENT; the pair + the guard are carried verbatim for the
 * record (the port's dispatch accepts the engine's whole task map). */
static int g_bgmMidiTask = 0;        /* midiChannelsVolTask            */
static int g_bgmMidiTaskToSet = 0;  /* midiChannelsVolTaskToSet       */

static double bgm_vol_master(void) {
    return (double)g_bgmVolSet / (double)BGM_VOL_FULL;
}

/* sd_call.c:861-866 / :1128-1133 — the duck's two arms. `on` = the XA  */
/* line started (target 24/40); `!on` = the XA stop task's cleanup      */
/* (target 40/40). Both honour the `bgmFadeSpeed == 0` guard.           */
void sh1_bgm_xa_duck(int on) {
    if (g_bgmDisabled) return;
    if (g_bgmSdFadeSpeed != 0) return;   /* sd_call.c:863/:1130 guard    */
    g_bgmVolTarget = on ? BGM_VOL_XA : BGM_VOL_FULL;
}
int sh1_bgm_vol_set(void)    { return g_bgmVolSet; }
int sh1_bgm_vol_target(void) { return g_bgmVolTarget; }

/* W135-A6: the crossfade's pending song — the target track's payload
 * (stashed at the cutscene ARM, the never-mid-cutscene law) + the
 * crossfade-in-flight latch (the fade completes -> the pending song
 * STARTS, the Sd_BgmSet moment). */
static int g_bgmCrossPending = 0;
static char g_bgmPrevCmd[48];   /* W135-A6: the pre-switch song identity
                                 * (the crossfade trace) — declared with the
                                 * state (the tick's completion branch and
                                 * the lifecycle section both read it) */
static int g_bgmCursor = 0;          /* the monotone event cursor        */
static int g_bgmHaveLoop = 0;
static double g_bgmLoopStartTime = -1.0, g_bgmLoopEndTime = -1.0;
static int g_bgmLoops = 0;
static double g_bgmSession = 0.0;    /* the wall-clock session cap       */

static int g_bgmMixRate = 44100;     /* the device rate — the engine opens
                                      * its audio device at 44100
                                      * (sh1_main.c:1864/2031/2501 — the
                                      * old :1559 cite went stale when the
                                      * live loops grew)                 */
static char g_bgmKdt[24], g_bgmVab[24], g_bgmCmd[48];
static int g_bgmTask;                    /* the SD task number (an int)    */
static int g_bgmDivision, g_bgmTracks;
static int g_bgmLoopStartTick = -1, g_bgmLoopEndTick = -1;
static char g_bgmLoopCount[80];
static char g_bgmFirst[3][112];      /* the dump's first 3 events        */

/* ==================================================================== */
/* W109: the BGM LAYER LAW (bgm_update.c:120-262 + sd_call.c:795-820   */
/* + sd_dat.c:39-81 + smf_io.c:1549).                                  */
/*                                                                      */
/* The game NEVER plays a KDT's full channel arrangement at once: the  */
/* per-frame Bgm_Update(false) -> .bgmEvent (Map_RoomBgmInit) ->       */
/* Bgm_LayersUpdate(fadeSpeed, layerLimits) drives 8 layer volumes     */
/* (layerVols[0..7], Q12) toward target 1.0/0.0 by the flag bits, and  */
/* the layer SLOT volume lands on the SEQ channels through            */
/* Sd_MidiChannelsVolumeSet(i, bgmChannelVols[i]): for i==0 the        */
/* whole-BGM master (gSDVolConfig.volumeBgm = (v*40)/127 — the seq    */
/* mvol, Sd_BgmVolumeSet -> SdSeqSetVol), for i 1..7 a MIDI CC7 per   */
/* channel: every SEQ channel c whose g_Sd_SongLayerChannels[row][c] */
/* == i gets CC7 = bgmChannelVols[i] & 0x7F (0 = silent, 127 = full)  */
/* — smf_io.c:1549 control_change(midi_ch, 7, ...) into volume_calc's  */
/* mvol_3 chain (smf_io.c:310). A table slot of 0 = UNMANAGED — the   */
/* channel keeps its default CC7 = 127 (smf_io.c:700 m->mvol_3=127)   */
/* and only the master scales it.                                      */
/*                                                                      */
/* The FRESH-BOOT form this player arms (the cutscene arm and the room */
/* restore are both fresh sessions): the map's Map_RoomBgmInit boot    */
/* law with no event flags — e.g. MAP0_S00 passes BgmFlag_KeepAlive     */
/* only, so Bgm_LayersUpdate's XOR (bgm_update.c:174-181) sets Layer1  */
/* and the boot layer set = {Layer1}: slot 0 (the master) fades in at   */
/* Q12(0.1)/s (bgm_THR.c:21), slots 1..7 stay 0 (CC7 = 0 — MUTED).    */
/* The owner's "two overlapped tracks" report was exactly this: the   */
/* OPEN cutscene's B.KDT (Track3 -> g_Sd_SongLayerChannels[2]) rides   */
/* EVERY noteOn channel on managed slots 1..6 (ch1-3 -> 2, ch5 -> 4,  */
/* ch6 -> 3, ch7/8/10 -> 6, ch9 -> 5, ch11-13 -> 1) — ALL muted at     */
/* fresh boot; the game's intro cutscene carries NO music, only the    */
/* Sfx_Unk1361 wind loop. The old player fired ALL 2982 noteOns at     */
/* full gain — the fuller arrangement the game only plays once its     */
/* event flags arm layers 2+ (the later "next cutscene" music the       */
/* owner recognized).                                                  */
/*                                                                      */
/* W137 — THE UNMANAGED-CHANNEL STREAM CC7. The engine's channel volume */
/* is the mvol_3 PRODUCT (smf_io.c:310: l_vol = vab mvol * midi_master_ */
/* vol * express_5 * mvol_3 >> 14) and mvol_3 is the channel's OWN CC7: */
/* the KDT stream's control_change case 0x7 writes it (smf_io.c:1548-   */
/* 1552, re-voluming sounding voices :1783-1793). On a MANAGED channel */
/* the layer's per-frame Sd_MidiChannelsVolumeSet overwrites it         */
/* (bgm_update.c:337-343, run every Bgm_Update frame) — the layer factor*/
/* above IS the CC7 law there. On an UNMANAGED channel (a 0 slot in the */
/* row) the layer never writes CC7, so the STREAM's own head CC7 is the */
/* channel volume. The corpus census (all 40 KDTs, the ripper's walk): */
/* 13 songs (C, D2, E, E2, H, H2, K, L, P, R, T, T2, X — every one on  */
/* an all-zero row) send ctrl=0x07 value=0x6E at t=0 on EVERY note-     */
/* carrying channel, never changed later — they play at 110/127 (~-1.25 */
/* dB; the old player was 127/110 = 15.45% loud on them). The other   */
/* 27 songs' stream CC7s (0x00, or 0x6E on I ch2 / K2 ch1 / Q ch1-4 /  */
/* Z ch1) all land on MANAGED channels where the per-frame layer write */
/* supersedes. The tracker consumes the stream's CC7 at NOTE FIRE (the */
/* engine bakes the voice volume at key-on, volume_calc smf_io.c:1148):*/
/* every corpus CC7 event PRECEDES every note (all at t=0), so a fire-  */
/* time factor is exact for the corpus; a later CC7 would re-volume    */
/* sounding voices in the engine (:1783-1793) — not modeled, the corpus */
/* carries none (the documented latent). W219: CC11 (express_5, the    */
/* same product term) IS MODELED NOW — ALL 40 KDTs carry CC11 rows     */
/* (B.KDT 652 / 636 mid-song, B2 461 / 452, Z3 5 / 3; the rest head-   */
/* latched), so the express factor rides every key-on AND the vol_flag */
/* re-volume re-applies it to the HELD voices (see bgm_express_factor  */
/* + the CC11 fire in bgm_fire).                                       */
/* ==================================================================== */
#define BGM_LAYER_SLOTS 8        /* layerVols[0..7] — the Q12 flags     */
static double g_bgmLayerVol[BGM_LAYER_SLOTS];   /* Q12-in-1.0 domain:     */
static double g_bgmLayerTarget[BGM_LAYER_SLOTS];/* 0..1, the fade state  */
static double g_bgmFadeSpeed = 0.1;  /* Q12(0.1)/s — bgm_THR.c:21 (the     */
                                     /* MAP0_S00 healthy-player fade)     */
static int    g_bgmLayerCh[16];      /* the song row: SEQ ch -> slot     */
static int    g_bgmHaveLayerLaw = 0; /* an emitted layerChannels row     */
static int    g_bgmHaveLayerCh = 0;  /* W137: the ROW parsed (the static
                                      * table data is knowable even when
                                      * the fresh-boot FLAGS are not —
                                      * the flags gate the FACTORS, the
                                      * row gates the stream-CC7 law)   */
static int    g_bgmCc7[16];         /* W137: the stream's own CC7 per
                                       channel (the mvol_3 law); seeded
                                       127 (smf_io.c:700)                */
static int    g_bgmExpress[16];    /* W219: the stream's CC11 expression
                                       per channel (express_5, smf_io.c
                                       :1568-1572); seeded 127 (the
                                       smf_midi init, smf_io.c:705)     */

/* the layer lookup at mix time: slot 0/unmanaged -> 1.0; slot s>=1 ->  */
/* layerVol[s] (the linear CC7 law — bgmChannelVols[s] within the       */
/* 0.0312/limits clamps is linear in layerVols[s]; full = 127 = 1.0)    */
static double bgm_layer_factor(int channel) {
    if (!g_bgmHaveLayerLaw) return 1.0;        /* legacy block: no law    */
    int slot = g_bgmLayerCh[channel & 15];
    if (slot <= 0) return 1.0;                 /* unmanaged: CC7 default  */
    if (slot >= BGM_LAYER_SLOTS) return 1.0;   /* hostile row: unmanaged  */
    return g_bgmLayerVol[slot];                 /* the CC7 slot volume     */
}
/* the whole-BGM master: slot 0's volume (volumeBgm = (v*40)/127 —      */
/* sd_call.c:804; the seq mvol multiplies EVERY note, smf_io.c:351)     */
static double bgm_master_factor(void) {
    return g_bgmHaveLayerLaw ? g_bgmLayerVol[0] : 1.0;
}
/* W137: the stream's OWN CC7 for a channel the layer never writes — the
 * engine's mvol_3 law (smf_io.c:310's product term; seeded 127 at
 * smf_io.c:700, written by the stream's control_change case 0x7). A
 * MANAGED slot keeps 1.0 here: the layer's per-frame CC7 write owns the
 * channel (the bgm_layer_factor product above is that law). No row
 * parsed at all (a legacy block without layerChannels) keeps the
 * documented all-audible legacy form.                             */
static double bgm_stream_cc7_factor(int channel) {
    if (!g_bgmHaveLayerCh) return 1.0;         /* legacy: no row emitted */
    int slot = g_bgmLayerCh[channel & 15];
    if (slot > 0 && slot < BGM_LAYER_SLOTS)
        return 1.0;                            /* managed: the layer's   */
    return (double)g_bgmCc7[channel & 15] / 127.0;  /* unmanaged: mvol_3 */
}
/* W219: THE EXPRESSION FACTOR — the engine's express_5 product term
 * (smf_io.c:310: l_vol = mvol * master_vol * express_5 * mvol_3 >> 14).
 * Unlike CC7 (the layer's per-frame Sd_MidiChannelsVolumeSet owns the
 * managed channels' mvol_3), express_5 is a SEPARATE product term the
 * layer never writes — it multiplies EVERY channel's key-on volume and
 * the vol_flag re-volume (smf_io.c:1783-1793) re-applies it live on the
 * sounding voices when a mid-song CC11 fires. The corpus census (the
 * glbc sweep, this session): ALL 40 KDTs carry CC11 rows — B.KDT
 * (Map_RoomBg) alone carries 652, 636 of them AFTER the first noteOn
 * (values 0..127, exactly 1 at the seed); B2 461 (452 mid) and Z3 5
 * (3 mid) are the other mid-song users; the remaining 11 embedded
 * songs latch head CC11s (values 20..127) BEFORE their first note —
 * every shipped song's key-on gains change (e.g. E.KDT's notes at
 * 70..110/127). Unmodeled, every note played at full volume.       */
static double bgm_express_factor(int channel) {
    return (double)g_bgmExpress[channel & 15] / 127.0;
}
/* the defined double->int element read (the sh1_json.c jd2i law — the  */
/* unity carries the static; a local re-implementation keeps this file  */
/* accessor-clean): a hostile 1e999 -> INT_MIN -> rejected by the range  */
/* gates at every caller (layerFlags' 0..7 test; layerCh's slot tests). */
static int bgm_jd2i(double d) {
    if (!(d > -2147483649.0 && d < 2147483648.0)) return INT_MIN;
    return (int)d;
}

/* the FOGPOC_BGMDUMP walk statistics */
static int g_bgmStatFired, g_bgmStatNoteOns, g_bgmStatKeyoffs,
           g_bgmStatStarts, g_bgmStatRekeys, g_bgmStatSteals,
           g_bgmStatStops, g_bgmStatDrops;

/* ==================================================================== */
/* the ADPCM decode — DuckStation SPU::Voice::DecodeBlock, the ripper's */
/* verbatim port (_vadpcm_decode_block, ipd2gltf.py:3194-3221;          */
/* spu.c:567-605; shift>12 acts as 9 + filter clamps to 4 —             */
/* spu.c:572-576; nibbles LOW first — spu.c:584-599)                    */
/* ==================================================================== */
static void bgm_adpcm_block(const unsigned char *blk, int *s1p, int *s2p,
                            short *out28) {
    int shift = blk[0] & 0x0F;
    int fidx = (blk[0] >> 4) & 0x07;
    if (shift > 12) shift = 9;        /* ipd2gltf.py:3200-3201 / spu.c:572-576 */
    if (fidx > 4) fidx = 4;           /* ipd2gltf.py:3202-3203 / spu.c:572-576 */
    int fp = bgm_vad_pos[fidx];
    int fn = bgm_vad_neg[fidx];
    int s1 = *s1p, s2 = *s2p;
    for (int i = 0; i < 14; i++) {
        unsigned char b = blk[2 + i];
        for (int lo = 0; lo < 2; lo++) {   /* the LOW nibble first (spu.c:584-599) */
            int nib = lo ? (b >> 4) : (b & 0x0F);
            /* (nib<<12) sign-extended to 16 bits, >> shift (arithmetic —
             * the Python floor shift; gcc/clang/mingw >> is arithmetic) */
            int sample = (nib < 8 ? (nib << 12) : (nib << 12) - 0x10000) >> shift;
            /* sample + ((s1*fp)>>6) + ((s2*fn)>>6), masked to 32 bits, then
             * read back as the two's-complement i32 (the Python
             * &0xFFFFFFFF / bit31 branch, ipd2gltf.py:3211-3213) — the
             * defined C form: (u-2^31) - 2^31 == u - 2^32 for bit31 set */
            unsigned u = (unsigned)(sample + ((s1 * fp) >> 6) +
                                    ((s2 * fn) >> 6));
            int s32 = (u & 0x80000000u)
                    ? (int)(u - 0x80000000u) - 2147483647 - 1
                    : (int)u;
            if (s32 < -32768) s32 = -32768;    /* the 16-bit clamp */
            else if (s32 > 32767) s32 = 32767;
            out28[i * 2 + lo] = (short)s32;
            s2 = s1;
            s1 = s32;               /* the filters carry the CLAMPED value */
        }
    }
    *s1p = s1;
    *s2p = s2;
}

/* decode a RAW VAG block stream -> PCM16 + the SPU loop points — the
 * _VabBank.decode_vag law (ipd2gltf.py:3301-3328): flag 0x04 = loop
 * start (the repeat address), 0x01 = loop end (the jump-after-this-block
 * semantics: loop_end = 28*(le+1) — swanstation spu.c:678-693), 0x02
 * = the sustain-loop end (key-off releases it).                        */
static int bgm_decode_vag(const unsigned char *raw, int nb, BgmPcm *dst) {
    memset(dst, 0, sizeof *dst);
    dst->loopStart = dst->loopEnd = -1;
    int nBlocks = nb / 16;          /* 16 bytes/block = 28 samples */
    if (nBlocks <= 0) return 0;
    int frames = nBlocks * 28;
    short *pcm = (short *)malloc((size_t)frames * sizeof(short));
    if (!pcm) return 0;
    int s1 = 0, s2 = 0, ls = -1, le = -1, leFlags = 0;
    for (int bi = 0; bi < nBlocks; bi++) {
        const unsigned char *blk = raw + bi * 16;
        unsigned f = blk[1];
        if (f & 0x04) ls = bi;      /* loop start: the repeat address block */
        if (f & 0x01) { le = bi; leFlags = (int)f; }
        bgm_adpcm_block(blk, &s1, &s2, pcm + bi * 28);
    }
    dst->pcm = pcm;
    dst->frames = frames;
    if (ls >= 0) dst->loopStart = 28 * ls;      /* ipd2gltf.py:3325 */
    if (le >= 0) dst->loopEnd = 28 * (le + 1);  /* ipd2gltf.py:3326 */
    dst->sustain = (leFlags & 0x02) ? 1 : 0;    /* ipd2gltf.py:3327 */
    /* the malformed-loop guard — the wav_parse one-shot law
     * (sh1_audio.c:999-1001) / render_wav's holds test (kdt_bgm.py:1139) */
    if (dst->sustain && (dst->loopStart < 0 || dst->loopEnd > frames ||
                         dst->loopStart >= dst->loopEnd))
        dst->sustain = 0;
    return 1;
}

/* the (vag,pitch)-keyed decode cache: each voice's vagBytes is decoded
 * ONCE at parse (the same VAG repeats across notes); full cache = the
 * voice stays payload-less (LRU-free: no eviction, so the event->cache
 * indices stay stable). The LIVE cap is the 24-voice law above, never
 * this memory cache.                                                    */
static int bgm_pcm_cache(int vag, int pitch, const char *b64) {
    for (int i = 0; i < g_bgmCacheCount; i++)
        if (g_bgmCache[i].vag == vag && g_bgmCache[i].pitch == pitch)
            return i;
    if (g_bgmCacheCount >= BGM_CACHE_MAX) return -1;
    int need = (int)(strlen(b64) * 3 / 4) + 4;
    unsigned char *raw = (unsigned char *)malloc((size_t)need);
    if (!raw) return -1;
    int nb = sh_b64_decode(b64, raw, need);
    BgmPcm dst;
    int ok = (nb > 0) ? bgm_decode_vag(raw, nb, &dst) : 0;
    free(raw);
    if (!ok) return -1;
    g_bgmCache[g_bgmCacheCount] = dst;      /* takes dst.pcm ownership */
    g_bgmCache[g_bgmCacheCount].vag = vag;
    g_bgmCache[g_bgmCacheCount].pitch = pitch;
    g_bgmCache[g_bgmCacheCount].vagBytes = nb;
    return g_bgmCacheCount++;
}

/* W234: the RAW-bytes twin — the live key_on resolves its VAG payload
 * straight from the in-memory VAB body (the key_on address law,
 * smf_io.c:1057-1062), not from an emitted base64 string. The cache
 * key and the decode law are identical, so a (vag,pitch) the baked
 * parse already cached DEDUPES here (the A/B smoke's cache line). */
static int bgm_pcm_cache_raw(int vag, int pitch,
                             const unsigned char *raw, int nb) {
    for (int i = 0; i < g_bgmCacheCount; i++)
        if (g_bgmCache[i].vag == vag && g_bgmCache[i].pitch == pitch)
            return i;
    if (g_bgmCacheCount >= BGM_CACHE_MAX) return -1;
    BgmPcm dst;
    int ok = (nb > 0) ? bgm_decode_vag(raw, nb, &dst) : 0;
    if (!ok) return -1;
    g_bgmCache[g_bgmCacheCount] = dst;
    g_bgmCache[g_bgmCacheCount].vag = vag;
    g_bgmCache[g_bgmCacheCount].pitch = pitch;
    g_bgmCache[g_bgmCacheCount].vagBytes = nb;
    return g_bgmCacheCount++;
}

/* the stable (time, file-order) sort — the scheduler's monotone cursor
 * requires time order (the engine fires in its own walk order; ties
 * follow the file's track order).                                       */
static int bgm_ev_cmp(const void *a, const void *b) {
    const BgmEvent *ea = (const BgmEvent *)a, *eb = (const BgmEvent *)b;
    if (ea->time < eb->time) return -1;
    if (ea->time > eb->time) return 1;
    return ea->idx - eb->idx;
}

/* ==================================================================== */
/* the scheduler                                                        */
/* ==================================================================== */
/* voice slot allocation — the engine's voice_check order (smf_io.c:818-878):
 *  1. a fully-SPU_OFF voice (pass 1, smf_io.c:824-832),
 *  2. else an off-or-releasing voice (SPU_OFF_ENV_ON||SPU_OFF, pass 2,
 *     smf_io.c:834-844),
 *  3. else the same (channel,note) port is re-keyed (the identity pass,
 *     smf_io.c:851-860 — the retrigger of a held note); voices of the
 *     SAME key-on take distinct slots (the SdVoKeyOn every-tone law,
 *     smf_snd.c:1250-1257),
 *  4. else a stat_16==0 slot (pass 4, smf_io.c:862-873) — and when ALL
 *     24 ring the tone is DROPPED (voice_check returns NO_VALUE,
 *     smf_io.c:1036-1043 — the engine never steals).
 * W137 (the port's documented deviation): the PoC tries the identity
 * pass FIRST, then any free slot, then steals the OLDEST — the ripper's
 * render_wav slot law (kdt_bgm.py:1126-1150). On a polyphonic retrigger
 * with free voices the engine starts a SECOND voice (both sounding)
 * while the PoC restarts the held one; the drop-vs-steal class is
 * unobservable on the corpus (peak voices 7 of 24, B2.KDT). The
 * retriggers exist only in B2/T/T2 (rare, held-note re-keys).        */
/* W189-I: the caller must know WHICH pass took the slot — the old
 * fire-side classification (v->evSeq != keyOnSeq) could never reach its
 * steal else: pass 1 excludes evSeq == keyOnSeq by its own condition,
 * pass 2 hands back a slot the live-guard (inUse && playing) rejects,
 * and pass 3 takes the MINIMUM startSeq, which no slot of the CURRENT
 * key-on can hold (every same-fire assignment bumps ++g_bgmSeq to the
 * newest value) except the >=25-voices-in-one-event degenerate — so
 * every oldest-steal was counted as a rekey and the dump's "steals"
 * printed a dead 0. The honest split is by the PASS: *stolen is set
 * only on the pass-3 handback (a steal is a steal, even when the
 * victim happens to carry the same key-on ordinal).                   */
static int bgm_voice_alloc(int channel, int note, int keyOnSeq,
                           int *stolen) {
    int i;
    if (stolen) *stolen = 0;
    for (i = 0; i < BGM_MAX_VOICES; i++)
        if (g_bgmVoice[i].inUse && g_bgmVoice[i].evSeq != keyOnSeq &&
            g_bgmVoice[i].channel == channel && g_bgmVoice[i].note == note)
            return i;              /* pass 1: the identity retrigger    */
    for (i = 0; i < BGM_MAX_VOICES; i++)
        if (!g_bgmVoice[i].inUse)
            return i;              /* pass 2: a free slot              */
    int best = 0;
    for (i = 1; i < BGM_MAX_VOICES; i++)
        if (g_bgmVoice[i].startSeq < g_bgmVoice[best].startSeq) best = i;
    if (stolen) *stolen = 1;       /* pass 3: the oldest steal          */
    return best;
}

/* noteOff/keyOff — the engine's key-off: the sustain loop RELEASES
 * (SpuSetKey(0), smf_io.c:1240) and the voice plays its tail to the
 * VAG's natural end — an immediate stop is NOT the law; a one-shot is
 * already headed to its natural end (its ADSR release is the documented
 * unmodeled part, kdt_bgm.py:1081).                                  */
static void bgm_release(int channel, int note) {
    for (int i = 0; i < BGM_MAX_VOICES; i++) {
        BgmLiveVoice *v = &g_bgmVoice[i];
        if (!v->inUse || v->channel != channel || v->note != note) continue;
        if (v->adsr.on) {
            /* W111: the engine's key-off law — key_off (smf_io.c:1221-
             * 1263: adsr_set (the tone's own pair) + SpuSetKey(SPU_OFF))
             * -> the SPU KeyOff (spu.c:532-539) = the Release phase.
             * The sustain loop KEEPS LOOPING through the release (the
             * key-off never touches the loop flags — spu.c:678-693);
             * the voice dies when the envelope level reaches 0.        */
            sh1_adsr_key_off(&v->adsr);
        } else {
            /* the flat law: the sustain loop releases and the voice
             * plays its tail to the VAG's natural end (the documented
             * W99 simplification — the exact current behavior)        */
            if (v->looping) v->looping = 0;
        }
        v->held = 0;   /* W219: the stat_16 clear — smf_io.c:1245 (the
                        * no-pedal branch; the pedal latches the deferral
                        * instead — corpus-dead, 0 CC64 rows)          */
        g_bgmStatKeyoffs++;
    }
}

/* ==================================================================== */
/* W234: THE LIVE KDT SEQUENCER (the KdtLive module — the libsd walk    */
/* verbatim; the last NOT-PORTED audio item, CUTSCENE_LOADER_DESIGN.md  */
/* §6 item 14: "BGM as a live KDT interpreter — the port plays the      */
/* pre-baked event stream; tempo drift/NRPN loops are frozen at         */
/* emission").                                                           */
/*                                                                       */
/* THE LAW (the decomp, src/bodyprog/libsd/): the per-60Hz-vsync loop   */
/* runs midi_smf_main EXACTLY 10 times (smf_main.c:131-157); each run   */
/* adds tempo2 to every live track's tempo_14 accumulator and a TICK    */
/* fires when it exceeds 0xFF (smf_mid.c:873-877) — tick rate =         */
/* 600*tempo2/256 Hz, the accumulator grid. At a tick, delta-- ; at 0   */
/* the readtrack2 batch fires (the chain rule: a 2-byte event whose     */
/* operand carries bit7 chains the next event at the SAME tick,         */
/* :890-919). The NRPN loop law: chanmessage CC 0x63/0x14 sets          */
/* loop_start_flag=2 (smf_mid.c:443-446), 0x63/0x1E sets 1 (:473-476);  */
/* CC6 while nrpn_msb==0x14 sets loop_count on ALL tracks (:511-528);   */
/* the flag block at the END of the tick (:931-973) captures (flag 2:   */
/* loop_count=127 + the per-track byte offset/delta/hosei/eof/status    */
/* quad, AFTER the batch read+decremented the next delta — the saved    */
/* pair reproduces the exact mid-tick state) or jumps (flag 1: restore  */
/* every track — song-global, per-track eof stays dead, the loop-start  */
/* tick's events do NOT replay). The NRPN 0x10 boilerplate rows (CC63=  */
/* 0x10 / CC62=0x0F|0x10 / CC6) are ENGINE NO-OPS (the lsb values fall  */
/* outside both smf_data_entry switch ranges, smf_io.c:1289-1432) —     */
/* NOT ported (documented).                                             */
/*                                                                       */
/* THE SOURCE (W127's law, no ripper change): every room GLB carries    */
/* bgm.kdt.kdtBytes (the byte-exact raw .KDT) + bgm.vab.vabBytes (the   */
/* whole MusicKeys .VAB) — bgm_kdt_load decodes both at parse; the      */
/* events[] path stays as the fallback + the FOGPOC_KDTLIVE=0 A/B       */
/* harness. Default ON (the owner's standing law: BGM live, closest to  */
/* the PS1 format); FOGPOC_KDTLIVE=0 forces the baked stream.           */
/* ==================================================================== */

/* the SMF mirror — libsd.h:82-104 field-for-field (mf_data_loc_0,
 * mf_loop_point_4, mf_track_size_C, mf_tempo_14/_2_16, time_hosei_18/
 * wk_1A, mf_delta_time_1C/wk_1E, mf_eof_flag_20/wk_21, mf_loop_count_22,
 * status_value_25/wk_26, midi_ch_27), plus the trace's shadow tick
 * (the engine has no tick counter — the bake-compare key is the
 * accumulated converted delta, kdt_bgm.py:589-674; the shadow adds it
 * at every readvarinum and save/restores with the capture quad, so
 * pass-2 shadow ticks == pass-1's exactly).                            */
typedef struct {
    unsigned dataLoc, loopPoint, trackEnd;
    unsigned tempo14, tempo2;
    unsigned delta, deltaWk, hosei, hoseiWk;
    unsigned char eof, eofWk, loopCount;
    unsigned char statusVal, statusWk;
    unsigned char midiCh;
    unsigned tick, tickWk;      /* the trace shadow (the bake's tick)  */
} KdtTrack;

typedef struct {
    unsigned char *kdt; int kdtSize;   /* bgm.kdt.kdtBytes (the whole
                                        * raw file, malloc'd, owned)   */
    unsigned char *vab; int vabSize;   /* bgm.vab.vabBytes (the whole
                                        * .VAB, malloc'd, owned)       */
    KdtTrack tr[32];
    int tracks, division;
    int dataSize;                /* mf_data_size_518 = size_4 (the
                                  * egetc bound — UFO.KDT's duplicated
                                  * tail lives past it and never walks)*/
    int dataStart;               /* 0x10+2*tracks (KDT1) / 0x50        */
    unsigned short trSize[32];   /* seqh->tr_size_10[]                 */
    double acc;                  /* the 600 Hz accumulator             */
    int loopFlag;                /* loop_start_flag_52D                */
    unsigned beat, beatWk;       /* mf_seq_beat_51C/_wk_520            */
    int prog[16];                /* smf_midi[].prog_no_0               */
    int pbend[16];               /* smf_midi[].pbend_7 (seed 0x40)     */
    int nrpnMsb[16], nrpnLsb[16];/* CC63/CC62 trackers (the CC6 law)   */
    /* the VAB view (the KdtVab parse, kdt_bgm.py:750-812): all
     * offsets into vab[], bounds-gated at load                        */
    int vabPs;                   /* VabHdr.ps (0x12)                   */
    int vabBodyOff;              /* 0xA20 + ps*0x200 (smf_snd.c:558)   */
    unsigned short vabSizeTab[256];
    unsigned char vabProgTones[128];  /* ProgAtr[i].tones (0x20+i*16)  */
} KdtLive;
static KdtLive g_kdt;
static int g_bgmKdtLive = 0;     /* the armed song plays the live walk */

/* the trace state (FOGPOC_KDTDUMP — the gates' fired-event trace) */
static int g_kdtTrace = 0;
static int g_kdtPass = 1;        /* the loop pass (1 = the first pass)  */
static long g_kdtSteps = 0;      /* the accumulation steps (=600/s)     */
static long g_kdtTraceEvents = 0;
static int g_kdtTraceTr = 0;     /* the firing track (the trace)        */
static unsigned g_kdtCurTick = 0;/* the shadow tick (the trace)         */

/* the PitchTbl[12][128] ground truth (smf_tables.h:31; the identical
 * hex packing as tools/kdt_bgm.py:348-435 — do NOT regenerate with the
 * closed form: 775/1536 entries differ by 1; the shipped table is the
 * law). Runtime-unpacked once (12*128 u16, 6144 hex chars).           */
static const char *KDT_PITCH_HEX = "0010011003100510071009100b100c100e101010121014101610181019101b101d101f10211023102510271028102a102c102e103010321034103510371039103b103d103f10411043104410461048104a104c104e105010521054105510571059105b105d105f10611063106510661068106a106c106e107010721074107610781079107b107d107f10811083108510871089108b108d108e10901092109410961098109a109c109e10a010a210a410a510a710a910ab10ad10af10b110b310b510b710b910bb10bd10bf10c010c210c410c610c810ca10cc10ce10d010d210d410d610d810da10dc10de10e010e110e310e510e710e910eb10ed10ef10f110f310f510f710f910fb10fd10ff10011103110511071109110b110d110f11111113111411161118111a111c111e11201122112411261128112a112c112e11301132113411361138113a113c113e11401142114411461148114a114c114e11501152115411561158115a115c115e11601162116411661168116a116c116e11701172117411761178117a117c117e11801182118411861188118a118d118f11911193119511971199119b119d119f11a111a311a511a711a911ab11ad11af11b111b311b511b711b911bb11bd11bf11c211c411c611c811ca11cc11ce11d011d211d411d611d811da11dc11de11e011e211e511e711e911eb11ed11ef11f111f311f511f711f911fb11fd11ff1102120412061208120a120c120e12101212121412161219121b121d121f12211223122512271229122b122d12301232123412361238123a123c123e12401243124512471249124b124d124f1251125312561258125a125c125e12601262126412671269126b126d126f1271127312751278127a127c127e12801282128412871289128b128d128f1291129312961298129a129c129e12a012a212a512a712a912ab12ad12af12b212b412b612b812ba12bc12be12c112c312c512c712c912cc12ce12d012d212d412d612d912db12dd12df12e112e312e612e812ea12ec12ee12f112f312f512f712f912fc12fe12001302130413061309130b130d130f1311131413161318131a131d131f1321132313251328132a132c132e13301333133513371339133c133e13401342134413471349134b134d13501352135413561359135b135d135f1361136413661368136a136d136f1371137313761378137a137c137f1381138313851388138a138c138e1391139313951397139a139c139e13a113a313a513a713aa13ac13ae13b013b313b513b713ba13bc13be13c013c313c513c713ca13cc13ce13d013d313d513d713da13dc13de13e013e313e513e713ea13ec13ee13f113f313f513f713fa13fc13fe1301140314051408140a140c140f1411141314161418141a141d141f1421142314261428142a142d142f1431143414361438143b143d143f1442144414471449144b144e14501452145514571459145c145e1460146314651467146a146c146e1471147314761478147a147d147f1481148414861489148b148d14901492149414971499149c149e14a014a314a514a714aa14ac14af14b114b314b614b814bb14bd14bf14c214c414c714c914cb14ce14d014d314d514d714da14dc14df14e114e314e614e814eb14ed14f014f214f414f714f914fc14fe1400150315051508150a150d150f1511151415161519151b151e1520152315251527152a152c152f1531153415361539153b153d1540154215451547154a154c154f1551155415561559155b155d1560156215651567156a156c156f1571157415761579157b157e1580158315851588158a158d158f1592159415971599159c159e15a115a315a615a815ab15ad15b015b215b515b715ba15bc15bf15c115c415c615c915cb15ce15d015d315d515d815da15dd15df15e215e415e715e915ec15ef15f115f415f615f915fb15fe1500160316051608160a160d1610161216151617161a161c161f1621162416271629162c162e1631163316361638163b163e1640164316451648164a164d1650165216551657165a165d165f1662166416671669166c166f1671167416761679167c167e1681168316861689168b168e1690169316961698169b169e16a016a316a516a816ab16ad16b016b216b516b816ba16bd16c016c216c516c716ca16cd16cf16d216d516d716da16dd16df16e216e416e716ea16ec16ef16f216f416f716fa16fc16ff160217041707170a170c170f171217141717171a171c171f172217241727172a172c172f173217341737173a173c173f174217441747174a174d174f175217551757175a175d175f176217651768176a176d1770177217751778177a177d1780178317851788178b178e1790179317961798179b179e17a117a317a617a917ac17ae17b117b417b617b917bc17bf17c117c417c717ca17cc17cf17d217d517d717da17dd17e017e217e517e817eb17ed17f017f317f617f917fb17fe1701180418061809180c180f181218141817181a181d181f182218251828182b182d1830183318361839183b183e1841184418471849184c184f185218551857185a185d1860186318661868186b186e1871187418761879187c187f188218851887188a188d1890189318961898189b189e18a118a418a718aa18ac18af18b218b518b818bb18be18c018c318c618c918cc18cf18d218d418d718da18dd18e018e318e618e918eb18ee18f118f418f718fa18fd1800190219051908190b190e191119141917191a191d191f192219251928192b192e193119341937193a193d193f194219451948194b194e195119541957195a195d1960196319651968196b196e197119741977197a197d1980198319861989198c198f199219951998199b199d19a019a319a619a919ac19af19b219b519b819bb19be19c119c419c719ca19cd19d019d319d619d919dc19df19e219e519e819eb19ee19f119f419f719fa19fd19001a031a061a091a0c1a0f1a121a151a181a1b1a1e1a211a241a271a2a1a2d1a301a331a361a391a3c1a3f1a421a451a481a4b1a4e1a511a551a581a5b1a5e1a611a641a671a6a1a6d1a701a731a761a791a7c1a7f1a821a851a881a8b1a8f1a921a951a981a9b1a9e1aa11aa41aa71aaa1aad1ab01ab31ab71aba1abd1ac01ac31ac61ac91acc1acf1ad21ad51ad91adc1adf1ae21ae51ae81aeb1aee1af11af51af81afb1afe1a011b041b071b0a1b0e1b111b141b171b1a1b1d1b201b231b271b2a1b2d1b301b331b361b391b3d1b401b431b461b491b4c1b4f1b531b561b591b5c1b5f1b621b661b691b6c1b6f1b721b751b791b7c1b7f1b821b851b891b8c1b8f1b921b951b981b9c1b9f1ba21ba51ba81bac1baf1bb21bb51bb81bbc1bbf1bc21bc51bc81bcc1bcf1bd21bd51bd81bdc1bdf1be21be51be91bec1bef1bf21bf51bf91bfc1bff1b021c061c091c0c1c0f1c131c161c191c1c1c201c231c261c291c2d1c301c331c361c3a1c3d1c401c431c471c4a1c4d1c511c541c571c5a1c5e1c611c641c671c6b1c6e1c711c751c781c7b1c7e1c821c851c881c8c1c8f1c921c961c991c9c1c9f1ca31ca61ca91cad1cb01cb31cb71cba1cbd1cc11cc41cc71ccb1cce1cd11cd51cd81cdb1cdf1ce21ce51ce91cec1cef1cf31cf61cf91cfd1c001d031d071d0a1d0d1d111d141d171d1b1d1e1d221d251d281d2c1d2f1d321d361d391d3d1d401d431d471d4a1d4d1d511d541d581d5b1d5e1d621d651d691d6c1d6f1d731d761d7a1d7d1d801d841d871d8b1d8e1d911d951d981d9c1d9f1da31da61da91dad1db01db41db71dbb1dbe1dc11dc51dc81dcc1dcf1dd31dd61dda1ddd1de01de41de71deb1dee1df21df51df91dfc1d001e031e061e0a1e0d1e111e141e181e1b1e1f1e221e261e291e2d1e301e341e371e3b1e3e1e421e451e491e4c1e501e531e571e5a1e5e1e611e651e681e6c1e6f1e731e761e7a1e7d1e811e841e881e8b1e8f1e931e961e9a1e9d1ea11ea41ea81eab1eaf1eb21eb61eb91ebd1ec11ec41ec81ecb1ecf1ed21ed61ed91edd1ee11ee41ee81eeb1eef1ef21ef61efa1efd1e011f041f081f0c1f0f1f131f161f1a1f1d1f211f251f281f2c1f2f1f331f371f3a1f3e1f421f451f491f4c1f501f541f571f5b1f5e1f621f661f691f6d1f711f741f781f7b1f7f1f831f861f8a1f8e1f911f951f991f9c1fa01fa41fa71fab1faf1fb21fb61fba1fbd1fc11fc51fc81fcc1fd01fd31fd71fdb1fde1fe21fe61fe91fed1ff11ff41ff81ffc1f";
static unsigned short g_kdtPitchTbl[12 * 128];
static int g_kdtPitchInit = 0;
static void kdt_pitch_init(void) {
    if (g_kdtPitchInit) return;
    for (int i = 0; i < 12 * 128; i++) {
        /* the hex is the LITTLE-ENDIAN byte packing of the u16 table
         * (struct.unpack("<1536H"), kdt_bgm.py:438-440): chars [0:2]
         * are the LOW byte, [2:4] the HIGH byte                        */
        unsigned lo = 0, hi = 0;
        for (int j = 0; j < 4; j++) {
            char c = KDT_PITCH_HEX[i * 4 + j];
            unsigned n = (unsigned)((c >= '0' && c <= '9') ? c - '0'
                                    : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                                    : 0);
            if (j < 2) lo = (lo << 4) | n;
            else hi = (hi << 4) | n;
        }
        g_kdtPitchTbl[i] = (unsigned short)((hi << 8) | lo);
    }
    g_kdtPitchInit = 1;
}

/* Note2Pitch verbatim (smf_io.c:27-57; the kdt_bgm.py:843-854 twin) */
static unsigned kdt_note2_pitch(int note, int cent, int sampleNote,
                                int sampleCent) {
    int totalCent = cent + sampleCent;
    int pitchSteps = (totalCent < 0) ? (totalCent + 127) : totalCent;
    pitchSteps = pitchSteps >> 7;
    int finalNote = note + pitchSteps;
    int centOffset = totalCent - (pitchSteps << 7);
    int noteDiff = finalNote - sampleNote;
    if (noteDiff >= 0)
        return (unsigned)g_kdtPitchTbl[(noteDiff % 12) * 128 + centOffset]
               << (noteDiff / 12);
    int absDiff = -noteDiff;
    return (unsigned)g_kdtPitchTbl[((12 - (absDiff % 12)) % 12) * 128 +
                                   centOffset] >> ((absDiff + 11) / 12);
}

/* pitch_bend_calc verbatim (smf_io.c:413-446) — the bendMultiplier = 2
 * is the decomp's own "@hack" constant (:415). pit is pbend_7 (0..127).*/
static int kdt_pitch_bend_calc(int pbmin, int pbmax, int pit) {
    short pitch;
    if (pit < 0x40) {
        if (!pbmin) return 0;
        pitch = (short)-((pbmin * 2) * (0x40 - pit));
    } else if (pit == 0x40) {
        return 0;
    } else {
        if (!pbmax) return 0;
        pitch = (short)(pbmax * 2) * (pit - 0x3F);
    }
    return pitch;
}

/* the SPU pitch cap (spu.c:672-673 — the port's fire law) */
static unsigned kdt_pitch_cap(int p) {
    if (p < 0) return 0;
    if (p > 0x3FFF) return 0x3FFFu;
    return (unsigned)p;
}

/* egetc (smf_mid.c:88-103): the engine reads THEN flags (data_size <
 * loc); the port guards first — behaviorally identical on well-formed
 * data, hostile-safe on a lying size_4 (the W102 reject-not-crash law;
 * dataSize was clamped to the real buffer at load).                  */
static int kdt_getc(KdtTrack *p) {
    if (p->dataLoc >= (unsigned)g_kdt.dataSize ||
        p->dataLoc >= (unsigned)g_kdt.kdtSize) {
        p->eof = 1;
        return -1;
    }
    return g_kdt.kdt[p->dataLoc++];
}

/* readvarinum (smf_mid.c:105-137). HOSTILE DEVIATION: the engine's
 * continuation loop spins forever on an EOF mid-varlen (c = -1 keeps
 * bit7); the port breaks (eof + a bounded guard) — documented.        */
static unsigned kdt_readvar(KdtTrack *p) {
    int c = kdt_getc(p);
    if (c == 0) return 0;
    if (c == -1) { p->eof = 1; return 0; }
    int value = c, guard = 0;
    if (c & 0x80) {
        value = c & 0x7F;
        do {
            c = kdt_getc(p);
            value = (value << 7) + (c & 0x7F);
            if (++guard > 5) { p->eof = 1; break; }
        } while (c & 0x80);
    }
    return (unsigned)value;
}

/* delta_time_conv (smf_mid.c:700-747) verbatim — the whole switch */
static void kdt_delta_conv(KdtTrack *p) {
    unsigned d = p->delta, h = p->hosei;
    switch (g_kdt.division) {
        case 48:  d = d * 10 + h; h = d & 3; d /= 4; break;
        case 96:  d = d * 5 + h;  h = d & 3; d /= 4; break;
        case 192:
        case 240: d += h; h = d & 1; d /= 2; break;
        case 288:
        case 360: d /= 3; break;
        case 480:
        case 384: d += h; h = d & 3; d /= 4; break;
        case 768:
        case 960: d += h; h = d & 7; d /= 8; break;
        default: break;
    }
    p->delta = d & 0xFFFFu;      /* mf_delta_time_1C is u16            */
    p->hosei = h & 0xFFFFu;
}

/* the trace's event line (the gates' parse format) */
static void kdt_trace_ev(const char *ty, int ch, int note, int vel,
                         int ctrl, int val, int prog) {
    if (!g_kdtTrace) return;
    printf("[kdtlive] ev p=%d t=%d tr=%d ty=%s ch=%d n=%d v=%d c=%d "
           "val=%d pr=%d\n", g_kdtPass, (int)g_kdtCurTick, g_kdtTraceTr,
           ty, ch, note, vel, ctrl, val, prog);
    g_kdtTraceEvents++;
}

/* W234: the held-voice re-volume (the vol_flag walk, smf_io.c:1783-1793
 * — the W219 CC11 machinery generalized to the live CC7/CC11 dispatch;
 * the gain recompute is from gainBase, never compounding).           */
static void bgm_revolume_held(int ch) {
    for (int i = 0; i < BGM_MAX_VOICES; i++) {
        BgmLiveVoice *v = &g_bgmVoice[i];
        if (!v->inUse || !v->held || v->channel != ch) continue;
        v->gain = v->gainBase * bgm_stream_cc7_factor(v->channel) *
                  bgm_express_factor(v->channel);
    }
}

/* pitch_bend (smf_io.c:1803-1807) + the sounding-voice re-pitch
 * (pitch_calc :448-474 with the mod/vib/porta terms at their 0
 * defaults — phase 2 — so the re-pitch lands AT the event; the engine
 * re-runs per 60 Hz frame but the value only changes at events).     */
static void kdt_pitch_bend_ev(int ch, int val) {
    ch &= 15;
    g_kdt.pbend[ch] = val & 0x7F;
    for (int i = 0; i < BGM_MAX_VOICES; i++) {
        BgmLiveVoice *v = &g_bgmVoice[i];
        if (!v->inUse || !v->playing || v->channel != ch) continue;
        int temp = ((v->noteWk & 0x7F) << 7) +
                   kdt_pitch_bend_calc(v->bendMin, v->bendMax,
                                       g_kdt.pbend[ch]);
        v->pitch = kdt_pitch_cap((int)kdt_note2_pitch(
            temp >> 7, temp & 0x7F, v->center, v->shift));
    }
}

/* key_off → the port's release (the bgm_release twin — the pedal gate
 * is corpus-dead, 0 CC64 rows)                                       */
static void kdt_key_off_ev(int ch, int note) { bgm_release(ch & 15, note); }

/* the live key_on (smf_io.c:905-1219): the compaction (:918-924), the
 * per-tone key-range pick (:928-933 — EVERY tone fires, the
 * SdVoKeyOn every-tone law), the VAG address (:1057-1062), the ADSR
 * pair (:1070-1084), the key-on pitch WITH the standing bend
 * (:1163-1173 — bend_mode_10 is 0 on the corpus, the < 0x40 arm), the
 * gain law (the documented player simplification — the baked twin,
 * sh1_bgm.c:1904-1905) — landing on the port's own slot law.          */
static void kdt_key_on(int ch, int note, int vel) {
    ch &= 15;
    int progNo = g_kdt.prog[ch];
    int cp = 0;
    if (progNo > 0 && progNo < 128)
        for (int i = 0; i < progNo; i++)
            if (g_kdt.vabProgTones[i] != 0) cp++;
    int tones = (progNo >= 0 && progNo < 128) ? g_kdt.vabProgTones[progNo] : 0;
    int keyOnSeq = ++g_bgmKeyOnSeq;
    for (int tone = 0; tone < tones && tone < 16; tone++) {
        int idx = cp * 16 + tone;
        if (idx >= 16 * g_kdt.vabPs) break;   /* past the on-disk VagAtr
                                               * array (never shipped)  */
        const unsigned char *atr = g_kdt.vab + 0x820 + idx * 32;
        int vag = (int)(atr[22] | (atr[23] << 8));
        int mn = atr[6], mx = atr[7];
        if (vag == 0 || note < mn || note > mx) continue;
        int center = atr[4], shift = atr[5];
        int pbmin = atr[12], pbmax = atr[13];
        int adsr1 = atr[16] | (atr[17] << 8);
        int adsr2 = atr[18] | (atr[19] << 8);
        int toneVol = atr[2];
        /* the key-on pitch: (note_wk<<7) + pitch_bend_calc (:1166-1169) */
        int temp = ((note & 0x7F) << 7) +
                   kdt_pitch_bend_calc(pbmin, pbmax, g_kdt.pbend[ch]);
        int pitch = (int)kdt_note2_pitch(temp >> 7, temp & 0x7F,
                                         center, shift);
        /* the payload: the VAG slice (smf_io.c:1057-1062) */
        long off = (long)g_kdt.vabBodyOff;
        long len;
        if (vag < 1 || vag > 255) continue;
        for (int i = 0; i < vag; i++) off += 8L * g_kdt.vabSizeTab[i];
        len = 8L * g_kdt.vabSizeTab[vag];
        int ci = (off + len <= (long)g_kdt.vabSize && len > 0)
            ? bgm_pcm_cache_raw(vag, pitch, g_kdt.vab + off, (int)len) : -1;
        if (ci < 0) { g_bgmStatDrops++; continue; }  /* payload-less    */
        int stolen = 0;
        int slot = bgm_voice_alloc(ch, note, keyOnSeq, &stolen);
        BgmLiveVoice *v = &g_bgmVoice[slot];
        if (v->inUse && v->playing) {
            if (stolen) g_bgmStatSteals++;
            else g_bgmStatRekeys++;
        }
        v->inUse = 1;
        v->playing = 1;
        v->channel = ch;
        v->note = note;
        v->evSeq = keyOnSeq;
        v->startSeq = ++g_bgmSeq;
        v->pcm = &g_bgmCache[ci];
        v->pitch = kdt_pitch_cap(pitch);
        v->gainBase = ((double)vel / 127.0) * ((double)toneVol / 127.0) *
                      (1.0 / 32.0);
        v->gain = v->gainBase * bgm_stream_cc7_factor(ch) *
                  bgm_express_factor(ch);
        v->held = 1;
        v->counter = 0;
        v->bendMin = pbmin;
        v->bendMax = pbmax;
        v->center = center;
        v->shift = shift;
        v->noteWk = note;
        sh1_adsr_set_regs(&v->adsr, (unsigned)adsr1, (unsigned)adsr2);
        sh1_adsr_key_on(&v->adsr);
        v->looping = (v->pcm->sustain && v->pcm->loopStart >= 0 &&
                      v->pcm->loopEnd > v->pcm->loopStart) ? 1 : 0;
        g_bgmStatStarts++;
        if (g_kdtTrace)
            printf("[kdtlive] vo p=%d t=%d tr=%d vag=%d tone=%d "
                   "pitch=%d vol=%d adsr=%d,%d\n", g_kdtPass,
                   (int)g_kdtCurTick, g_kdtTraceTr, vag, tone,
                   (int)v->pitch, toneVol, adsr1, adsr2);
    }
    g_bgmStatNoteOns++;
}

/* chanmessage 0xB0's CC family (smf_mid.c:438-531 + the control_change
 * consumers, smf_io.c:1437-1794). The NRPN 0x10 boilerplate rows land
 * in the default no-op arm exactly as the engine no-ops them.         */
static void kdt_control_ev(KdtTrack *p, int ctrl, int val) {
    int ch = p->midiCh & 15;
    if (ctrl == 0x63) {
        if (val == 0x14) g_kdt.loopFlag = 2;   /* the capture request  */
        else if (val == 0x1E) g_kdt.loopFlag = 1;  /* the jump request */
    }
    if (ctrl == 0x06 && g_kdt.nrpnMsb[ch] == 0x14) {
        /* the finite-loop count law (smf_mid.c:511-528): CC6 while the
         * 0x14 select stands writes loop_count on ALL tracks          */
        for (int tr = 0; tr < g_kdt.tracks; tr++)
            g_kdt.tr[tr].loopCount = (unsigned char)val;
    }
    switch (ctrl) {
        case 0x62: g_kdt.nrpnLsb[ch] = val; break;  /* smf_io.c:1731-1737 */
        case 0x63: g_kdt.nrpnMsb[ch] = val; break;
        case 0x07: g_bgmCc7[ch] = val & 0x7F; bgm_revolume_held(ch); break;
        case 0x0B: g_bgmExpress[ch] = val; bgm_revolume_held(ch); break;
        default: break;  /* data-only: CC91 (the convolver is unported,
                          * W136-T3), CC118 (no consumer), CC10/CC15/16
                          * (the mono mix, sh1_audio.c:7283), CC1 (phase
                          * 2), CC12, CC126/CC64 (0 corpus rows), the
                          * CC6 data-entry rows (smf_data_entry NOT
                          * ported — the documented NRPN 0x10 no-op)   */
    }
}

/* readtrack2 (smf_mid.c:614-684) — returns the chain flag. On EOF the
 * engine's egetc -1 flows through the same bit tests (c&0x80 true,
 * c&0x7F == 0x7F → the end-of-track arm) — mirrored verbatim.         */
static int kdt_readtrack2(KdtTrack *p, int tr) {
    int c = kdt_getc(p);
    int c1 = 0;
    g_kdtTraceTr = tr;
    g_kdtCurTick = p->tick;
    g_bgmStatFired++;   /* the walk-stat twin of the baked cursor walk */
    if (!(c & 0x80)) {
        c1 = kdt_getc(p);
        if ((c1 & 0x7F) != 0) {
            kdt_key_on(p->midiCh, c & 0x7F, c1 & 0x7F);
            kdt_trace_ev("noteOn", p->midiCh & 15, c & 0x7F, c1 & 0x7F,
                         -1, -1, g_kdt.prog[p->midiCh & 15]);
        } else {
            kdt_key_off_ev(p->midiCh, c & 0x7F);
            kdt_trace_ev("noteOff", p->midiCh & 15, c & 0x7F, 0, -1, -1,
                         g_kdt.prog[p->midiCh & 15]);
        }
        p->statusVal = (unsigned char)c;
        return (c1 & 0x80) > 0;
    }
    switch (c & 0x7F) {
        case 0x4A:
            kdt_key_off_ev(p->midiCh, p->statusVal);
            kdt_trace_ev("keyOff", p->midiCh & 15, p->statusVal, -1, -1,
                         -1, -1);
            return 0;
        case 0x4B:
            kdt_key_off_ev(p->midiCh, p->statusVal);
            kdt_trace_ev("keyOff", p->midiCh & 15, p->statusVal, -1, -1,
                         -1, -1);
            return 1;
        case 0x47: {
            c1 = kdt_getc(p);
            int t2 = ((c1 & 0x7F) * 2) + 2;
            if (t2 < 1) {   /* unreachable via the law (min 2) — the
                            * defensive clamp: the engine would hang   */
                LOG_WARN("[bgm] kdt: tempo2 %d clamped to 1 (a hostile "
                         "0x47 operand)\n", t2);
                t2 = 1;
            }
            for (int k = 0; k < g_kdt.tracks; k++)
                g_kdt.tr[k].tempo2 = (unsigned)t2;
            kdt_trace_ev("tempo", -1, -1, -1, -1, c1 & 0x7F, -1);
            break;
        }
        case 0x48:
            c1 = kdt_getc(p);
            kdt_pitch_bend_ev(p->midiCh, c1 & 0x7F);
            kdt_trace_ev("pitchBend", p->midiCh & 15, -1, -1, -1,
                         c1 & 0x7F, -1);
            break;
        case 0x49:
            c1 = kdt_getc(p);
            g_kdt.prog[p->midiCh & 15] = c1 & 0x7F;
            kdt_trace_ev("programChange", p->midiCh & 15, -1, -1, -1,
                         c1 & 0x7F, -1);
            break;
        case 0x46:
            c1 = kdt_getc(p);
            p->midiCh = (unsigned char)(c1 & 0xF);   /* file_no 0      */
            kdt_trace_ev("midiChannel", p->midiCh, -1, -1, -1, -1, -1);
            break;
        case 0x7F:
            c1 = kdt_getc(p);
            p->eof = 1;
            kdt_trace_ev("endOfTrack", -1, -1, -1, -1, -1, -1);
            break;
        default:
            c1 = kdt_getc(p);
            kdt_control_ev(p, c & 0x7F, c1 & 0x7F);
            kdt_trace_ev("controlChange", p->midiCh & 15, -1, -1,
                         c & 0x7F, c1 & 0x7F, -1);
            break;
    }
    return (c1 & 0x80) > 0;
}

/* the midi_file_out KDT arm (smf_mid.c:806-846) — the SdSeqPlay
 * re-init. loop_count resets to 0 (the fresh session; the engine's
 * global would leak across songs — the corpus always re-arms it via
 * the CC6/capture laws before the end marker, so this is exact).      */
static void kdt_seq_start(void) {
    int loc = g_kdt.dataStart;
    g_kdt.acc = 0.0;
    g_kdt.loopFlag = 0;
    g_kdt.beat = g_kdt.beatWk = 0;
    for (int tr = 0; tr < g_kdt.tracks; tr++) {
        KdtTrack *p = &g_kdt.tr[tr];
        p->dataLoc = (unsigned)loc;
        p->trackEnd = (unsigned)(loc + g_kdt.trSize[tr]);
        loc += g_kdt.trSize[tr];
        p->tempo14 = p->tempo2 = 104;        /* smf_mid.c:827          */
        p->loopPoint = p->dataLoc;
        p->eof = p->eofWk = 0;
        p->statusVal = p->statusWk = 0;
        p->hosei = p->hoseiWk = 0;
        p->loopCount = 0;
        p->midiCh = 0;             /* the SMF zero-init (:602-604 twin) */
        p->delta = kdt_readvar(p);
        p->tick = p->tickWk = 0;
        if (g_kdt.division) kdt_delta_conv(p);
        p->tick += p->delta;   /* the shadow (the bake's first delta
                                * add, kdt_bgm.py:607-609 — the raw
                                * delta when time_flag == 0)           */
    }
}

/* midi_smf_main (smf_mid.c:852-979) — ONE accumulator step (one of the
 * 10 per-vsync runs). mf_format_524 == 1 for KDT (readheader :277) —
 * the beat counter bumps on track 1's wrap.                            */
static void kdt_accum_step(void) {
    for (int tr = 0; tr < g_kdt.tracks; tr++) {
        KdtTrack *p = &g_kdt.tr[tr];
        if (p->eof) continue;                 /* :871                 */
        p->tempo14 += p->tempo2;              /* :873 (u16 domain; the
                                               * values stay < 512)   */
        if (p->tempo14 > 0xFF) {              /* :875                 */
            p->tempo14 &= 0xFFu;
            if (tr == 1) g_kdt.beat++;        /* :879-882             */
            if (p->delta != 0) {
                p->delta--;                   /* :884-887             */
            } else {
                do {                          /* :890-919             */
                    if (!kdt_readtrack2(p, tr)) {
                        if (p->eof) break;
                        p->delta = kdt_readvar(p);
                        if (g_kdt.division) kdt_delta_conv(p);
                        p->tick += p->delta;  /* the shadow            */
                    } else if (p->eof) {
                        break;
                    }
                } while (p->delta == 0);
                if (p->delta != 0) p->delta--;     /* :921-924        */
            }
        }
    }
    /* the loop-flag block (:931-973) — runs at the END of the step in
     * which the marker fired                                             */
    if (g_kdt.loopFlag == 2) {
        for (int tr = 0; tr < g_kdt.tracks; tr++) {
            KdtTrack *p = &g_kdt.tr[tr];
            p->loopCount = 127;               /* :939                 */
            p->loopPoint = p->dataLoc;        /* :940 (AFTER the batch
                                               * read+decremented the
                                               * next delta)          */
            p->deltaWk = p->delta;
            p->hoseiWk = p->hosei;
            p->eofWk = p->eof;
            p->statusWk = p->statusVal;
            p->tickWk = p->tick;              /* the shadow save       */
        }
        g_kdt.beatWk = g_kdt.beat;            /* :963-965              */
        if (g_kdtTrace)
            printf("[kdtlive] cap p=%d t=%d step=%ld\n", g_kdtPass,
                   (int)g_kdt.tr[0].tickWk, g_kdtSteps);
    } else if (g_kdt.loopFlag == 1) {
        int jumped = 0;
        for (int tr = 0; tr < g_kdt.tracks; tr++) {
            KdtTrack *p = &g_kdt.tr[tr];
            if (p->loopCount != 0) {          /* :948                 */
                if (p->loopCount < 127) p->loopCount--;  /* :950-953  */
                p->dataLoc = p->loopPoint;
                p->delta = p->deltaWk;
                p->hosei = p->hoseiWk;
                p->eof = p->eofWk;
                p->statusVal = p->statusWk;
                p->tick = p->tickWk;          /* the shadow restore    */
                jumped = 1;
            }
        }
        g_kdt.beat = g_kdt.beatWk;            /* :967-970 (unconditional)*/
        if (jumped && g_kdtTrace)
            printf("[kdtlive] jump p=%d at=%d step=%ld\n", g_kdtPass,
                   (int)g_kdtCurTick, g_kdtSteps);
        if (jumped) {
            g_bgmLoops++;
            g_kdtPass++;
        }
    }
    g_kdt.loopFlag = 0;                       /* :972                  */
}

/* the smf_vsync twin (smf_main.c:131-157): dt seconds of the 600 Hz
 * accumulator grid — 10 steps per 60 Hz vsync; the fractional acc
 * carries the remainder (the documented sub-2 ms jitter divergence,
 * zero long-term drift).                                               */
static void bgm_kdt_tick(double dt) {
    g_kdt.acc += dt * 600.0;
    if (g_kdt.acc > 600.0) g_kdt.acc = 600.0;   /* a huge-dt clamp     */
    while (g_kdt.acc >= 1.0) {
        g_kdt.acc -= 1.0;
        kdt_accum_step();
        g_kdtSteps++;
        if (!g_bgmPlaying) break;
    }
}

/* the per-track live-state probe (the live no-loop exhaustion — the
 * midi_smf_stat SEQ_END law's twin, smf_mid.c:992-1005) */
static int kdt_all_eof(void) {
    for (int tr = 0; tr < g_kdt.tracks; tr++)
        if (!g_kdt.tr[tr].eof) return 0;
    return 1;
}

/* bgm_kdt_load — the SdSeqOpen + midi_file_out twin at parse: decode
 * the embed, validate the headers (the W102 reject-not-crash law — a
 * hostile block falls back to the baked events[] path, loudly), build
 * the VAB view. aud->bgm = the bgm node. Returns 1 = live armed.     */
static int bgm_kdt_load(const JValue *bgm) {
    const JValue *kj = jget(bgm, "kdt");
    const JValue *vj = jget(bgm, "vab");
    const char *kb = kj ? jstr(kj, "kdtBytes", "") : NULL;
    const char *vb = vj ? jstr(vj, "vabBytes", "") : NULL;
    if (!kb || !kb[0] || !vb || !vb[0]) return 0;   /* no live source */
    int kn = (int)(strlen(kb) * 3 / 4) + 4;
    int vn = (int)(strlen(vb) * 3 / 4) + 4;
    unsigned char *kbuf = (unsigned char *)malloc((size_t)kn);
    unsigned char *vbuf = (unsigned char *)malloc((size_t)vn);
    if (!kbuf || !vbuf) { free(kbuf); free(vbuf); return 0; }
    int ksz = sh_b64_decode(kb, kbuf, kn);
    int vsz = sh_b64_decode(vb, vbuf, vn);
    if (ksz < 0x50 || vsz < 0x40) goto reject;
    if (memcmp(kbuf, "KDT1", 4) != 0 && memcmp(kbuf, "KDT ", 4) != 0)
        goto reject;                      /* the magic (libsd.h:22-23)  */
    {
        unsigned size4 = kbuf[4] | (kbuf[5] << 8) | (kbuf[6] << 16) |
                         ((unsigned)kbuf[7] << 24);
        unsigned div = kbuf[8] | (kbuf[9] << 8) | (kbuf[10] << 16) |
                       ((unsigned)kbuf[11] << 24);
        unsigned trk = kbuf[12] | (kbuf[13] << 8) | (kbuf[14] << 16) |
                       ((unsigned)kbuf[15] << 24);
        if (trk < 1) goto reject;         /* a degenerate header        */
        if (trk > 32) trk = 32;           /* the cap, smf_mid.c:271-274 */
        int kdt1 = (kbuf[3] == '1');
        int dataStart = kdt1 ? 0x10 + (int)trk * 2 : 0x50;
        int dataSize = (size4 < (unsigned)ksz) ? (int)size4 : ksz;
        if (size4 > (unsigned)ksz)
            LOG_WARN("[bgm] kdt: size_4 %u > kdtBytes %d — clamped "
                     "(a hostile embed; the engine would read past its "
                     "buffer)\n", size4, ksz);
        if (dataStart > dataSize) goto reject;
        if (memcmp(vbuf, "pVAB", 4) != 0 &&
            memcmp(vbuf, "pBAV", 4) != 0) goto reject;   /* the VAB —
                                              * the MusicKeys banks ship
                                              * the byte-swapped magic
                                              * (KdtVab, kdt_bgm.py:753)*/
        {
            unsigned fsize = vbuf[12] | (vbuf[13] << 8) | (vbuf[14] << 16) |
                             ((unsigned)vbuf[15] << 24);
            int ps = vbuf[0x12] | (vbuf[0x13] << 8);
            if (fsize > (unsigned)vsz) goto reject;      /* hostile     */
            if (ps < 1 || 0xA20 + ps * 0x200 + 0x200 > (int)fsize)
                goto reject;               /* the VH bounds (KdtVab)    */
            /* commit */
            memset(&g_kdt, 0, sizeof g_kdt);
            g_kdt.kdt = kbuf; g_kdt.kdtSize = ksz;
            g_kdt.vab = vbuf; g_kdt.vabSize = (int)fsize;
            g_kdt.tracks = (int)trk;
            g_kdt.division = (int)div;
            g_kdt.dataStart = dataStart;
            g_kdt.dataSize = dataSize;
            for (int i = 0; i < (int)trk; i++) {
                int o = 16 + i * 2;
                if (o + 1 >= ksz) goto reject_late;
                g_kdt.trSize[i] = (unsigned short)(kbuf[o] |
                                                   (kbuf[o + 1] << 8));
            }
            long sum = dataStart;
            for (int i = 0; i < (int)trk; i++) sum += g_kdt.trSize[i];
            if (sum > (long)dataSize) {
                LOG_WARN("[bgm] kdt: tr_size sum %ld > size_4 %d — the "
                         "reject (a hostile embed)\n", sum, dataSize);
                goto reject_late;
            }
            g_kdt.vabPs = ps;
            g_kdt.vabBodyOff = 0xA20 + ps * 0x200;
            for (int i = 0; i < 128; i++)
                g_kdt.vabProgTones[i] = vbuf[0x20 + i * 16];
            {
                int so = 0x820 + ps * 0x200;
                if (so + 512 > (int)fsize) goto reject_late;
                for (int i = 0; i < 256; i++)
                    g_kdt.vabSizeTab[i] = (unsigned short)(
                        vbuf[so + i * 2] | (vbuf[so + i * 2 + 1] << 8));
            }
            for (int c = 0; c < 16; c++) {  /* the smf_midi boot seeds  */
                g_kdt.prog[c] = 0;          /* (smf_io.c:680-704: pbend
                                              * 0x40, prog 0)         */
                g_kdt.pbend[c] = 0x40;
                g_kdt.nrpnMsb[c] = g_kdt.nrpnLsb[c] = 0;
            }
            kdt_pitch_init();
            kdt_seq_start();
            return 1;
        }
    }
reject_late:
    free(g_kdt.kdt);
    free(g_kdt.vab);
    memset(&g_kdt, 0, sizeof g_kdt);
    return 0;
reject:
    free(kbuf);
    free(vbuf);
    LOG_WARN("[bgm] kdt: the live source REJECTED (a hostile kdtBytes/"
             "vabBytes block) — the baked events[] path stays armed "
             "(the W102 reject-not-crash law)\n");
    return 0;
}

/* the FOGPOC_KDTDUMP trace walk (the bgm_selfcheck pattern): start +
 * tick at the 60 Hz cadence (10 accumulator steps per call — the
 * engine's own vsync form) until the pass cap (FOGPOC_KDTPASSES,
 * default 2 loop passes), the wall cap (FOGPOC_KDTWALK seconds,
 * default 620 — the 600 s session cap inside sh1_bgm_tick stops an
 * infinite loop first), or every track's EOF. Leaves the song stopped
 * + the stats zeroed (the integrator's own start re-arms it).        */
static void kdt_trace_walk(void) {
    const char *ws = getenv("FOGPOC_KDTWALK");
    const char *ps = getenv("FOGPOC_KDTPASSES");
    double walkS = ws ? atof(ws) : 620.0;
    int passCap = ps ? atoi(ps) : 2;
    if (!(walkS > 0.0)) walkS = 620.0;
    if (passCap < 1) passCap = 2;
    printf("[kdtlive] kdt live=%d tracks=%d div=%d size_4=%d kdtBytes=%d "
           "vabBytes=%d\n", g_bgmKdtLive, g_kdt.tracks, g_kdt.division,
           g_kdt.dataSize, g_kdt.kdtSize, g_kdt.vabSize);
    g_kdtTrace = 1;
    g_kdtTraceEvents = 0;
    g_kdtSteps = 0;
    sh1_bgm_start();
    double dt = 1.0 / 60.0;
    double simS = 0.0;
    while (g_bgmPlaying && simS < walkS && g_kdtPass <= passCap &&
           !kdt_all_eof()) {
        sh1_bgm_tick(dt);
        simS += dt;
    }
    int loops = g_bgmLoops;
    printf("[kdtlive] walk steps=%ld secs=%.3f loops=%d events=%ld "
           "pass=%d eofall=%d playing=%d\n", g_kdtSteps, simS, loops,
           g_kdtTraceEvents, g_kdtPass, kdt_all_eof(), g_bgmPlaying);
    g_kdtTrace = 0;
    sh1_bgm_stop();
    bgm_all_off();
    bgm_stat_reset();
    g_kdtPass = 1;
    g_bgmLoops = 0;
    g_bgmClock = 0.0;
    g_bgmSession = 0.0;
}

static void bgm_fire(const BgmEvent *ev) {
    if (ev->type == BGMEV_NOTEON) {
        g_bgmStatNoteOns++;
        int keyOnSeq = ++g_bgmKeyOnSeq;
        for (int k = 0; k < ev->nVoices; k++) {
            const BgmEventVoice *evv = &g_bgmEventVoices[ev->firstVoice + k];
            if (evv->cacheIdx < 0) { g_bgmStatDrops++; continue; } /* no payload */
            int stolen = 0;   /* W189-I: which pass took the slot      */
            int slot = bgm_voice_alloc(ev->channel, ev->note, keyOnSeq,
                                       &stolen);
            BgmLiveVoice *v = &g_bgmVoice[slot];
            if (v->inUse && v->playing) {
                /* W189-I: a rekey = the identity pass (pass 1)
                 * retriggering a held (channel,note) voice (the W137
                 * documented deviation); a steal = the oldest pass
                 * (pass 3) taking a LIVE voice. The old evSeq!=keyOnSeq
                 * test never reached its else (see bgm_voice_alloc),
                 * so steals was dead at 0 and every oldest-steal
                 * inflated the rekey count.                          */
                if (stolen) g_bgmStatSteals++;   /* the oldest steal */
                else g_bgmStatRekeys++;          /* the retrigger    */
            }
            const BgmPcm *pcm = &g_bgmCache[evv->cacheIdx];
            v->inUse = 1;
            v->playing = 1;
            v->channel = ev->channel;
            v->note = ev->note;
            v->evSeq = keyOnSeq;
            v->startSeq = ++g_bgmSeq;
            v->pcm = pcm;
            /* W110: the SPU pitch register (the counter advance,
             * spu.c:672-673: step = std::min(step, 0x3FFF)) + the key-on
             * counter reset (spu.c:516: counter.bits = 0)             */
            v->pitch = (evv->pitch > 0x3FFF) ? 0x3FFFu
                          : (evv->pitch < 0 ? 0u : (unsigned)evv->pitch);
            /* W137: the unmanaged-channel stream CC7 rides the voice's
             * key-on gain — the engine bakes volume_calc's mvol_3 term
             * (smf_io.c:310) into the voice AT KEY-ON (smf_io.c:1148);
             * every corpus CC7 precedes every note, so consuming the
             * tracker at fire time is exact for the corpus (a later CC7
             * would re-volume sounding voices, smf_io.c:1783-1793 — the
             * corpus carries none, the documented latent). W219: the
             * express_5 product term (the same smf_io.c:310 product)
             * rides EVERY channel's key-on — all 40 KDTs carry CC11
             * rows (B/B2/Z3 mid-song; the rest head-latched before the
             * first note), so the re-volume below consumes the
             * trackers live. */
            v->gainBase = evv->gain;
            v->gain = evv->gain * bgm_stream_cc7_factor(ev->channel) *
                      bgm_express_factor(ev->channel);
            v->held = 1;   /* W219: stat_16 set at key-on (smf_io.c:14) */
            v->counter = 0;
            /* W111: the key-on writes the tone's own ADSR pair (the
             * key_on law, smf_io.c:1064-1073) — the envelope starts its
             * Attack from level 0 (Voice::KeyOn, spu.c:513-530). A
             * pair-less voice keeps the flat W110 law exactly.        */
            sh1_adsr_set_regs(&v->adsr, (unsigned)evv->adsr1,
                              (unsigned)evv->adsr2);
            sh1_adsr_key_on(&v->adsr);
            /* the sustain loop while it carries one (the SPU 0x04/0x01/0x02
             * block flags — the decode records them); key-off releases it */
            v->looping = (pcm->sustain && pcm->loopStart >= 0 &&
                          pcm->loopEnd > pcm->loopStart) ? 1 : 0;
            g_bgmStatStarts++;
        }
    } else if (ev->type == BGMEV_NOTEOFF || ev->type == BGMEV_KEYOFF) {
        bgm_release(ev->channel, ev->note);
    } else if (ev->type == BGMEV_OTHER && ev->cc7 >= 0) {
        /* W137: the stream's own CC7 event — the tracker update (the
         * engine's control_change case 0x7, smf_io.c:1548-1552). Only
         * UNMANAGED channels consume it (at note fire, above); a managed
         * channel's next per-frame layer write supersedes it. */
        g_bgmCc7[ev->channel & 15] = ev->cc7;
    } else if (ev->type == BGMEV_OTHER && ev->express >= 0) {
        /* W219: the stream's CC11 (expression) event — the engine's
         * control_change case 0xB (smf_io.c:1568-1572: express_5 = c2 +
         * set_midi_info) + the vol_flag re-volume (smf_io.c:1783-1793:
         * the channel's HELD voices — stat_16 != 0, the key_off clear
         * at :1245 excludes the release tails — re-run volume_calc,
         * the whole smf_io.c:310 product with the CURRENT trackers,
         * and smf_vol_set writes it live; a release-tail voice keeps
         * its pre-CC11 volume). The recompute is from gainBase (the
         * engine re-reads the key-on-constant pvol/tvol/vel from the
         * port state — constant per voice, so gainBase is exact) and
         * NEVER compounds (two CC11s land at the last value's factor). */
        int ch = ev->channel & 15;
        g_bgmExpress[ch] = ev->express;
        for (int i = 0; i < BGM_MAX_VOICES; i++) {
            BgmLiveVoice *v = &g_bgmVoice[i];
            if (!v->inUse || !v->held || v->channel != ch) continue;
            v->gain = v->gainBase * bgm_stream_cc7_factor(v->channel) *
                      bgm_express_factor(v->channel);
        }
    }
    /* the remaining data-only kinds (tempo/programChange/pitchBend/...)
     * ride the stream for the consumers — the player has nothing to
     * fire for them                                                      */
}

void sh1_bgm_tick(double dt) {
    if (!g_bgmPlaying || g_bgmDisabled) return;
    /* W2-D: the Sd_BgmStop fade step — volumeBgmToSet -= Q7(1/32) = 4
     * per task update (sd_call.c:741-745). The task runs once per
     * MainLoop iteration, 30 Hz in gameplay (game_main.c:214 +
     * g_IntervalVBlanks=2, game_sys_states.c:90), and the full scale is
     * volumeBgm 40 (sd_call.c:375/:804), so the 0..1 master ramps at
     * 4/40 * 30 = 3.0/s; the hard stop at <= 0 (Sd_BgmStopStep,
     * sd_call.c:747-753). dt-based so the audio-callback cadence and the
     * frame loops land the same rate.                                  */
    if (g_bgmStopping) {
        g_bgmStopVol -= dt * g_bgmStopRate;
        if (g_bgmStopVol <= 0.0) {
            /* W135-A6: the CROSSFADE's completion — the engine's case-2
             * Sd_BgmSet moment (bgm_utils.c:51-58): the pending song
             * takes over as the fade hits zero. The port's one-pool
             * form: the old song's fade runs to zero, THEN the new song
             * starts (the engine overlaps them for the ~0.3 s the load
             * task takes — the one-voice-pool port cannot cross-fade
             * two songs at once; the end state + the 0.67 s fade law
             * are exact, the overlap is the documented divergence). */
            if (g_bgmCrossPending && g_bgmHavePending()) {
                bgm_pending_swap();
                sh1_bgm_start();
                g_bgmCrossPending = 0;
                g_bgmStopping = 0;
                g_bgmSdFadeSpeed = 0;   /* Sd_BgmStopStep, sd_call.c:762 */
                LOG_DBG("[bgm] the crossfade completes: the pending song "
                       "starts (%s -> %s, the Sd_BgmSet moment, "
                       "bgm_utils.c:51-58)\n",
                       g_bgmPrevCmd[0] ? g_bgmPrevCmd : "?",
                       sh1_bgm_track());
                return;
            }
            g_bgmStopping = 0;
            g_bgmStopRate = 3.0;
            g_bgmSdFadeSpeed = 0;       /* Sd_BgmStopStep, sd_call.c:762 */
            g_bgmPlaying = 0;
            bgm_all_off();
            return;
        }
    }
    g_bgmClock += dt;
    g_bgmSession += dt;
    if (g_bgmSession >= BGM_SESSION_CAP) {   /* the viewer session cap */
        sh1_bgm_stop();
        return;
    }
    /* W109: the LAYER FADE — the per-frame Bgm_LayersUpdate walk
     * (bgm_update.c:195-215). The engine's two directions are NOT the
     * same speed: turn-ON advances at FP_MULTIPLY(g_DeltaTimeRaw,
     * fadeSpeed, Q12_SHIFT - 1) = (dt*fade)>>11 — TWICE the plain
     * product (the decomp's own "@hack Should be multiplied by 2"
     * note at bgm_update.c:211 — the doubling is the shipped law);
     * turn-OFF at Q12_MULT = (dt*fade)>>12 (bgm_update.c:217). With
     * Q12(0.1) the game's fade-in completes in ~5 s, not 10. Layer 1
     * (slot 0) = the master — the whole-BGM fade-in at boot. The
     * target-snap clamp mirrors bgm_update.c:222-237. */
    /* W149: the volumeBgm -> volumeBgmToSet smoothing (sd_call.c:1764-1781)
     * — the engine moves the SMOOTHED master ONE unit per task update
     * (30 Hz) toward the target, snapping once |diff| < VOL_EPSILON =
     * Q7(1/64) = 2 units of the 0..40 scale (sd_call.c:1688/:1767-1781).
     * In the 0..1 master domain: 1/40 per 30 Hz tick = 0.75/s, snap at
     * 2/40 = 0.05. 40 -> 24 therefore lands on the 15th tick (40-15 =
     * 25, |25-24| = 1 < 2 -> snap to 24) — 0.5 s, the engine's own
     * duck ramp. The fade consumer's branch (sd_call.c:1739-1763) OWNS
     * volumeBgmToSet while bgmFadeSpeed != 0, so the smoothing is the
     * `else if` exactly as the decomp has it.                        */
    if (g_bgmSdFadeSpeed != 0) {
        /* the fade branch owns the master (the port's stop/crossfade
         * ramps below); the smoothing stands down as in the engine. */
        g_bgmVolAccum = 0.0;
    } else {
        /* one whole unit per 30 Hz task update — the engine runs the
         * tail ONCE per MainLoop iteration (game_main.c:214), so a
         * frame worth of dt is `dt * 30` updates.                    */
        g_bgmVolAccum += dt * 30.0;
        if (g_bgmVolAccum > 30.0) g_bgmVolAccum = 30.0;  /* a 1 s cap  */
        while (g_bgmVolAccum >= 1.0) {
            g_bgmVolAccum -= 1.0;
            if (g_bgmVolSet == g_bgmVolTarget) continue;
            if (g_bgmVolSet < g_bgmVolTarget) {
                g_bgmVolSet++;
                if (g_bgmVolTarget - g_bgmVolSet < BGM_VOL_EPS)
                    g_bgmVolSet = g_bgmVolTarget;   /* VOL_EPSILON snap */
            } else {
                g_bgmVolSet--;
                if (g_bgmVolSet - g_bgmVolTarget < BGM_VOL_EPS)
                    g_bgmVolSet = g_bgmVolTarget;   /* VOL_EPSILON snap */
            }
        }
    }
    if (g_bgmHaveLayerLaw && dt > 0.0) {
        double adv = dt * g_bgmFadeSpeed;
        if (adv > 1.0) adv = 1.0;              /* a huge dt clamps      */
        for (int s = 0; s < BGM_LAYER_SLOTS; s++) {
            double t = g_bgmLayerTarget[s];
            double v = g_bgmLayerVol[s];
            if (v < t) {
                v += 2.0 * adv;                /* the ON rate: (dt*fade)>>11 */
                if (v > t) v = t;
            } else if (v > t) {
                v -= adv;                      /* the OFF rate: (dt*fade)>>12 */
                if (v < t) v = t;
            }
            g_bgmLayerVol[s] = v;
        }
    }
    /* W234: the LIVE source's walk — the smf_vsync accumulator twin
     * replaces the baked cursor walk (the divergence-closure item 1:
     * ticks, not emitted seconds; item 2: the capture/jump with
     * loop_count — finite loops, byte-offset precision, per-track eof).
     * The layer/master/stop machinery above is shared; the mixer and
     * the whole volume stack are untouched.                          */
    if (g_bgmKdtLive) {
        bgm_kdt_tick(dt);
        /* the live no-loop exhaustion (the baked law's twin — the
         * midi_smf_stat SEQ_END form, smf_mid.c:992-1005): every track
         * at EOF and nothing sounding */
        if (kdt_all_eof()) {
            int live = 0;
            for (int i = 0; i < BGM_MAX_VOICES; i++)
                if (g_bgmVoice[i].inUse && g_bgmVoice[i].playing) live++;
            if (!live) g_bgmPlaying = 0;
        }
        return;
    }
    /* one monotone pass: fire every event whose time <= clock, bounded by
     * the loop end. The loop body is (startTick, endTick] on every track:
     * the marker tick's events play ONCE (0x63/0x14 is the RETURN point
     * saved at the END of its tick — smf_mid.c:443-446 -> :937-945), the
     * end tick's events play, and nothing past the end tick does. The old
     * form fired the whole frame (including events past loopEnd) before
     * wrapping and rewound with `<` (replaying the marker tick every
     * loop); the frame remainder past the end marker was dropped. The
     * loop keeps the remainder and runs the pass again, exactly as the
     * engine's tick at the end marker jumps at the END of that tick
     * (smf_mid.c:471-476 -> :946-960). */
    for (;;) {
        double limit = g_bgmClock;
        if (g_bgmHaveLoop && limit > g_bgmLoopEndTime)
            limit = g_bgmLoopEndTime;
        while (g_bgmCursor < g_bgmEventCount &&
               g_bgmEvents[g_bgmCursor].time <= limit) {
            bgm_fire(&g_bgmEvents[g_bgmCursor]);
            g_bgmCursor++;
            g_bgmStatFired++;
        }
        if (!g_bgmHaveLoop || g_bgmClock <= g_bgmLoopEndTime)
            break;
        /* the frame remainder past the end marker rides into the new
         * pass; an empty/inverted loop would spin — refuse it.        */
        if (!(g_bgmLoopEndTime > g_bgmLoopStartTime))
            break;
        g_bgmClock = g_bgmLoopStartTime + (g_bgmClock - g_bgmLoopEndTime);
        g_bgmLoops++;
        g_bgmCursor = 0;
        /* the loop body starts STRICTLY after the start marker's tick:
         * skip events at/before loopStart (the old `<` replayed them). */
        while (g_bgmCursor < g_bgmEventCount &&
               g_bgmEvents[g_bgmCursor].time <= g_bgmLoopStartTime)
            g_bgmCursor++;
    }
    /* the no-loop exhaustion: all events fired and nothing sounding */
    if (g_bgmCursor >= g_bgmEventCount && !g_bgmHaveLoop) {
        int live = 0;
        for (int i = 0; i < BGM_MAX_VOICES; i++)
            if (g_bgmVoice[i].inUse && g_bgmVoice[i].playing) live++;
        if (!live) g_bgmPlaying = 0;
    }
}

/* ==================================================================== */
/* the start/stop lifecycle                                             */
/* ==================================================================== */
static void bgm_all_off(void) {          /* note-off all — the key_on law */
    for (int i = 0; i < BGM_MAX_VOICES; i++) {
        g_bgmVoice[i].inUse = 0;
        g_bgmVoice[i].playing = 0;
        g_bgmVoice[i].counter = 0;
    }
}

void sh1_bgm_start(void) {
    if (g_bgmDisabled || (g_bgmEventCount == 0 && !g_bgmKdtLive)) return;
    /* W149: a new song resets BOTH master variables to full scale —
     * func_80046A70 (the SdSeqPlay task) writes volumeBgm = 40 and
     * volumeBgmToSet = 40 (sd_call.c:726-727), clearing any duck that
     * the prior song's lines left standing.                          */
    g_bgmVolTarget   = BGM_VOL_FULL;
    g_bgmVolSet      = BGM_VOL_FULL;
    g_bgmVolAccum    = 0.0;
    g_bgmSdFadeSpeed = 0;          /* Sd_MidiChannelTaskUpdate, :704-706 */
    bgm_all_off();
    g_bgmClock = 0.0;          /* the clock = 0 (the song's time domain) */
    g_bgmCursor = 0;           /* the head; t=0 events fire on tick #1   */
    g_bgmSession = 0.0;
    g_bgmLoops = 0;
    /* W234: the SdSeqPlay twin — the live tracks re-init (the
     * midi_file_out KDT arm, smf_mid.c:806-846) on every fresh
     * session; the channel trackers (cc7/express/prog/pbend) keep
     * their parse/session values exactly as the baked path's do.      */
    if (g_bgmKdtLive) kdt_seq_start();
    /* W109: the fresh-boot layer state — Bgm_LayerGlobalVariablesMute
     * (events/bgm_update.c:54-63; the song-change case Sd_BgmControl
     * song_control.c:68-70) zeroes every layer volume before the
     * fade-in; the targets are
     * the parsed fresh-boot layer flags. Each sh1_bgm_start is a fresh
     * session (the arm / the room restore) — the fade runs from 0.   */
    for (int s = 0; s < BGM_LAYER_SLOTS; s++) g_bgmLayerVol[s] = 0.0;
    /* W2-D: a new song flushes any in-flight stop fade — the engine's
     * song change waits for the fade to complete before Sd_BgmSet
     * (song_control.c:68-73); the PoC's start silences the old voices
     * (bgm_all_off above) and starts the fresh session immediately —
     * the same end state on the PoC's own clock domain.               */
    g_bgmStopping = 0;
    g_bgmPlaying = 1;
}

void sh1_bgm_stop(void) {
    if (!g_bgmPlaying || g_bgmDisabled) {
        /* nothing sounding (or audio off): the hard form, exactly the
         * pre-W2-D behavior — the engine's task has nothing to fade   */
        g_bgmPlaying = 0;
        g_bgmStopping = 0;
        bgm_all_off();
        return;
    }
    /* the engine's fade-out (sd_call.c:739-754): Sd_BgmStop decrements
     * volumeBgmToSet — the ABSOLUTE master — by Q7(1/32) per task update
     * and only calls Sd_BgmStopStep (vol 0 + SdSeqStop) at <= 0. Arm the
     * ramp from the CURRENT master (the engine's own value); a master
     * already at 0 hard-stops this same update (the engine's <= 0 branch).
 * A repeated stop while stopping keeps the in-flight ramp (the task
     * re-runs the same step).                                            */
    if (!g_bgmStopping) {
        /* W149: the engine decrements volumeBgmToSet from WHATEVER stands
         * — a ducked master (24/40) included (sd_call.c:741-745).      */
        g_bgmStopVol = bgm_master_factor() * bgm_vol_master();
        if (g_bgmStopVol <= 0.0) {
            g_bgmStopping = 0;
            g_bgmPlaying = 0;
            bgm_all_off();
            return;
        }
        g_bgmStopping = 1;
    }
}

/* W135-A7: SD_BranchCTRL case 23 (sd_call.c:239-241) — the
 * bgmFadeSpeed = 2 form. The consumer (Sd_TaskPoolExecute's tail,
 * sd_call.c:1739-1763) owns the master while bgmFadeSpeed != 0:
 * volumeBgmToSet falls by 2 per task update on the 0..40 scale
 * (2/40 * 30 Hz = 1.5/s on the 0..1 master — the same rate the
 * crossfade arms, bgm_utils.c:44-49) and Sd_BgmStopStep (volume 0 +
 * SdSeqStop(0) + bgmFadeSpeed = 0, sd_call.c:760-766) runs at <= 0.
 * Unlike the crossfade there is NO pending song: the fade is to
 * SILENCE and the song stops. The corpus fire: CAFE's default clause
 * (map0_s01_events.c:459 — the cutscene END's own fade). The ramp
 * machinery is the W2-D stop form (sh1_bgm_stop's twin) at the
 * crossfade's own 1.5/s rate; an in-flight stop adopts the rate (the
 * engine's bgmFadeSpeed consumer owns the master while nonzero), and
 * an in-flight crossfade keeps its pending (the engine's SD_Call(23)
 * re-arms the SAME rate there — the pending song still starts at the
 * fade's zero, bgm_utils.c:51-58, exactly as the tick already runs). */
void sh1_bgm_fade_to_silence(void) {
    if (!g_bgmPlaying || g_bgmDisabled) return;   /* nothing to fade —
                                     * the engine's consumer has no
                                     * master to move (the <= 0 branch
                                     * is the hard-stop form below) */
    if (!g_bgmStopping) {
        /* W149: the fade decrements the CURRENT master, duck included
         * (sd_call.c:1750).                                           */
        g_bgmStopVol = bgm_master_factor() * bgm_vol_master();
        if (g_bgmStopVol <= 0.0) {
            g_bgmStopping = 0;
            g_bgmPlaying = 0;
            bgm_all_off();
            return;
        }
        g_bgmStopping = 1;
    }
    g_bgmStopRate = 1.5;
    g_bgmSdFadeSpeed = 2;      /* SD_Call(23), sd_call.c:238-240        */
    LOG_DBG("[bgm] the fade-to-silence engages (SD_Call(23): "
           "bgmFadeSpeed = 2 — the 1.5/s master ramp to Sd_BgmStopStep,"
           " sd_call.c:239-241/:1739-1763)\n");
}

int sh1_bgm_playing(void) { return g_bgmPlaying; }

/* ==================================================================== */
/* W153-A: THE SD_BranchCTRL BGM ROWS (the task map's case-0 family —     */
/* the dispatch in sh1_audio.c routes the raw tasks here)                */
/* ==================================================================== */
/* Sd_BgmStopTaskAdd (sd_call.c:733-737): midiChannelsVolTask = NO_VALUE
 * (the hold latch — Sd_MidiChannelTaskGet's == 0 gate at song_control.c:
 * 77 holds the pending set-up until the ramp completes and Sd_BgmStopStep
 * zeroes it, sd_call.c:763) + the pool task 8 = Sd_BgmStop (:739-755):
 * volumeBgmToSet -= Q7(1/32) = 4 per task update until <= 0 -> the hard
 * stop (Sd_BgmStopStep :757-764 — Sd_BgmVolumeSet(0,0) + SdSeqStop(0) +
 * bgmFadeSpeed = 0). The PoC's twin of the task 8 body IS sh1_bgm_stop
 * (the W2-D law: the 4/40-per-update ramp from the CURRENT master, duck
 * included — the engine's own ToSet semantics). The NO_VALUE latch has
 * no PoC twin (the PoC's BGM change waits via the crossfade's own pending
 * state, the W135-A6 surface) — the write is documented, not faked.
 * CORPUS: 4 engine sites fire task 18 — bgm_utils.c:83 (Bgm_SongStop),
 * bgm_update.c:327, song_control.c:68 (Sd_BgmControl's step 1 — the
 * song-change stop), credits.c:179. */
void sh1_bgm_stop_task_add(void) {
    sh1_bgm_stop();   /* the pool task 8's body (the W2-D ramp law) */
    LOG_DBG("[bgm] SD_Call(18): the BGM stop task (Sd_BgmStopTaskAdd, "
           "sd_call.c:733-737 -> the task 8 ramp, the -Q7(1/32)/update "
           "master walk to Sd_BgmStopStep, :739-755)%s\n",
           g_bgmStopping ? " - the ramp arms"
                         : " - nothing sounding (the hard form)");
}

/* W153-A: SD_BranchCTRL case 22 (sd_call.c:232-236) — the bgmFadeSpeed = 1
 * form. The switch's own quirk: the arm falls through to `default: break`
 * (a no-op tail — :235-236 with case 23 sitting AFTER the default), so the
 * net behavior is `bgmFadeSpeed = 1; break`. The consumer (Sd_TaskPool-
 * Execute's tail, sd_call.c:1739-1763) owns the master while the speed is
 * nonzero: volumeBgmToSet falls by 1 per task update on the 0..40 scale —
 * 1/40 * 30 Hz = 0.75/s on the 0..1 master (HALF the case-23 rate) — and
 * Sd_BgmStopStep runs at <= 0. The arm's shape is sh1_bgm_fade_to_
 * silence's twin (the same W2-D stop ramp, the speed-1 rate).
 * CORPUS: map0_s00_2.c:1179 (func_800DBE00 — the OPEN cutscene's end:
 * three Sd_SfxStop rows + SD_Call(22) + the state back to Gameplay) +
 * bgm_utils.c:113 (Bgm_SongFadeOut's !useSlowFade branch — no corpus
 * caller: the fn is defined, unreferenced). */
void sh1_bgm_fade_to_silence_speed1(void) {
    if (!g_bgmPlaying || g_bgmDisabled) return;   /* nothing to fade —
                                     * the engine's consumer has no
                                     * master to move (the <= 0 branch
                                     * is the hard-stop form below) */
    if (!g_bgmStopping) {
        /* W149: the fade decrements the CURRENT master, duck included
         * (sd_call.c:1750).                                           */
        g_bgmStopVol = bgm_master_factor() * bgm_vol_master();
        if (g_bgmStopVol <= 0.0) {
            g_bgmStopping = 0;
            g_bgmPlaying = 0;
            bgm_all_off();
            return;
        }
        g_bgmStopping = 1;
    }
    g_bgmStopRate = 0.75;         /* 1/40 * 30 Hz — the speed-1 law    */
    g_bgmSdFadeSpeed = 1;         /* SD_Call(22), sd_call.c:232-236   */
    LOG_DBG("[bgm] the fade-to-silence engages (SD_Call(22): "
           "bgmFadeSpeed = 1 — the 0.75/s master ramp to Sd_BgmStopStep,"
           " sd_call.c:232-236/:1739-1763 — HALF the SD_Call(23) rate)\n");
}

/* W153-A: Sd_SetupBgmMidiChannels (sd_call.c:711-718) — the [768,1279]
 * family's dispatch (SD_Call's case 3/4, :115-119). The guard: the task
 * differs from BOTH work values -> midiChannelsVolTaskToSet = task + the
 * pool task 7. The pool task 7's body (func_80046A70, :720-731):
 * Sd_MidiChannelTaskUpdate (bgmFadeSpeed = 0, ToSet = 0, Task = task,
 * :704-708) + SdSeqPlay(0,1,0) + volumeBgm = volumeBgmToSet = 40 +
 * Sd_BgmVolumeSet(40,40) — the song START step. The PoC's twin of that
 * body IS sh1_bgm_start (the armed bed's fresh session: the 40/40 master
 * reset — the W149 cite at :726-727 — + the fade-speed clear, the Sd_
 * MidiChannelTaskUpdate cite at :704-706; the clock/cursor reset is the
 * SdSeqPlay's own restart). CORPUS: the family is corpus-reachable in the
 * ENGINE (song_control.c:134 — Sd_BgmChannelSet's own channel-set row,
 * table g_BgmChannelSetTask[42] = SD_TASK_CHANNEL_SET(1..40) = 769..808,
 * sd_call.h:81-82 — every BGM change walks it) but LATENT at the PoC's
 * sd_call surface: the PoC's BGM switches ride the W135-A6 surface
 * (sh1_audio_bgm_track_switch). A task with no armed song = the engine's
 * SdSeqPlay on an empty slot — nothing sounds (the no-events guard). */
void sh1_bgm_setup_midi_channels(int task) {
    if (g_bgmMidiTaskToSet != task && g_bgmMidiTask != task) {  /* :713 */
        g_bgmMidiTaskToSet = task;                              /* :715 */
        /* the pool task 7's body — func_80046A70 (:720-731) */
        g_bgmMidiTask = task;      /* Sd_MidiChannelTaskUpdate, :704-708 */
        g_bgmMidiTaskToSet = 0;
        sh1_bgm_start();           /* SdSeqPlay(0,1,0) + the 40/40 reset */
        LOG_DBG("[bgm] SD_Call(%d): the MIDI channel set-up task "
               "(Sd_SetupBgmMidiChannels, sd_call.c:711-718 -> func_"
               "80046A70 :720-731 — SdSeqPlay(0,1,0) + volumeBgm = "
               "volumeBgmToSet = 40)%s\n", task,
               g_bgmPlaying ? " — the armed song starts" :
                             " — no armed song (the empty-slot form)");
    }
}

/* ==================================================================== */
/* W135-A6: THE PENDING SONG + THE CROSSFADE / NEW-SONG LAWS            */
/* ==================================================================== */
/* The stash: the FULL parsed song state (the events + the VAG decode
 * cache + the layer-law inputs + the src identity). The parse-twice
 * arm form: the armed bed is stashed out, the payload parsed into the
 * globals, then swapped into the pending slot; the armed bed returns.
 * ONE pending slot — the corpus law (a cutscene carries at most ONE
 * target-track payload; the rows whose target IS the armed bed are the
 * engine's own already-active no-op branch, bgm_utils.c:34-38, and
 * need no payload). A second payload is the loud reject.            */
/* W181 (the S3/BGM family remainder): the law above moved to TWO slots
 * — the corpus's new max: UFO5's event-chain walk arms TWO crossfade
 * targets back-to-back (func_800D0500 case 0's Track41, map6_s02_2.c:
 * 620 + func_800D32D0 case 1's Track5, :1797 — the EAGER arm-side parse
 * stages both before the first fire). The fires consume them in order
 * (the splice below selects the FIRED target's own slot — the engine's
 * Sd_BgmSet argument is the fired bgmIdx, bgm_utils.c:56). A THIRD
 * payload is the loud reject (the corpus carries no such cutscene). */
typedef struct {
    BgmPcm         cache[BGM_CACHE_MAX];
    int            cacheCount;
    BgmEvent      *events;
    int            eventCount;
    BgmEventVoice *voices;
    int            voiceCount;
    int            haveLoop;
    double         loopStartTime, loopEndTime;
    int            loopStartTick, loopEndTick;
    char           loopCount[80];
    char           kdt[24], vab[24], cmd[48];
    int            task, division, tracks;
    int            layerCh[16];
    double         layerTarget[BGM_LAYER_SLOTS];
    double         fadeSpeed;
    int            haveLayerLaw;
    int            haveLayerCh;      /* W137: the row parsed (the
                                    * stream-CC7 law's gate) */
    int            express[16];     /* W219: the stream's CC11 expression
                                      (express_5, smf_io.c:1568-1572)   */
    int            cc7[16];         /* W137: the stream's own CC7
                                    * (mvol_3) mid-session state */
    /* the LIVE session state (the pending-parse round trip must not
     * disturb the armed song's playback: clock/cursor/session/loops +
     * the layer fade state travel with the song; W189-H: the sounding
     * voices ride too — the stash pair's keepLive form leaves the
     * live bank g_bgmVoice[] lit through the round trip) */
    int            playing;
    double         clock, session;
    int            cursor, loops;
    double         layerVol[BGM_LAYER_SLOTS];
    int             stopping;
    double          stopVol, stopRate;
    /* W234: the LIVE source state — the whole KdtLive (the kdt/vab
     * buffers ride as OWNED pointers, moved exactly like events/
     * voices: the stash-out zeroes the globals, the restore frees the
     * outgoing pair and moves the stashed pair in) + the armed flag.
     * The crossfade/pending queue round-trips a LIVE song exactly as
     * it round-trips the baked one today.                              */
    KdtLive         live;         /* (named `live` — the stash's own
                                   * `kdt[24]` is the src identity)    */
    int             liveOn;
} BgmSongStash;
static BgmSongStash g_bgmPending[2];   /* W181: the two-slot queue */
static int g_bgmPendingN = 0;

static int g_bgmHavePending(void) { return g_bgmPendingN > 0; }

/* move the globals into a stash (the globals ZEROED, never freed — the
 * next parse starts from a clean slate without touching the stashed
 * ownership) */
static void bgm_stash_save(BgmSongStash *s, int keepLive) {
    memset(s, 0, sizeof(*s));
    memcpy(s->cache, g_bgmCache, sizeof(s->cache));
    s->cacheCount = g_bgmCacheCount;
    s->events = g_bgmEvents;
    s->eventCount = g_bgmEventCount;
    s->voices = g_bgmEventVoices;
    s->voiceCount = g_bgmEventVoiceCount;
    s->haveLoop = g_bgmHaveLoop;
    s->loopStartTime = g_bgmLoopStartTime;
    s->loopEndTime = g_bgmLoopEndTime;
    s->loopStartTick = g_bgmLoopStartTick;
    s->loopEndTick = g_bgmLoopEndTick;
    snprintf(s->loopCount, sizeof(s->loopCount), "%s", g_bgmLoopCount);
    snprintf(s->kdt, sizeof(s->kdt), "%s", g_bgmKdt);
    snprintf(s->vab, sizeof(s->vab), "%s", g_bgmVab);
    snprintf(s->cmd, sizeof(s->cmd), "%s", g_bgmCmd);
    s->task = g_bgmTask;
    s->division = g_bgmDivision;
    s->tracks = g_bgmTracks;
    memcpy(s->layerCh, g_bgmLayerCh, sizeof(s->layerCh));
    memcpy(s->layerTarget, g_bgmLayerTarget, sizeof(s->layerTarget));
    s->fadeSpeed = g_bgmFadeSpeed;
    s->haveLayerLaw = g_bgmHaveLayerLaw;
    s->haveLayerCh = g_bgmHaveLayerCh;
    memcpy(s->cc7, g_bgmCc7, sizeof(s->cc7));
    memcpy(s->express, g_bgmExpress, sizeof(s->express));
    s->playing = g_bgmPlaying;
    s->clock = g_bgmClock;
    s->session = g_bgmSession;
    s->cursor = g_bgmCursor;
    s->loops = g_bgmLoops;
    memcpy(s->layerVol, g_bgmLayerVol, sizeof(s->layerVol));
    s->stopping = g_bgmStopping;
    s->stopVol = g_bgmStopVol;
    s->stopRate = g_bgmStopRate;
    /* W234: the live source moves out with the song (the kdt/vab
     * buffers' ownership transfers to the stash; the globals zero)     */
    s->live = g_kdt;
    s->liveOn = g_bgmKdtLive;
    memset(&g_kdt, 0, sizeof g_kdt);
    g_bgmKdtLive = 0;
    /* zero the globals WITHOUT freeing the moved ownership */
    memset(g_bgmCache, 0, sizeof(g_bgmCache));
    g_bgmCacheCount = 0;
    g_bgmEvents = NULL;
    g_bgmEventCount = 0;
    g_bgmEventVoices = NULL;
    g_bgmEventVoiceCount = 0;
    g_bgmHaveLoop = 0;
    g_bgmLoopStartTime = g_bgmLoopEndTime = -1.0;
    g_bgmLoopStartTick = g_bgmLoopEndTick = -1;
    g_bgmKdt[0] = g_bgmVab[0] = g_bgmCmd[0] = 0;
    g_bgmLoopCount[0] = 0;
    g_bgmTask = g_bgmDivision = g_bgmTracks = 0;
    memset(g_bgmLayerCh, 0, sizeof(g_bgmLayerCh));
    memset(g_bgmLayerTarget, 0, sizeof(g_bgmLayerTarget));
    g_bgmFadeSpeed = 0.1;
    g_bgmHaveLayerLaw = 0;
    g_bgmHaveLayerCh = 0;
    /* W137: the fresh-slot CC7 seed (the sound_seq_off default,
     * smf_io.c:700 — the moved-out session keeps its own in the stash) */
    for (int c = 0; c < 16; c++) g_bgmCc7[c] = 127;
    for (int c = 0; c < 16; c++) g_bgmExpress[c] = 127;   /* W219 */
    /* the playback state resets with the swap-out (the session state
     * travels WITH the stash — a stashed-out song resumes from its own
     * clock/cursor on the restore). W189-H: the note-off walk is the
     * SWITCH's own kill — the engine stops the old seq at the swap-in
     * itself (Bgm_CrossfadeToTrack's case-2 Sd_BgmSet, bgm_utils.c:51-58
     * — the FIRE, after the mute fade; Bgm_NewSongPlay :14-22 the same
     * Sd_BgmSet with no fade), and NOTHING at load time touches the
     * playing seq. The pending-parse round trip is the ARM, not the
     * switch: its keep-restore passes keepLive and the armed bed's
     * sounding voices ride the stash out-and-back whole (the stash
     * struct's own contract above; the W178 twin — sh1_audio.c:5267-
     * 5270: sh1_bgm_parse's leading sh1_bgm_free would kill the still-
     * sounding room song, the exact class this stash pair exists to
     * avoid). The kill stays where the engine has it: the fire
     * (bgm_pending_swap passes keepLive = 0). */
    if (!keepLive) bgm_all_off();
    g_bgmPlaying = 0;   /* W189-H: transient mid-round-trip — the restore
                         * re-seeds s->playing; the zeroed window keeps the
                         * payload's own stash a fresh slot (playing = 0) */
    g_bgmClock = 0.0;
    g_bgmCursor = 0;
    g_bgmLoops = 0;
    g_bgmSession = 0.0;
    memset(g_bgmLayerVol, 0, sizeof(g_bgmLayerVol));
    g_bgmStopping = 0;
    g_bgmStopRate = 3.0;
    g_bgmCrossPending = 0;
}

/* free the CURRENT globals' ownership + move a stash in (the restored
 * song: NOT playing — sh1_bgm_start() opens the fresh session; W189-H:
 * keepLive skips the trailing note-off — the ARM's keep-restore must not
 * kill the armed bed's sounding voices, the engine's own load-time law
 * (nothing at arm touches the playing seq — the KDT load is the FIRE's
 * case-2 Sd_BgmSet, bgm_utils.c:51-58); the fire keeps the kill) */
static void bgm_stash_restore(const BgmSongStash *s, int keepLive) {
    for (int i = 0; i < g_bgmCacheCount; i++) free(g_bgmCache[i].pcm);
    free(g_bgmEvents);
    free(g_bgmEventVoices);
    /* W234: the outgoing song's live buffers (the ownership law — the
     * same free-the-current/move-the-stash-in form as events/voices)   */
    free(g_kdt.kdt);
    free(g_kdt.vab);
    memset(&g_kdt, 0, sizeof g_kdt);
    g_bgmCacheCount = 0;
    g_bgmEvents = NULL;
    g_bgmEventVoices = NULL;
    g_bgmEventCount = g_bgmEventVoiceCount = 0;
    memcpy(g_bgmCache, s->cache, sizeof(g_bgmCache));
    g_bgmCacheCount = s->cacheCount;
    g_bgmEvents = s->events;
    g_bgmEventCount = s->eventCount;
    g_bgmEventVoices = s->voices;
    g_bgmEventVoiceCount = s->voiceCount;
    g_bgmHaveLoop = s->haveLoop;
    g_bgmLoopStartTime = s->loopStartTime;
    g_bgmLoopEndTime = s->loopEndTime;
    g_bgmLoopStartTick = s->loopStartTick;
    g_bgmLoopEndTick = s->loopEndTick;
    snprintf(g_bgmLoopCount, sizeof(g_bgmLoopCount), "%s", s->loopCount);
    snprintf(g_bgmKdt, sizeof(g_bgmKdt), "%s", s->kdt);
    snprintf(g_bgmVab, sizeof(g_bgmVab), "%s", s->vab);
    snprintf(g_bgmCmd, sizeof(g_bgmCmd), "%s", s->cmd);
    g_bgmTask = s->task;
    g_bgmDivision = s->division;
    g_bgmTracks = s->tracks;
    memcpy(g_bgmLayerCh, s->layerCh, sizeof(g_bgmLayerCh));
    memcpy(g_bgmLayerTarget, s->layerTarget, sizeof(g_bgmLayerTarget));
    g_bgmFadeSpeed = s->fadeSpeed;
    g_bgmHaveLayerLaw = s->haveLayerLaw;
    g_bgmHaveLayerCh = s->haveLayerCh;
    memcpy(g_bgmCc7, s->cc7, sizeof(g_bgmCc7));
    memcpy(g_bgmExpress, s->express, sizeof(g_bgmExpress));
    g_bgmPlaying = s->playing;
    g_bgmClock = s->clock;
    g_bgmSession = s->session;
    g_bgmCursor = s->cursor;
    g_bgmLoops = s->loops;
    memcpy(g_bgmLayerVol, s->layerVol, sizeof(g_bgmLayerVol));
    g_bgmStopping = s->stopping;
    g_bgmStopVol = s->stopVol;
    g_bgmStopRate = s->stopRate;
    /* W234: the stashed song's live source moves in */
    g_kdt = s->live;
    g_bgmKdtLive = s->liveOn;
    /* W189-H: the swap-in's own note-off — the FIRE's law (the engine's
     * Sd_BgmSet moment stops the old seq, bgm_utils.c:51-58; the fire
     * path bgm_pending_swap passes keepLive = 0; sh1_bgm_start's own
     * bgm_all_off re-runs it there). The ARM's keep-restore passes
     * keepLive = 1 and the armed bed's voices stay lit. */
    if (!keepLive) bgm_all_off();
    g_bgmCrossPending = 0;
}

/* W181: the parse body alone (sh1_bgm_parse = the free + this) — the
 * payload parse of the pending queue stages its slots through it, the
 * free's queue teardown must not run between them. Defined below. */
static int bgm_parse_body(const JValue *aud);

int sh1_bgm_pending_parse(const JValue *aud) {
    /* W181 (sub-bug 3): the DEDUPE by target — a row whose target is
     * ALREADY staged is the engine's own already-active no-op class
     * (Sd_ActiveBgmCheck false, bgm_utils.c:34-38): LAST3 carries TWO
     * Track40 rows (the case-21 Bgm_NewSongPlay :6262 + the walk-END
     * chain-master law-2 row) whose ripper embeds carry the SAME
     * payload — the second parse is ONE song, not a second slot. */
    {
        const JValue *pay = aud ? jget(aud, "bgm") : NULL;
        const JValue *src = pay ? jget(pay, "src") : NULL;
        const char *cmd = src ? jstr(src, "bgmCmd", "") : NULL;
        if (cmd && cmd[0]) {
            for (int i = 0; i < g_bgmPendingN; i++) {
                if (strcmp(g_bgmPending[i].cmd, cmd) == 0) {
                    LOG_DBG("[bgm] the crossfade target %s is already "
                           "staged (queue slot %d) — the already-active "
                           "no-op class, bgm_utils.c:34-38\n", cmd, i);
                    return 1;
                }
            }
        }
    }
    if (g_bgmPendingN >= 2) {
        LOG_WARN("[bgm] a THIRD crossfade payload for one "
                "cutscene — the loud reject (the two-pending-slot law, "
                "W181; the corpus's max is UFO5's 2 — Track41+Track5)\n");
        return 0;
    }
    BgmSongStash keep;
    /* W189-H: keepLive = 1 through the WHOLE round trip — the arm is
     * not a switch (the engine's KDT load is the FIRE's own case-2
     * Sd_BgmSet, bgm_utils.c:51-58; nothing at load time touches the
     * playing seq), so the stash pair's note-off must not run here:
     * the armed bed's sounding voices ride the stash out-and-back
     * whole (the stash struct's :1153 contract; the W178 twin —
     * sh1_audio.c:5267-5270). The bed's playback globals still zero
     * for the parse window (the payload's own stash stages a fresh
     * slot) and the restore re-seeds them. */
    bgm_stash_save(&keep, 1);        /* the armed bed out */
    int ok = bgm_parse_body(aud);    /* the payload in (the bed globals
                                      * were just ZEROED by the stash —
                                      * no free needed, and the queue's
                                      * staged slots SURVIVE the parse) */
    if (!ok) {
        bgm_stash_restore(&keep, 1); /* the parse failed — the bed back */
        return 0;
    }
    /* the payload -> the first free slot; the armed bed back in place */
    BgmSongStash payload;
    bgm_stash_save(&payload, 1);     /* the bed's voices still lit; the
                                      * zeroed globals stash the payload
                                      * as a fresh slot (playing = 0) */
    g_bgmPending[g_bgmPendingN++] = payload;
    bgm_stash_restore(&keep, 1);
    LOG_DBG("[bgm] the crossfade target staged: %s (the pending queue "
           "slot %d — %d events, the EAGER arm-side parse)\n",
           g_bgmPending[g_bgmPendingN - 1].cmd, g_bgmPendingN - 1,
           g_bgmPending[g_bgmPendingN - 1].eventCount);
    return 1;
}

int sh1_bgm_pending_is(const char *track) {
    if (!track || !track[0]) return 0;
    for (int i = 0; i < g_bgmPendingN; i++)
        if (strcmp(g_bgmPending[i].cmd, track) == 0) return 1;
    return 0;
}

/* W181: the fire's own slot selection — the SPLICE. The engine's
 * crossfade sub-machine (Bgm_CrossfadeToTrack, bgm_utils.c:24-65)
 * carries the FIRED bgmIdx to its own case-2 Sd_BgmSet (:56); the
 * port's swap therefore takes the slot the FIRE names (moved to the
 * queue's front), never a blind front. A fire with no staged slot is
 * the data-only trace (the caller's sh1_bgm_pending_is gate) — this
 * splice is a no-op there. */
void sh1_bgm_pending_select(const char *track) {
    if (!track || !track[0] || g_bgmPendingN < 2) return;
    int i = 0;
    while (i < g_bgmPendingN && strcmp(g_bgmPending[i].cmd, track) != 0)
        i++;
    /* W183 (the fleet's latent-OOB find): i == g_bgmPendingN (not
     * staged) must fall here too — the old `i <= 0` alone let it
     * through to read/write g_bgmPending[N] (array size 2). */
    if (i <= 0 || i >= g_bgmPendingN) return;
    /* not staged or already the front */
    BgmSongStash mv = g_bgmPending[i];
    for (int j = i; j > 0; j--)
        g_bgmPending[j] = g_bgmPending[j - 1];
    g_bgmPending[0] = mv;
}

/* the SWAP: the pending moved in.  W136-F1 (the LAST3 crash root
 * cause — ASAN: attempting double-free in bgm_stash_restore): the OLD
 * body freed the CURRENT ownership here (the cache pcms + events +
 * voices) and then called bgm_stash_restore, whose OWN prologue frees
 * the very same globals (its free-the-current/move-the-stash-in law
 * — the free does not NULL the pointers, so the restore's loop
 * re-freed every pcm: "double free or corruption").  The ownership
 * transfer is ENTIRELY bgm_stash_restore's: it frees the outgoing
 * globals exactly once and copies the stash's pointers in.  This
 * prologue must NOT free anything — the crash fired on every
 * Bgm_NewSongPlay walk (LAST3 case 21's Track40 swap after the
 * Kaufmann SetStates; glibc's tcache caught it, ASAN pinpointed it). */
static void bgm_pending_swap(void) {
    snprintf(g_bgmPrevCmd, sizeof(g_bgmPrevCmd), "%s", g_bgmCmd);
    /* W189-H: keepLive = 0 — the FIRE: the engine's Sd_BgmSet swap-in
     * (bgm_utils.c:51-58) is exactly where the old seq stops, so the
     * swap-in keeps the stash restore's note-off (sh1_bgm_start's own
     * bgm_all_off re-runs it right after at every caller). */
    bgm_stash_restore(&g_bgmPending[0], 0);
    /* W181: the queue's FIFO shift — the next slot becomes the front
     * (the splice already put the fired target at the front; a fire
     * without a second payload just empties the queue) */
    for (int i = 1; i < g_bgmPendingN; i++)
        g_bgmPending[i - 1] = g_bgmPending[i];
    g_bgmPendingN--;
}

const char *sh1_bgm_track(void) { return g_bgmCmd; }

void sh1_bgm_crossfade_begin(void) {
    if (g_bgmPendingN <= 0) return;
    if (!g_bgmPlaying) {           /* nothing sounding: the switch is the
                                      * end state — no fade to run */
        bgm_pending_swap();
        sh1_bgm_start();
        return;
    }
    /* Bgm_CrossfadeToTrack's case 1 (bgm_utils.c:44-49): the mute
     * request + SD_Call(23) — bgmFadeSpeed 2 on the 0..40 volumeBgm
     * scale (sd_call.c:238-240), decremented per task tick in Sd_
     * TaskPoolExecute (sd_call.c:1750): 2/40 * 30 Hz = 1.5/s on the
     * 0..1 master — the fade law the tick runs to zero, then the
     * pending song STARTS (the tick's completion branch).
     * W137: a master ALREADY at 0 (or below) is armed as-is — the
     * engine's task step sees volumeBgmToSet <= 0 and runs Sd_BgmStop-
     * Step IMMEDIATELY, no ramp (sd_call.c:1743-1747); the PoC's tick
     * hits its `g_bgmStopVol <= 0.0` completion on the FIRST tick after
     * the begin, the pending song starting on that same next tick (the
     * normal completion path). The old `<= 0 -> 1.0` clamp forced a full
     * 1.0 -> 0 ramp at 1.5/s, delaying the new song by up to 0.67 s —
     * the exact divergence this removes. */
    snprintf(g_bgmPrevCmd, sizeof(g_bgmPrevCmd), "%s", g_bgmCmd);
    /* W149: from the CURRENT master, duck included (sd_call.c:1750).  */
    g_bgmStopVol = bgm_master_factor() * bgm_vol_master();
    g_bgmStopRate = 1.5;
    g_bgmSdFadeSpeed = 2;      /* Bgm_CrossfadeToTrack's SD_Call(23),
                                * bgm_utils.c:46 -> sd_call.c:238-240   */
    g_bgmStopping = 1;
    g_bgmCrossPending = 1;
    LOG_DBG("[bgm] the crossfade fade engages: %s -> %s (the mute "
           "request + SD_Call(23), bgm_utils.c:44-49; the 1.5/s master "
           "ramp — the 0.67 s engine law; a master already at 0 "
           "completes on the next tick, sd_call.c:1743-1747)\n",
           g_bgmPrevCmd, g_bgmPending[0].cmd);
}

void sh1_bgm_new_song_now(void) {
    if (g_bgmPendingN <= 0) return;
    /* Bgm_NewSongPlay (bgm_utils.c:14-22): the IMMEDIATE Sd_BgmSet —
     * no mute request, no fade; the port's W2-D law (the new song
     * flushes any in-flight stop fade; the fresh session opens). */
    snprintf(g_bgmPrevCmd, sizeof(g_bgmPrevCmd), "%s", g_bgmCmd);
    bgm_pending_swap();
    sh1_bgm_start();
    LOG_DBG("[bgm] the new song plays: %s -> %s (Bgm_NewSongPlay's "
           "immediate Sd_BgmSet, bgm_utils.c:14-22)\n",
           g_bgmPrevCmd, g_bgmCmd);
}

/* ==================================================================== */
/* the mixer — the W110 SPU output stage: the SAME walk the bed's
 * mix_frame_at runs (sh1_audio.c's sh1_spu_walk_pos + sh1_spu_gauss_
 * sample — the SPU::Voice::Interpolate 4-tap Gaussian, swanstation
 * spu.c:607-614 (the table :242), on the pitch counter law spu.c:665-676;
 * the sustain-loop wrap spu.c:678-693; a released/one-shot voice runs
 * to the file end), ADDITIVE onto the caller's per-frame int ACCUMULATOR
 * — the integrator (mix_frame_at) clamps ONCE at the DAC (spu.c:1112-1113
 * Clamp16): the old (short)(out[f]+(short)(s*vgain)) wrapped mod 2^16 on
 * every over-FS bed+BGM sum.
 * ==================================================================== */
void sh1_bgm_mix(int *acc, int nOut) {
    if (!g_bgmPlaying || g_bgmDisabled || nOut <= 0) return;
    /* W109: the whole-BGM master — the layer-1 slot volume (the
     * volumeBgm law, sd_call.c:804) multiplies EVERY live voice, and
     * the per-channel CC7 factor rides the voice's own channel (the
     * Sd_MidiChannelsVolumeSet route, sd_call.c:795-820). Both are
     * evaluated per mix call so the fade tracks the clock live (the
     * engine re-runs Bgm_LayersUpdate per frame and the SEQ's CC7
     * updates apply to the sounding voices). W137: the UNMANAGED
     * channel's stream CC7 rides v->gain instead (baked at the key-on
     * fire — see bgm_stream_cc7_factor), not this per-mix product. */
    /* W2-D: while the stop task is armed it OWNS the master (the engine's
     * volumeBgm = volumeBgmToSet per update) — the ramping absolute volume
     * replaces the layer master until the hard stop.                  */
    /* W149: the engine's volumeBgm pair multiplies the whole BGM output
     * on top of the layer/slot volumes (Sd_BgmVolumeSet's master,
     * sd_call.c:1765-1781/:1165-1168). While a stop/crossfade fade is armed
     * g_bgmStopVol IS that master (it started from the ducked value and
     * the engine's ToSet decrement is the same variable) — multiplying
     * g_bgmVolSet in again would square the duck.                    */
    double master = g_bgmStopping ? g_bgmStopVol
                                  : bgm_master_factor() * bgm_vol_master();
    for (int i = 0; i < BGM_MAX_VOICES; i++) {
        BgmLiveVoice *v = &g_bgmVoice[i];
        if (!v->inUse || !v->playing || !v->pcm || !v->pcm->pcm) continue;
        double vgain = v->gain * master * bgm_layer_factor(v->channel);
        /* A CC7-muted voice keeps RUNNING in the engine (smf_vol_set
         * drives the SPU voice at volume 0 — the cursor advances; the
         * mid-note unmute resumes in place), so the walk below ALWAYS
         * advances the cursor; the write is guarded (a silent write of
         * zeros is a no-op — skip the cost). */
        const BgmPcm *p = v->pcm;
        unsigned long long ctr = v->counter;
        const unsigned pitch = v->pitch;
        for (int f = 0; f < nOut; f++) {
            int wrapped = 0;
            int idx = sh1_spu_walk_pos(ctr, p->loopStart, p->loopEnd,
                                       v->looping, p->frames, &wrapped);
            if (idx < 0) {
                /* the natural end: the voice dies here — the hardware's
                 * own stop is loop_end without loop_repeat -> ForceOff
                 * (spu.c:678-693 / :541-548): the envelope goes
                 * Off too                                                   */
                sh1_adsr_force_off(&v->adsr);
                v->playing = 0;
                v->inUse = 0;
                g_bgmStatStops++;
                break;
            }
            unsigned ii = (unsigned)((ctr >> 4) & 0xFF);
            int smp = sh1_spu_gauss_sample(p->pcm, p->frames,
                                           p->loopStart, p->loopEnd,
                                           v->looping, wrapped, idx, ii);
            /* W111: the envelope product — ApplyVolume(sample,
             * adsr_volume), the truncating (sample*level)>>15
             * (spu.c:654-658 / :97), BEFORE the layer/gain
             * volume; TickADSR runs after the frame's sample
             * (spu.c:662-663) and the voice dies at envelope zero
             * (Release -> Off, spu.c:559-563)                          */
            if (v->adsr.on)
                smp = (smp * v->adsr.level) >> 15;
            /* the SPU keeps the per-voice product in the wide bus
             * (ApplyVolume's int32 domain, spu.c:97) — no per-voice
             * cast; the integrator saturates once at the DAC.        */
            if (vgain > 0.0)
                acc[f] += (int)((double)smp * vgain);
            if (v->adsr.on && v->adsr.phase != SH1_ADSR_OFF)
                sh1_adsr_frame(&v->adsr);
            if (v->adsr.on && v->adsr.phase == SH1_ADSR_OFF) {
                v->playing = 0;        /* the envelope's own end: Off */
                v->inUse = 0;
                g_bgmStatStops++;
                break;
            }
            ctr += pitch;
        }
        v->counter = ctr;
    }
}

/* ==================================================================== */
/* the parse (aud = the extras.SH1X.audio node; the bgm block inside)   */
/* ==================================================================== */
int sh1_bgm_parse(const JValue *aud) {
    sh1_bgm_free();
    int n = bgm_parse_body(aud);
    /* W234: the FOGPOC_KDTDUMP trace walk (the gates' harness — the
     * fired-event trace + the loop E2E). The FULL-parse path only: the
     * pending-parse round trip never passes through here, so a staged
     * crossfade target's parse never runs the walk.                    */
    if (g_bgmKdtLive) {
        const char *e = getenv("FOGPOC_KDTDUMP");
        if (e && e[0]) kdt_trace_walk();
    }
    return n;
}

/* W181: the parse BODY alone — the payload parse inside sh1_bgm_pending_
 * parse. The parse-twice idiom stashes the armed bed out FIRST (the
 * globals ZEROED by bgm_stash_save — the leading sh1_bgm_free is a
 * no-op on the bed), so the ONLY thing the full sh1_bgm_parse's free
 * would add is the PENDING QUEUE teardown — and each staged slot is
 * exactly what the queue law must PRESERVE through the next payload's
 * parse. (The 1-slot law never reached a second parse: its loud reject
 * masked this. With the two-slot queue the second parse must not free
 * slot 0.) */
static int bgm_parse_body(const JValue *aud) {
    /* the layer law is per-song state — cleared with the parse (the
     * W109-F audit finding: a hostile/degraded block with events but no
     * src must not inherit the PREVIOUS song's row/flags) */
    g_bgmHaveLayerLaw = 0;
    g_bgmHaveLayerCh = 0;
    for (int c = 0; c < 16; c++) g_bgmLayerCh[c] = 0;
    /* W137: the stream's own CC7 re-seeds at the parse — the fresh-song
     * default mvol_3 = 127 (sound_seq_off, smf_io.c:700; every game song
     * change runs the stop/off path first — the parse is that fresh
     * session). The stream's head CC7 events overwrite it at fire. */
    for (int c = 0; c < 16; c++) g_bgmCc7[c] = 127;
    for (int c = 0; c < 16; c++) g_bgmExpress[c] = 127;   /* W219 */
    for (int s = 0; s < BGM_LAYER_SLOTS; s++) {
        g_bgmLayerVol[s] = 0.0;
        g_bgmLayerTarget[s] = 0.0;
    }
    { const char *e = getenv("FOGPOC_AUDIO");   /* the sh1_audio.c:3068
                                                 * contract: FOGPOC_AUDIO=0
                                                 * disables audio entirely */
      if (e && e[0] == '0') { g_bgmDisabled = 1; return 0; } }
    const JValue *bgm = aud ? jget(aud, "bgm") : NULL;
    if (!bgm) return 0;                       /* no bgm block            */
    const char *sch = jstr(bgm, "schema", "");
    if (sch[0] && strcmp(sch, "w99-bgm-1") != 0) return 0;
    const JValue *src = jget(bgm, "src");
    if (src) {
        snprintf(g_bgmKdt, sizeof g_bgmKdt, "%s", jstr(src, "kdt", ""));
        snprintf(g_bgmVab, sizeof g_bgmVab, "%s", jstr(src, "vab", ""));
        snprintf(g_bgmCmd, sizeof g_bgmCmd, "%s", jstr(src, "bgmCmd", ""));
        g_bgmTask = jint(src, "task", 0);   /* the SD task number       */
        g_bgmDivision = jint(src, "division", 0);
        g_bgmTracks = jint(src, "tracks", 0);
        /* W109: the LAYER LAW inputs — the emitted song row (the verbatim
         * g_Sd_SongLayerChannels[41][16] row for this song's channel-set
         * task, sd_dat.c:39-81) + the fresh-boot layer flags + the fade
         * speed. The FACTORS arm ONLY when BOTH the row and the flags are
         * present: the per-room data-table overlays (the W109-A null
         * rows — the fresh flag value lives in the unmigrated .data)
         * emit the row WITHOUT flags, and the player keeps the legacy
         * all-audible form (never under-muting what the game plays).
         * W137: the ROW alone (static table data — always knowable) still
         * parses without the flags: the unmanaged-channel stream-CC7 law
         * (bgm_stream_cc7_factor) needs only the row, never the flags.
         * The element reads are the sh1_camdat.c:436-439 value-node rule
         * (the unity compiles this TU after sh1_json.c — the struct is
         * complete). */
        g_bgmHaveLayerLaw = 0;
        const JValue *lc = jarr(src, "layerChannels");
        const JValue *lf = jarr(src, "layerFlags");
        int nlc = jcount(lc), nlf = jcount(lf);
        if (nlc > 0) {
            for (int c = 0; c < 16; c++) {
                const JValue *el = c < nlc ? jat(lc, c) : NULL;
                g_bgmLayerCh[c] = (el && el->type == JV_NUM) ?
                    bgm_jd2i(el->num) : 0;
            }
            g_bgmHaveLayerCh = 1;
        }
        if (g_bgmHaveLayerCh && lf) {
            for (int s = 0; s < BGM_LAYER_SLOTS; s++)
                g_bgmLayerTarget[s] = 0.0;
            /* an EMPTY flags array is a KNOWN hard-mute (e.g. MAP0_S01's
             * L1|MuteAll instant form) — the law arms with all targets 0 */
            for (int k = 0; k < nlf; k++) {
                const JValue *el = jat(lf, k);
                int bit = (el && el->type == JV_NUM) ? bgm_jd2i(el->num) : -1;
                if (bit >= 0 && bit < BGM_LAYER_SLOTS)
                    g_bgmLayerTarget[bit] = 1.0;
            }
            g_bgmHaveLayerLaw = 1;
        }
        g_bgmFadeSpeed = jnum(src, "fadeSpeed", 0.1);
        if (!(g_bgmFadeSpeed > 0.0)) g_bgmFadeSpeed = 0.1;
        const JValue *lp = jget(src, "loop");
        if (lp) {
            g_bgmLoopStartTick = jint(lp, "startTick", -1);
            g_bgmLoopEndTick = jint(lp, "endTick", -1);
            snprintf(g_bgmLoopCount, sizeof g_bgmLoopCount, "%s",
                     jstr(lp, "count", ""));
        }
    }
    const JValue *evs = jarr(bgm, "events");
    int n = jcount(evs);
    if (n <= 0) return 0;

    /* W99-G1: the per-song VAG payload table (bgm.vags[]) — each
     * referenced VAG emitted ONCE with its base64 raw ADPCM; the note
     * voices reference them by number (the ripper's dedupe — a 244-note
     * song carries 6 payloads, not 244). A table-less block falls back to
     * the per-voice `vagBytes` form (both are accepted). */
    int vagTblVag[BGM_CACHE_MAX];
    const char *vagTblB64[BGM_CACHE_MAX];
    int nVagTbl = 0;
    const JValue *vags = jarr(bgm, "vags");
    int nvg = jcount(vags);
    for (int i = 0; i < nvg && nVagTbl < BGM_CACHE_MAX; i++) {
        const JValue *vr = jat(vags, i);
        int vn = jint(vr, "vag", -1);
        const char *b = jstr(vr, "bytes", "");
        if (vn < 0 || !b || !b[0]) continue;
        vagTblVag[nVagTbl] = vn;
        vagTblB64[nVagTbl] = b;
        nVagTbl++;
    }

    /* pass 1: size the arrays + find the loop-marker times (the NRPN
     * 0x63/0x14 start, 0x63/0x1E end — smf_mid.c:438-476; the emitted
     * loopMarker field mirrors them)                                     */
    int nVoices = 0, noteOns = 0, noteOffs = 0, keyOffs = 0;
    double loopStart = -1.0, loopEnd = -1.0;
    for (int i = 0; i < n; i++) {
        const JValue *ev = jat(evs, i);
        const char *ty = jstr(ev, "type", "");
        if (!strcmp(ty, "noteOn")) {
            noteOns++;
            nVoices += jcount(jarr(ev, "voices"));
        } else if (!strcmp(ty, "noteOff")) noteOffs++;
        else if (!strcmp(ty, "keyOff")) keyOffs++;
        double t = jnum(ev, "time", 0.0);
        const char *lm = jstr(ev, "loopMarker", "");
        if (!strcmp(lm, "start") ||
            (jint(ev, "ctrl", -1) == 0x63 && jint(ev, "value", -1) == 0x14)) {
            if (loopStart < 0.0 || t < loopStart) loopStart = t;
        } else if (!strcmp(lm, "end") ||
            (jint(ev, "ctrl", -1) == 0x63 && jint(ev, "value", -1) == 0x1E)) {
            if (t > loopEnd) loopEnd = t;
        }
    }
    g_bgmEvents = (BgmEvent *)malloc((size_t)n * sizeof(BgmEvent));
    if (!g_bgmEvents) return 0;
    /* the voices array needs its own OOM gate (the hostile-GLB reject-not-
     * crash law — the event array 2 lines up has one; pass 2 writes through
     * &g_bgmEventVoices[nextVoice++] at :1243 when nVoices > 0, a NULL
     * there would crash instead of dropping the song). On failure the
     * half-built song is torn back down and the parse reports empty
     * (return 0 — the caller's no-song path, the same contract as the
     * events-array gate). */
    if (nVoices > 0) {
        g_bgmEventVoices =
            (BgmEventVoice *)malloc((size_t)nVoices * sizeof(BgmEventVoice));
        if (!g_bgmEventVoices) {
            free(g_bgmEvents);
            g_bgmEvents = NULL;
            return 0;
        }
    } else {
        g_bgmEventVoices = NULL;
    }

    /* pass 2: fill, in file order (sorted below — the dump's first 3
     * capture the file order)                                            */
    int nextVoice = 0;
    for (int i = 0; i < n; i++) {
        const JValue *ev = jat(evs, i);
        BgmEvent *d = &g_bgmEvents[i];
        memset(d, 0, sizeof *d);
        const char *ty = jstr(ev, "type", "");
        d->idx = i;
        d->time = jnum(ev, "time", 0.0);
        d->track = jint(ev, "track", 0);
        d->tick = jint(ev, "tick", 0);
        d->channel = jint(ev, "channel", 0);
        d->note = jint(ev, "note", 0);
        d->vel = jint(ev, "vel", 0);
        /* W137: the stream CC7 capture (control_change ctrl 0x07 — the
         * emitted "ctrl"/"value" fields; masked to the engine's 7-bit c2
         * domain); -1 = not a CC7 event (the tracker ignores those) */
        d->cc7 = (jint(ev, "ctrl", -1) == 0x07) ?
            (jint(ev, "value", 0) & 0x7F) : -1;
        /* W219: the stream CC11 capture (control_change ctrl 0x0B — the
         * expression). The engine latches c2 RAW into express_5 (no
         * mask, smf_io.c:1568-1569) — the ripper's values are 0..127;
         * -1 = not a CC11 event */
        d->express = (jint(ev, "ctrl", -1) == 0x0B) ?
            jint(ev, "value", 0) : -1;
        d->firstVoice = nextVoice;
        d->nVoices = 0;
        if (!strcmp(ty, "noteOn")) {
            d->type = BGMEV_NOTEON;
            const JValue *vs = jarr(ev, "voices");
            int nv = jcount(vs);
            for (int k = 0; k < nv && nextVoice < nVoices; k++) {
                const JValue *vj = jat(vs, k);
                BgmEventVoice *dv = &g_bgmEventVoices[nextVoice++];
                memset(dv, 0, sizeof *dv);
                dv->vag = jint(vj, "vag", -1);
                dv->tone = jint(vj, "tone", 0);
                dv->pitch = jint(vj, "pitch", 0);
                int toneVol = jint(vj, "toneVol", 127);
                /* the gain law — the documented player simplification of
                 * the key_on volume domain (smf_io.c:1148-1151) with the
                 * BGM layer-volume cap: the engine cap is Q12(0.0312f) =
                 * 127/4096 (0.031006; fixed_point.h TO_FIXED truncation);
                 * the documented player/ripper simplification uses 1/32
                 * (0.03125) — +0.79% (0.07 dB), sub-audible
                 * (bgm_update.c:260-264; kdt_bgm.py
                 * render_wav :1096-1098/:1122)                        */
                dv->gain = ((double)d->vel / 127.0) *
                           ((double)toneVol / 127.0) * (1.0 / 32.0);
                /* the SPU playback rate — the emitted sampleRate
                 * (44100*pitch/0x1000, Note2Pitch smf_io.c:27-57; the
                 * emission's rounding (kdt_bgm.py:1037:
                 * (44100*pitch+0x800)//0x1000) as the fallback)          */
                int sr = jint(vj, "sampleRate", 0);
                if (sr <= 0)
                    sr = (int)((44100LL * (long long)dv->pitch + 0x800LL)
                               >> 12);
                if (sr <= 0) {
                    /* V48 (C-F1): the fallback's OUTPUT was unguarded — a
                     * hostile pitch (negative, or >= ~199.8M where
                     * 44100*pitch overflows the int32 fallback) produced a
                     * NEGATIVE rate and the mix walk read pcm[negative]
                     * (ASAN heap-buffer-overflow READ, sh1_bgm.c:498 — via
                     * the REAL realtime path sh1_bgm_mix <- mix_frame_at <-
                     * sh1_audio_tick <- run_window_sdl, not just the dump
                     * walk). The engine's reject-not-crash law at every
                     * other hostile field applies: the voice drops as
                     * payload-less (the wav_parse else-branch free class,
                     * sh1_audio.c:990-995; bgm_fire's cacheIdx < 0 drop). */
                    dv->rate = 0.0;
                    dv->cacheIdx = -1;   /* memset left 0 — a VALID index */
                    g_bgmSilentVoices++;
                    d->nVoices++;
                    continue;
                }
                dv->rate = (double)sr;
                /* W110: the SPU pitch register for the counter walk — the
                 * emitted Note2Pitch value is authoritative; a block that
                 * carries only sampleRate derives it (the rateLaw's own
                 * inverse); the hardware cap 0x3FFF applies at the fire
                 * (spu.c:672-673). The emitted rate (dv->rate) stays the
                 * dump/provenance field.                                 */
                if (dv->pitch <= 0)
                    dv->pitch = (int)(((long long)sr * 0x1000LL + 22050)
                                       / 44100);
                /* W99-G1: the payload resolves from the per-song vags
                 * table by vag number (the emitted once-per-VAG dedupe);
                 * the legacy per-voice vagBytes form is the fallback */
                const char *b64 = jstr(vj, "vagBytes", "");
                if ((!b64 || !b64[0]) && dv->vag >= 0)
                    for (int t = 0; t < nVagTbl; t++)
                        if (vagTblVag[t] == dv->vag) { b64 = vagTblB64[t]; break; }
                dv->cacheIdx = (b64 && b64[0]) ?
                    bgm_pcm_cache(dv->vag, dv->pitch, b64) : -1;
                if (dv->cacheIdx < 0) g_bgmSilentVoices++;
                /* W111: the tone's ADSR pair — the event voice's "adsr":
                 * [adsr1, adsr2] (the kdt_bgm.py:1061 emission — the same
                 * VagAtr law the bed voices ride, ipd2gltf.py:3531). The
                 * element reads are the array value-node law (this file's
                 * layerChannels precedent, sh1_bgm.c:1604-1614); a
                 * hostile element or an absent field keeps the flat
                 * law (0,0).                                          */
                {
                    const JValue *aj = jarr(vj, "adsr");
                    if (jcount(aj) >= 2) {
                        const JValue *e0 = jat(aj, 0);
                        const JValue *e1 = jat(aj, 1);
                        int okA = e0 && e0->type == JV_NUM;
                        int okB = e1 && e1->type == JV_NUM;
                        if (okA && !(e0->num > -65536.0 &&
                                     e0->num < 65536.0)) okA = 0;
                        if (okB && !(e1->num > -65536.0 &&
                                     e1->num < 65536.0)) okB = 0;
                        if (okA) dv->adsr1 = (int)e0->num;
                        if (okB) dv->adsr2 = (int)e1->num;
                    }
                }
                d->nVoices++;
            }
        } else if (!strcmp(ty, "noteOff")) d->type = BGMEV_NOTEOFF;
        else if (!strcmp(ty, "keyOff")) d->type = BGMEV_KEYOFF;
        else d->type = BGMEV_OTHER;
        if (i < 3) {
            char extra[40] = "";
            if (d->type == BGMEV_NOTEON)
                snprintf(extra, sizeof extra, " note=%d vel=%d v=%d",
                         d->note, d->vel, d->nVoices);
            else if (d->type == BGMEV_NOTEOFF || d->type == BGMEV_KEYOFF)
                snprintf(extra, sizeof extra, " note=%d", d->note);
            snprintf(g_bgmFirst[i], sizeof g_bgmFirst[i],
                     "ev%d t=%.6f tr=%d tick=%d %s ch=%d%s", i, d->time,
                     d->track, d->tick, ty, d->channel, extra);
        }
    }
    g_bgmEventCount = n;
    g_bgmEventVoiceCount = nVoices;
    g_bgmNoteOnCount = noteOns;
    g_bgmNoteOffCount = noteOffs;
    g_bgmKeyOffCount = keyOffs;
    g_bgmOtherCount = n - noteOns - noteOffs - keyOffs;
    g_bgmVoiceCount = nVoices;
    qsort(g_bgmEvents, (size_t)n, sizeof(BgmEvent), bgm_ev_cmp);
    g_bgmLoopStartTime = loopStart;
    g_bgmLoopEndTime = loopEnd;
    g_bgmHaveLoop = (loopStart >= 0.0 && loopEnd > loopStart) ? 1 : 0;

    /* W234: the LIVE source arm — bgm.kdt.kdtBytes present selects the
     * live walk (the owner's standing law: BGM live, closest to the PS1
     * format); FOGPOC_KDTLIVE=0 forces the baked events[] path (the A/B
     * harness). A hostile kdtBytes/vabBytes block REJECTS loudly and
     * falls back to the baked stream (the W102 reject-not-crash law). */
    g_bgmKdtLive = 0;
    {
        const char *e = getenv("FOGPOC_KDTLIVE");
        if (!(e && e[0] == '0' && e[1] == '\0'))
            g_bgmKdtLive = bgm_kdt_load(bgm);
    }

    { const char *e = getenv("FOGPOC_BGMDUMP");   /* the integrator's test */
      if (e && e[0]) bgm_selfcheck(); }
    return n;
}

void sh1_bgm_free(void) {
    for (int i = 0; i < g_bgmCacheCount; i++) {
        free(g_bgmCache[i].pcm);
        g_bgmCache[i].pcm = NULL;
    }
    /* W234: the armed song's live buffers (the parse's sh1_bgm_free
     * prologue frees the outgoing song before the new parse loads)     */
    free(g_kdt.kdt);
    free(g_kdt.vab);
    memset(&g_kdt, 0, sizeof g_kdt);
    g_bgmKdtLive = 0;
    /* W137 (Finding 5 — the pending-slot lifecycle): a staged-but-
     * never-swapped pending song owns pcm/events/voices that only
     * bgm_pending_swap ever released — the next sh1_bgm_parse called
     * THIS free first and leaked the stash, leaving a stale armed slot
     * (sh1_bgm_pending_is matching the OLD target; a later crossfade
     * swapping in the previous scene's song). Freed HERE under the slot
     * flag ONLY: after a completed swap the stash still carries the
     * moved-in pointers as inert copies (bgm_pending_swap stays the
     * only swapper) and must never be freed twice; the memset zeroes
     * the whole stash so no stale pointer survives. The crossfade-in-
     * flight latch dies with its slot. No decomp counterpart — a
     * PoC-internal lifecycle, defensively gated. */
    for (int q = 0; q < g_bgmPendingN; q++) {
        for (int i = 0; i < g_bgmPending[q].cacheCount; i++)
            free(g_bgmPending[q].cache[i].pcm);
        free(g_bgmPending[q].events);
        free(g_bgmPending[q].voices);
        free(g_bgmPending[q].live.kdt);   /* W234: the slot's live pair */
        free(g_bgmPending[q].live.vab);
        memset(&g_bgmPending[q], 0, sizeof g_bgmPending[q]);
    }
    g_bgmPendingN = 0;
    g_bgmCrossPending = 0;
    g_bgmCacheCount = 0;
    free(g_bgmEvents);
    g_bgmEvents = NULL;
    free(g_bgmEventVoices);
    g_bgmEventVoices = NULL;
    g_bgmEventCount = g_bgmEventVoiceCount = 0;
    g_bgmNoteOnCount = g_bgmNoteOffCount = g_bgmKeyOffCount =
    g_bgmOtherCount = g_bgmVoiceCount = g_bgmSilentVoices = 0;
    bgm_all_off();
    g_bgmPlaying = 0;
    g_bgmClock = 0.0;
    g_bgmCursor = 0;
    g_bgmHaveLoop = 0;
    g_bgmLoopStartTime = g_bgmLoopEndTime = -1.0;
    g_bgmLoops = 0;
    g_bgmSession = 0.0;
    g_bgmSeq = g_bgmKeyOnSeq = 0;
    g_bgmKdt[0] = g_bgmVab[0] = g_bgmCmd[0] = 0;
    g_bgmLoopCount[0] = 0;
    g_bgmTask = 0;
    g_bgmDivision = g_bgmTracks = 0;
    g_bgmLoopStartTick = g_bgmLoopEndTick = -1;
    g_bgmHaveLayerCh = 0;
    /* W137: the CC7 tracker re-seeds with the teardown — the engine's
     * sound_seq_off mvol_3 = 127 (smf_io.c:700; every song change runs
     * the stop/off path). The next parse re-seeds identically. */
    for (int c = 0; c < 16; c++) g_bgmCc7[c] = 127;
    for (int c = 0; c < 16; c++) g_bgmExpress[c] = 127;   /* W219 */
    g_bgmStatFired = g_bgmStatNoteOns = g_bgmStatKeyoffs =
    g_bgmStatStarts = g_bgmStatRekeys = g_bgmStatSteals =
    g_bgmStatStops = g_bgmStatDrops = 0;
}

/* ==================================================================== */
/* the FOGPOC_BGMDUMP self-check (the integrator's test): the song      */
/* summary + a simulated 10 s sh1_bgm_tick/sh1_bgm_mix walk with the   */
/* voice starts/stops. Runs INSIDE sh1_bgm_parse and leaves the song    */
/* pristine (stopped, stats zeroed) for the integrator's own start.     */
/* ==================================================================== */
static void bgm_stat_reset(void) {
    g_bgmStatFired = g_bgmStatNoteOns = g_bgmStatKeyoffs =
    g_bgmStatStarts = g_bgmStatRekeys = g_bgmStatSteals =
    g_bgmStatStops = g_bgmStatDrops = 0;
    g_bgmSession = 0.0;
    g_bgmLoops = 0;
}

static void bgm_selfcheck(void) {
    printf("[bgm] dump: schema=w99-bgm-1 kdt=%s vab=%s cmd=%s task=%d "
           "division=%d tracks=%d\n",
           g_bgmKdt, g_bgmVab, g_bgmCmd, g_bgmTask, g_bgmDivision,
           g_bgmTracks);
    printf("[bgm] dump: events=%d noteOn=%d noteOff=%d keyOff=%d other=%d "
           "voices=%d\n",
           g_bgmEventCount, g_bgmNoteOnCount, g_bgmNoteOffCount,
           g_bgmKeyOffCount, g_bgmOtherCount, g_bgmVoiceCount);
    if (g_bgmHaveLoop)
        printf("[bgm] dump: loop start=%.6fs end=%.6fs "
               "(src.loop startTick=%d endTick=%d, count=%s) — infinite\n",
               g_bgmLoopStartTime, g_bgmLoopEndTime, g_bgmLoopStartTick,
               g_bgmLoopEndTick, g_bgmLoopCount[0] ? g_bgmLoopCount : "-");
    else
        printf("[bgm] dump: loop: none (plays once)\n");
    for (int i = 0; i < 3 && i < g_bgmEventCount; i++)
        printf("[bgm] dump: %s\n", g_bgmFirst[i]);
    printf("[bgm] dump: pcm cache %d/%d entries, %d/%d note voices with "
           "payload (%d payload-less)\n",
           g_bgmCacheCount, BGM_CACHE_MAX, g_bgmVoiceCount - g_bgmSilentVoices,
           g_bgmVoiceCount, g_bgmSilentVoices);

    /* the simulated walk: 10 s at the 60 Hz vsync cadence (the
     * sh1_audio_tick top-up cadence, sh1_audio.c:6507-6537), the mixer
     * consuming the same frames the clock advances. W110: the walk
     * accumulates in the WIDE int domain — the reported peak is the
     * TRUE pre-clamp sum peak (the DAC saturation, spu.c:1112-1113
     * Clamp16, is the integrator's stage, not the sequencer's).       */
    sh1_bgm_start();
    double dt = 1.0 / 60.0;
    int steps = (int)(BGM_DUMP_WALK_S / dt);   /* 600 */
    int buf[1024];
    int peak = 0;
    for (int s = 0; s < steps; s++) {
        sh1_bgm_tick(dt);
        int frames = (int)((double)g_bgmMixRate * dt + 0.5);   /* 735 */
        for (int done = 0; done < frames; ) {
            int chunk = frames - done < 1024 ? frames - done : 1024;
            memset(buf, 0, (size_t)chunk * sizeof(int));
            sh1_bgm_mix(buf, chunk);
            for (int i = 0; i < chunk; i++) {
                int a = buf[i] < 0 ? -buf[i] : buf[i];
                if (a > peak) peak = a;
            }
            done += chunk;
        }
    }
    int live = 0;
    for (int i = 0; i < BGM_MAX_VOICES; i++)
        if (g_bgmVoice[i].inUse && g_bgmVoice[i].playing) live++;
    printf("[bgm] walk: %.1f s at 60 Hz: fired %d events (noteOn %d, "
           "keyOff %d); loops %d; session %.1f s\n",
           (double)steps * dt, g_bgmStatFired, g_bgmStatNoteOns,
           g_bgmStatKeyoffs, g_bgmLoops, g_bgmSession);
    printf("[bgm] walk: voice starts %d (rekeys %d, steals %d), stops %d "
           "(natural+envelope), dropped %d, live at end %d\n",
           g_bgmStatStarts, g_bgmStatRekeys, g_bgmStatSteals,
           g_bgmStatStops, g_bgmStatDrops, live);
    printf("[bgm] walk: mix peak %d/32767 playing=%d\n",
           peak, g_bgmPlaying);
    sh1_bgm_stop();
    bgm_stat_reset();
}
