/* sh1_audio.c — the SH1X.audio ambient bed player (W95)
 *
 * THE CONTRACT (all four players implement the same semantics):
 *   scenes[0].extras.SH1X.audio = {
 *     schema: "w95-audio-1" (the versioned contract) + format:
 *     "SH1X-AMBIENT" (W16X-A — the embed's identity marker, the
 *     ILM-chara format precedent: a player that meets a room GLB
 *     identifies the ambient embed by NAME; the marker is additive —
 *     a player that does not know it ignores it),
 *     src:    the ambience-chain provenance (unbiased data),
 *     bed: [ { sfx/sfxId/tone/prog/note/classification/condition/guard/
 *              citations (verbatim data), bootPlay, weatherDependent,
 *              voices: [ { vag, center, shift, keyRange, toneVol, pan,
 *                          mode, adsr, pitch, sampleRate, rateLaw, gain,
 *                          frames, loop:{start,end,sustain}, wav(b64),
 *                          vagBytes(b64) } ] } ],
 *     events: [ ... data-only (W95: no WAV) ... ],
 *     vab: the bank identity + the W118 RAW PAYLOAD: vabBytes(b64) —
 *          the byte-exact .VAB the engine loads for the room's overlay
 *          (the whole SFX bank; the closest-to-the-original PS1 form,
 *          the anmRaw precedent's audio twin) }
 *
 * W118 — THE VAB PAYLOAD LAW (the GLB-alone contract, sh1_anm.c:845+/
 * :1067-1081 anmRaw precedent): the player retains the GLB's OWN
 * embedded vabBytes as the room's SFX bank of record (validated: the
 * pVAB/pBAV magic, the VabHdr ps/ts/vs/mvol/fsize, the size-table
 * closure sum(size[1..vs])*8 == fsize - vh — the ripper's own _VabBank
 * law, ipd2gltf.py:3224-3275). The staged DISK file (input/SND/<name>
 * .VAB, input/, the booted GLB's dir) is a FALLBACK, never a
 * requirement — the embed always wins. The bank is exposed for the
 * SFX path (sh1_audio_vab_bytes): a player that wants any of the
 * map's other SFX (the "some sound effects are missing" class — every
 * sfxId resolves inside the bank, sfxId-1280 -> g_Vab_InfoTable,
 * sd_dat.c:815) decodes its VAG the same DuckStation way the wav was
 * made. FOGPOC_VABDUMP=1 prints the retained bank's law.
 *
 * PLAYBACK DEFAULT: the bed rows with bootPlay == true; a
 * weatherDependent row plays only while the runtime weather includes
 * rain (the same derivation the env.particleCompile consumers use).
 * Each row plays ALL its voices simultaneously (the SdVoKeyOn law,
 * smf_snd.c:1250-1257: every tone of the program whose key range covers
 * the note). Each voice loops [loop.start, loop.end) frames while
 * loop.sustain, else plays once. Voice loudness = gain (the SdUtKeyOnV
 * volume law, smf_snd.c:1480-1498, normalized 0..1).
 *
 * The WAV payload is a LOSSLESS PCM16 mono decode of the SPU ADPCM at
 * the SPU playback rate 44100*pitch/0x1000 (see ipd2gltf _room_audio).
 * W110 (the end-to-end fidelity audit): the players resample with the
 * SPU's OWN law — the 4-tap Gaussian kernel of SPU::Voice::Interpolate
 * (swanstation spu.cpp:1252-1329, the taps :1324-1327) driven by the
 * hardware pitch counter (spu.cpp:1400-1410: counter.bits +=
 * min(pitch,0x3FFF); the sample position = counter>>12, the
 * interpolation index = counter bits 4..11, spu.h:165-166) — replacing
 * the old linear 2-tap approximation (the "modern-DAC" stopgap).
 * The MIX sums the voices in a wide accumulator and saturates at the
 * DAC exactly like the SPU (spu.cpp:1669-1684: int32 left_sum += every
 * voice; :1726 ApplyVolume(Clamp16(left_sum), main_volume) — the sum
 * is CLAMPED (spu.h:307) BEFORE the master volume) — the old
 * (short)(out[f] + (short)(s*gain)) WRAPPED mod 2^16 on every
 * over-full-scale sum (ER04FE's 2-voice bed: the true sum peaked
 * 1.186x FS, 1.36% of all frames wrapped — the owner's "distorted and
 * clipping" report).
 *
 * W101: vagBytes is the RAW 4-bit SPU-ADPCM VAG payload, base64 — the
 * byte-exact game data (the SAME law the KDT BGM's bgm.vags table
 * established, W99-G1). It rides BESIDE the wav for the "closest to
 * the original" archival contract; the players today consume the wav
 * (a future player decodes vagBytes with the DuckStation
 * SPU::Voice::DecodeBlock law — 16 B block = 28 samples, the block
 * flags carrying the SPU loop points — exactly how the wav was made).
 *
 * The scene switch stops the bed; the audio device is optional (the
 * dynamic-SDL contract of run_window_sdl: absent SDL2 audio = a silent
 * no-op, never an error). FOGPOC_AUDIO=0 disables audio entirely.
 *
 * W104-A: the WINDOWS ROOT CAUSE — the SDL2 path dlopens "SDL2.dll",
 * which stock Windows machines DO NOT HAVE (the release zips bundle no
 * DLL), so on Windows the device open silently failed and NOTHING
 * played. THE FIX: a Windows-native winmm waveOut fallback (winmm.dll
 * ships with every Windows, loaded dynamically the same way — no
 * import lib, no bundled DLL). The queue law mirrors the SDL path: a
 * fixed ring of WO_NBUF x 2048-frame buffers; each tick reclaims
 * WHDR_DONE headers and keeps up to WO_NBUF-2 in flight (~278 ms at
 * 44.1 kHz — the same jitter-tolerant top-up contract as the 150 ms
 * SDL queue). SDL2 (when present) stays preferred; waveOut is the
 * fallback. The audio status line now carries the backend (sdl2 /
 * waveOut / none).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>      /* W105: sin() — the --audio-test beep synth */

/* W134-A9: the SFX dispatch API surface (src/sh1_audio_sfx.h) — this TU
 * includes its own header so the compiler enforces the signatures; the
 * primary's walk wiring point (sh1_dms.c's SD_Call dispatch) is the
 * header's own banner contract. */
#include "sh1_audio_sfx.h"
#include "sh1_log.h" /* W155: the canonical log law */

/* W143 (the owner's log prune): the verbose tier accessor (defined in
 * sh1_main.c, included later in the unity build — the extern is the
 * established convention, e.g. sh1_dms.c's sh1_main_glb_dir). */
extern int sh1_log_verbose(void);

/* This TU is compiled as part of the unity build (fog_poc.c includes
 * sh1_json.c + sh1_scene.c BEFORE this file): the JValue API
 * (jget/jat/jarr/jint/jnum/jstr/jcount) and sh_b64_decode are visible
 * as same-TU statics. The wallpaper JNI build uses the same include
 * order (see fog_poc.c / the bench android gate). */

/* ---- the API (used before definition below) ---- */
void sh1_audio_free(void);
void sh1_audio_bed_stop(void);
void sh1_audio_master_volume(int volume0100);   /* W107: the host bus */
int  sh1_audio_master_volume_get(void);

/* ------------------------------------------------------------------ */
/* the decoded voice                                                   */
/* ------------------------------------------------------------------ */
/* ==================================================================== */
/* W111: the SPU ADSR ENVELOPE — the verbatim SwanStation port.          */
/*                                                                      */
/* THE LAW (swanstation src/core/spu.cpp + spu.h — the hardware        */
/* reference; every constant cited at its use site):                   */
/*   - the register pair is the VAB's own VagAtr.adsr1/adsr2 (u16 each,*/
/*     include/psyq/libsnd.h:131-132; the game writes them VERBATIM    */
/*     per voice: adsr_set, smf_io.c:798-806 — the key-on attr mask     */
/*     0x6019F carries SPU_VOICE_ADSR_ADSR1|ADSR2 (smf_io.c:1064-      */
/*     1073)) into the SPU voice registers 0x08/0x0A (the ADSR1/2      */
/*     write law, swanstation WriteVoiceRegister spu.cpp:642-656:      */
/*     bits_low/bits_high of the 32-bit ADSRRegister union).           */
/*   - the field decode (spu.h:106-125): ADSR1 — sustain_level bits     */
/*     0-3, decay_rate_shr2 4-7, attack_rate 8-14, attack_exponential   */
/*     15; ADSR2 — release_rate_shr2 16-20, release_exponential 21,     */
/*     sustain_rate 22-28, sustain_direction_decrease 30,               */
/*     sustain_exponential 31.                                          */
/*   - the rate table (ComputeADSRTableEntries, spu.cpp:1033-1072):     */
/*     rate < 48 -> ticks = 1, step = (decreasing ? (-8+(rate&3))       */
/*     : (7-(rate&3))) << (11-(rate>>2)); rate >= 48 -> ticks =         */
/*     1<<((rate>>2)-11), step = -8+(rate&3) / 7-(rate&3).              */
/*   - the envelope tick (VolumeEnvelope::Tick, spu.cpp:1102-1135):     */
/*     counter--; a counter still > 0 holds the level; the expiry       */
/*     reloads counter and applies the step. The EXPONENTIAL mode:      */
/*     decreasing -> step = (step*level)>>15 (the exponential decay      */
/*     divide); increasing -> once the level is past 0x6000 the rise     */
/*     slows (rate<40: step>>=2; rate>=44: counter>>=2; else both       */
/*     >>=1). The level clamps to [0, 0x7FFF] (ENVELOPE_MIN/MAX_VOLUME, */
/*     spu.h:52-53).                                                    */
/*   - the phases (UpdateADSREnvelope, spu.cpp:1160-1193): Attack —     */
/*     target 32767, increasing, the attack rate/mode; Decay — target   */
/*     min((sustain_level+1)*0x800, 0x7FFF), decreasing, ALWAYS         */
/*     exponential; Sustain — target 0, the sustain rate/direction/     */
/*     mode (the phase never advances on its target, spu.cpp:1199);     */
/*     Release — target 0, decreasing, the release rate/mode. The      */
/*     advance law (TickADSR, spu.cpp:1195-1209): a non-Sustain phase    */
/*     whose level crossed its target advances (GetNextADSRPhase,       */
/*     spu.cpp:1008-1031: Attack->Decay->Sustain; Sustain stays;        */
/*     Release -> Off — the voice ends).                                */
/*   - key on/off (spu.cpp:972-1006): KeyOn = Attack from level 0;       */
/*     KeyOff (a no-op from Off/Release) = Release; the game's own      */
/*     stops ride it (Sd_SfxStop -> SdVoKeyOff: adsr_set (the tone's    */
/*     OWN pair) + SpuSetKey(SPU_OFF), smf_snd.c:1297-1332).            */
/*   - the application (SampleVoice, spu.cpp:1377-1396): the frame's    */
/*     sample is ApplyVolume(sample, adsr_volume) — the truncating      */
/*     (sample*level)>>15 of spu.h:309 — BEFORE the per-channel volume, */
/*     and TickADSR runs AFTER the frame's sample (the SPU cadence:     */
/*     one envelope tick per output frame at 44100).                    */
/*                                                                      */
/* THE PLAYER CONTRACT (the W110-B interop): the envelope engages ONLY  */
/* when the voice carries an ADSR pair (the GLB "adsr" field,            */
/* ipd2gltf.py:3531) — a voice with no pair keeps the W110 law EXACTLY  */
/* (flat gain; the one-shot verdict stop unchanged). A loop:false one-  */
/* shot with a pair now decays naturally between the key-on and the     */
/* hard stop. The rr_off pair (0,0 — the driver's own silence form,     */
/* smf_io.c:808-816) is the flat law (the corpus carries no 0/0 tone). */
/* ==================================================================== */
enum { SH1_ADSR_OFF = 0, SH1_ADSR_ATTACK = 1, SH1_ADSR_DECAY = 2,
       SH1_ADSR_SUSTAIN = 3, SH1_ADSR_RELEASE = 4 };

typedef struct {
    /* the register pair (provenance; the VagAtr fields the game's      */
    /* adsr_set writes per voice)                                        */
    unsigned adsr1, adsr2;
    /* the decoded fields (spu.h:106-125)                               */
    int sustain_level, decay_rate, attack_rate, attack_exp;
    int release_rate, release_exp, sustain_rate, sustain_dec, sustain_exp;
    /* the live envelope (Voice: adsr_envelope/adsr_phase/adsr_target,   */
    /* spu.h:248-250 + regs.adsr_volume spu.h:155)                       */
    int phase;          /* SH1_ADSR_* — the ADSRPhase enum, spu.h:225   */
    int target;         /* the phase target                              */
    int level;          /* the adsr_volume, 0..0x7FFF                    */
    int counter;        /* VolumeEnvelope::counter (spu.h:204)          */
    int rate;           /* VolumeEnvelope::rate (spu.h:205)             */
    int decreasing, exponential;   /* spu.h:206-207                      */
    int on;             /* the pair is present and nonzero              */
} Sh1Adsr;

/* the rate table — ComputeADSRTableEntries verbatim (spu.cpp:1033-1072)*/
typedef struct { int ticks; int step; } Sh1AdsrTabEntry;
#define SH1_ADSR_RATES 128
static Sh1AdsrTabEntry sh1_adsr_table[2][SH1_ADSR_RATES];
static int sh1_adsr_table_built = 0;
static void sh1_adsr_table_build(void) {
    if (sh1_adsr_table_built) return;
    for (int decreasing = 0; decreasing < 2; decreasing++) {
        for (int rate = 0; rate < SH1_ADSR_RATES; rate++) {
            if (rate < 48) {
                sh1_adsr_table[decreasing][rate].ticks = 1;
                if (decreasing)
                    sh1_adsr_table[decreasing][rate].step =
                        (int)((unsigned)(-8 + (rate & 3)) << (11 - (rate >> 2)));
                else
                    sh1_adsr_table[decreasing][rate].step =
                        (7 - (rate & 3)) << (11 - (rate >> 2));
            } else {
                sh1_adsr_table[decreasing][rate].ticks =
                    1 << ((rate >> 2) - 11);
                if (decreasing)
                    sh1_adsr_table[decreasing][rate].step = -8 + (rate & 3);
                else
                    sh1_adsr_table[decreasing][rate].step = 7 - (rate & 3);
            }
        }
    }
    sh1_adsr_table_built = 1;
}

/* VolumeEnvelope::Reset (spu.cpp:1074-1082)                           */
static void sh1_adsr_env_reset(Sh1Adsr *a, int rate, int decreasing,
                               int exponential) {
    sh1_adsr_table_build();
    a->rate = rate;
    a->decreasing = decreasing;
    a->exponential = exponential;
    a->counter = sh1_adsr_table[decreasing][rate].ticks;
}

/* UpdateADSREnvelope (spu.cpp:1160-1193) — the phase's target + rate   */
static void sh1_adsr_update(Sh1Adsr *a) {
    switch (a->phase) {
        case SH1_ADSR_OFF:
            a->target = 0;
            sh1_adsr_env_reset(a, 0, 0, 0);
            return;
        case SH1_ADSR_ATTACK:
            a->target = 32767;                      /* spu.cpp:1170    */
            sh1_adsr_env_reset(a, a->attack_rate, 0, a->attack_exp);
            break;
        case SH1_ADSR_DECAY:
            a->target = (a->sustain_level + 1) * 0x800;   /* spu.cpp:1175 */
            if (a->target > 0x7FFF) a->target = 0x7FFF;
            sh1_adsr_env_reset(a, a->decay_rate << 2, 1, 1); /* :1177   */
            break;
        case SH1_ADSR_SUSTAIN:
            a->target = 0;                           /* spu.cpp:1181    */
            sh1_adsr_env_reset(a, a->sustain_rate, a->sustain_dec,
                               a->sustain_exp);     /* spu.cpp:1182    */
            break;
        case SH1_ADSR_RELEASE:
            a->target = 0;                           /* spu.cpp:1185    */
            sh1_adsr_env_reset(a, a->release_rate << 2, 1, a->release_exp);
            break;
        default: break;
    }
}

/* GetNextADSRPhase (spu.cpp:1008-1031)                                 */
static int sh1_adsr_next_phase(int phase) {
    switch (phase) {
        case SH1_ADSR_ATTACK:  return SH1_ADSR_DECAY;
        case SH1_ADSR_DECAY:   return SH1_ADSR_SUSTAIN;
        case SH1_ADSR_SUSTAIN: return SH1_ADSR_SUSTAIN;
        default: break;         /* Release -> Off (spu.cpp:1025-1030)   */
    }
    return SH1_ADSR_OFF;
}

/* VolumeEnvelope::Tick (spu.cpp:1102-1135) — returns the NEW level     */
static int sh1_adsr_env_tick(Sh1Adsr *a, int current_level) {
    a->counter--;                    /* spu.cpp:1104                    */
    if (a->counter > 0) return current_level;   /* spu.cpp:1105-1106     */

    const Sh1AdsrTabEntry *te = &sh1_adsr_table[a->decreasing][a->rate];
    int step = te->step;              /* spu.cpp:1109                    */
    a->counter = te->ticks;           /* spu.cpp:1110                    */

    if (a->exponential) {             /* spu.cpp:1112-1131               */
        if (a->decreasing)
            step = (step * current_level) >> 15;   /* spu.cpp:1115       */
        else {
            if (current_level >= 0x6000) {         /* spu.cpp:1118       */
                if (a->rate < 40)
                    step >>= 2;                    /* spu.cpp:1121       */
                else if (a->rate >= 44)
                    a->counter >>= 2;              /* spu.cpp:1123       */
                else {
                    step >>= 1;                    /* spu.cpp:1126       */
                    a->counter >>= 1;               /* spu.cpp:1127       */
                }
            }
        }
    }

    int nl = current_level + step;
    if (nl < 0) nl = 0;               /* ENVELOPE_MIN_VOLUME, spu.h:52    */
    if (nl > 0x7FFF) nl = 0x7FFF;     /* ENVELOPE_MAX_VOLUME, spu.h:53    */
    return nl;                        /* spu.cpp:1133-1134                */
}

/* TickADSR (spu.cpp:1195-1209) — the level tick + the phase advance     */
static void sh1_adsr_frame(Sh1Adsr *a) {
    a->level = sh1_adsr_env_tick(a, a->level);   /* spu.cpp:1197          */
    if (a->phase != SH1_ADSR_SUSTAIN) {          /* spu.cpp:1199          */
        const int reached = a->decreasing
            ? (a->level <= a->target) : (a->level >= a->target);
        if (reached) {                          /* spu.cpp:1201-1207      */
            a->phase = sh1_adsr_next_phase(a->phase);
            sh1_adsr_update(a);
        }
    }
}

/* Voice::KeyOn (spu.cpp:972-988)                                       */
static void sh1_adsr_key_on(Sh1Adsr *a) {
    if (!a->on) return;
    a->level = 0;                     /* regs.adsr_volume = 0 (:976)    */
    a->phase = SH1_ADSR_ATTACK;        /* adsr_phase = Attack (:986)     */
    sh1_adsr_update(a);
}

/* Voice::KeyOff (spu.cpp:990-997)                                      */
static void sh1_adsr_key_off(Sh1Adsr *a) {
    if (!a->on) return;
    if (a->phase == SH1_ADSR_OFF || a->phase == SH1_ADSR_RELEASE)
        return;                       /* spu.cpp:992                    */
    a->phase = SH1_ADSR_RELEASE;      /* spu.cpp:995                    */
    sh1_adsr_update(a);
}

/* Voice::ForceOff (spu.cpp:999-1006)                                   */
static void sh1_adsr_force_off(Sh1Adsr *a) {
    if (!a->on) return;
    if (a->phase == SH1_ADSR_OFF) return;
    a->level = 0;
    a->phase = SH1_ADSR_OFF;
}

/* the register decode: a pair of u16s -> the fields (spu.h:106-125).    */
/* Returns 0 for the flat law (the pair absent or the rr_off 0,0 form).  */
static int sh1_adsr_set_regs(Sh1Adsr *a, unsigned adsr1, unsigned adsr2) {
    a->adsr1 = adsr1 & 0xFFFFu;      /* the registers are u16 domain     */
    a->adsr2 = adsr2 & 0xFFFFu;
    if (a->adsr1 == 0 && a->adsr2 == 0) {   /* rr_off, smf_io.c:808-816  */
        a->on = 0;
        return 0;
    }
    a->sustain_level = a->adsr1 & 0xF;                 /* bits 0-3      */
    a->decay_rate   = (a->adsr1 >> 4) & 0xF;           /* bits 4-7      */
    a->attack_rate  = (a->adsr1 >> 8) & 0x7F;          /* bits 8-14     */
    a->attack_exp   = (a->adsr1 >> 15) & 1;            /* bit 15        */
    a->release_rate = a->adsr2 & 0x1F;                 /* bits 16-20    */
    a->release_exp  = (a->adsr2 >> 5) & 1;              /* bit 21        */
    a->sustain_rate = (a->adsr2 >> 6) & 0x7F;           /* bits 22-28    */
    a->sustain_dec  = (a->adsr2 >> 14) & 1;            /* bit 30        */
    a->sustain_exp  = (a->adsr2 >> 15) & 1;            /* bit 31        */
    a->phase = SH1_ADSR_OFF;
    a->level = 0;
    a->on = 1;
    return 1;
}

typedef struct {
    short *pcm;             /* PCM16 mono frames (malloc'd)              */
    int frames;             /* frame count                               */
    int rate;               /* the WAV sample rate (the SPU play rate)   */
    int loopStart, loopEnd; /* SPU loop points, frames (smpl semantics)  */
    int looping;            /* loop.sustain                               */
    float gain;             /* 0..1, the SdUtKeyOnV law / 0x3FFF         */
    Sh1Adsr adsr;           /* W111: the tone's ADSR1/2 pair + envelope  */
    /* W110: the SPU voice state — the hardware pitch-counter law
     * (swanstation spu.cpp:1400-1410): counter.bits += min(pitch,
     * 0x3FFF) per output frame; the sample position = counter>>12; the
     * Gaussian interpolation index = counter bits 4..11 (spu.h:165).
     * u64 so the "absolute samples since key-on" never wraps.        */
    unsigned long long counter;  /* the pitch counter (12-bit fraction) */
    unsigned pitch;               /* the pitch register (capped 0x3FFF)    */
    int playing;
    int serialXa;                 /* W111: the CD-XA serial-input voice —
                                   * the hardware law (spu.cpp:1699-1707:
                                   * the CD audio sums per frame straight
                                   * into the mix, ApplyVolume(cd, vol) —
                                   * NO voice interpolator, NO pitch
                                   * counter, NO ADSR): a 1:1 flag */
    int reverbOn;                 /* W136-T3/W236: the per-voice reverb
                                   * gate — SpuSetReverbVoice(true/false,
                                   * voice) from VagAtr.mode & (1<<2)
                                   * (smf_snd.c:1520-1527): swanstation's
                                   * m_reverb_on_register (spu.h:313-316)
                                   * — when set, the voice's frame
                                   * contribution feeds g_revAcc (the
                                   * convolver input, mix_frame_at)     */
} Sh1AudioVoice;

#define SH1_AUDIO_MAX_VOICES 16
#define SH1_AUDIO_MAX_BED    16
/* W104-F: the VOICE POOL. The old code capped VOICES PER ROW (16) but
 * indexed g_voices[g_voiceCount] with NO total bound — a room whose bed
 * rows sum past 16 voices wrote past the 16-entry pool (latent heap
 * corruption; the audit found no shipped room trips it, but the
 * birthday was loaded). The pool is now 256 entries with a loud
 * one-time drop note — the PLAYER'S OWN limit, not an engine law (the
 * engine's SdVoKeyOn plays every tone of every bootPlay row).        */
#define SH1_AUDIO_VOICE_POOL 256

typedef struct {
    char sfx[40];
    int sfxId;
    int bootPlay;
    int weatherDependent;
    int loopVerdict;   /* W134-A9: the row's own loop classification (the
                         * ripper's decomp play/stop evidence — the runtime
                         * SFX dispatch's loop verdict consult)          */
    int voiceIdx[SH1_AUDIO_MAX_VOICES];
    int voiceCount;
} Sh1AudioBedRow;

static Sh1AudioVoice g_voices[SH1_AUDIO_VOICE_POOL];
static int g_voiceCount = 0;
/* W137: THE XA STREAM CLOCK — the VBlanks the current line still streams.
 * The engine ends a line by the clock, not by its output: xaAudioLength =
 * gSDXATable[idx].audioLength + 32 (sd_call.c:935), and the stop task is
 * added once VSync(SyncMode_Count) - vSyncTimeSinceBoot passes it (:1732-
 * 1736, :1785-1796). < 0 = no line. */
static double g_dlgStreamLeft = -1.0;
/* W153-A: THE XA STOP STATE MACHINE'S STATE (sd_call.c:1088-1142 — the
 * full law block sits at the dialogue section beside its walk). The
 * enum is the engine's own e_XaStopState (sd_call.h:144-151); the
 * statics are the engine's own g_Sd_AudioStreamingStates.xaStopState /
 * g_Sd_AudioWork.isXaStopping / gSDVolConfig.volumeXa+volumeXaToSet
 * (sd_call.h:196-212), plus the port's voice-pool projection of the
 * ONE serial register (g_xaStopVoice) and the stream generation the
 * fire re-arms (g_dlgStreamGen — the machine must not end a NEWER
 * line's stream). Declared here: the pool teardown
 * (sh1_audio_free/cs_pool_reset) resets the machine with the pool. */
enum {
    XaStopState_FadeOut = 0,   /* e_XaStopState (sd_call.h:144-151)      */
    XaStopState_Mute = 1,
    XaStopState_PauseDisc = 2,
    XaStopState_Cleanup = 3
};
static int g_xaStopState = XaStopState_FadeOut;  /* g_Sd_AudioStreaming-
                                                 * States.xaStopState      */
static int g_xaStopping = 0;      /* g_Sd_AudioWork.isXaStopping — the task
                                   * armed (the pool task 2's presence)    */
static int g_xaVol = 84;          /* gSDVolConfig.volumeXa — the serial
                                   * input volume, Q7 units. W197-XABOOT:
                                   * initialized to the POST-SD_Init form
                                   * (volumeXa = 84, sd_call.c:374 — SD_Init
                                   * runs ONCE at boot, game_main.c:159,
                                   * before any audio): every first-boot
                                   * dialogue fire queues its stop task
                                   * from this STANDING value (sd_call.c:
                                   * 838-842), so the pre-first-fire form
                                   * is 84, never the bss 0. The parse-path
                                   * re-assert (sh1_audio_free) and the
                                   * fresh-session re-entry
                                   * (sh1_audio_dialogue_xa_boot_form)
                                   * write the same value. */
static int g_xaVolToSet = 0;      /* gSDVolConfig.volumeXaToSet — the bss 0
                                   * stands (SD_Init never writes it; the
                                   * load walk's Initialize does, sd_call.c:
                                   * 890-901) */
static int g_xaStopVoice = -1;    /* the port's voice-pool projection of
                                   * the ONE serial register (the voice the
                                   * machine is fading; -1 = none live)    */
static int g_xaStopVol = 0;       /* W222: the machine's OWN fade volume —
                                   * the engine's volumeXa as the stop walk
                                   * sees it (sd_call.c:1095-1097). The
                                   * port's shared g_xaVol is the standing
                                   * serial pair the newest FIRE owns (the
                                   * W153-A fire-time collapse of the load
                                   * walk's Initialize write, sd_call.c:
                                   * 900-901 — whose true engine position
                                   * is AFTER the whole stop walk), so at
                                   * a superseding fire the fade rides this
                                   * snapshot of the OLD standing value;
                                   * the standalone walk (no newer fire)
                                   * mirrors it back into the shared pair
                                   * — the engine's real single variable. */
static int g_dlgStreamGen = 0;    /* the stream generation — the fire re-
                                   * arms g_dlgStreamLeft; the machine must
                                   * not end a NEWER line's stream      */
static int g_xaStopGen = 0;       /* the generation the machine stopped    */
/* W166: THE Sd_AudioStreamingCheck TWIN's TASK-POOL TIMELINE — the
 * engine's own variables, verbatim roles (sd_call.c):
 *   g_xaIdxEngine   = g_Sd_AudioWork.xaAudioIdx  — the XaPlaying flag:
 *                     set SYNCHRONOUSLY at the fire (Sd_XaAudioPlayTaskAdd
 *                     :840, BEFORE the queued tasks run), cleared by the
 *                     queued stop walk's Cleanup (:1127), re-set by the
 *                     load walk's EnableAudio (:968) for the line's own
 *                     window, cleared again by the line-end auto-stop.
 *   g_xaTaskPending = g_Sd_XaTaskPending (:834) — true from the fire
 *                     until the load walk's StartRead (:962).
 *   g_xaStopTicks   = the queued stop task's remaining walk ticks
 *                     (Sd_TaskPoolAdd(2) at the fire :838 — the engine
 *                     queues the stop FIRST on EVERY play fire; the walk:
 *                     FadeOut -24/tick until < 2, Mute, PauseDisc,
 *                     Cleanup — 1/tick, first-try CD).
 *   g_xaLoadTicks   = the queued play task's remaining walk ticks
 *                     (Sd_TaskPoolAdd(1) :842; the walk: Initialize,
 *                     SetMode, PrepareFilter, SetFilter, CalculateLba,
 *                     Seek, StartRead (pending=false), EnableAudio —
 *                     8 states, 1/tick, first-try CD).
 *   g_xaIdxQueued   = g_Sd_AudioWork.xaAudioIdxCheck — the play task's
 *                     line (re-set at EnableAudio).
 * The POOL ORDER is the engine's: the stop walk runs to completion
 * BEFORE the load walk starts (pool[0]=2 pops at Cleanup's
 * Sd_TaskPoolUpdate, sd_call.c:1126-1136). */
static int g_xaIdxEngine = 0;    /* g_Sd_AudioWork.xaAudioIdx            */
static int g_xaTaskPending = 0;  /* g_Sd_XaTaskPending                    */
static int g_xaStopTicks = 0;    /* the stop task's walk countdown        */
static int g_xaLoadTicks = 0;    /* the play task's walk countdown        */
static int g_xaIdxQueued = 0;    /* xaAudioIdxCheck — the queued line     */
static int g_xaKeyonVoice = -1;  /* W207-XAANCHOR: the STAGED audible
                                   * key-on — the voice the load walk's
                                   * EnableAudio edge keys on. THE ENGINE'S
                                   * AUDIBLE START is NOT the fire: the
                                   * fire's own tick is SILENT (the serial
                                   * CD-mix is OFF — the standing Mute's
                                   * SdSetSerialAttr(0,0,0), sd_call.c:1110
                                   * — and stays off through the whole
                                   * implicit-stop walk + the load walk);
                                   * the mix only opens at the load walk's
                                   * LAST state, XaLoadState_EnableAudio
                                   * (SdSetSerialAttr(0, 0, 1), sd_call.c:
                                   * 970 — SS_SERIAL_A/SS_MIX, SPU_COMMON_
                                   * CDMIX on, smf_snd.c:440-466), the
                                   * same tick that re-sets xaAudioIdx
                                   * (:968) and re-anchors the stream
                                   * clock (:971-972, the #925 law's
                                   * origin). MEASURED on the cutscene
                                   * emulator (the original code, serial
                                   * taps): the audible key-on lands
                                   * fire+11 (NURSE2 4662, first-try CD,
                                   * S=4) .. fire+19 (real-CD, 2-vb rung)
                                   * .. fire+24 (AMUSE2's longest) — the
                                   * port's fire+0 was the W122 collapse.
                                   * -1 = nothing staged (idle, cancelled
                                   * by the stop compaction — the engine's
                                   * TaskPoolAdd(2) removes the standing
                                   * play task, sd_call.c:1203-1220, the
                                   * line NEVER keys on; superseded by a
                                   * re-fire; or the data-only fire — no
                                   * payload voice). */
static int g_dlgBindCount;      /* W187-C F1: the dialogue bind cache's count
                                 * (the cache itself lives at the XA registry,
                                 * :5244+ — the tentative declaration lets the
                                 * two pool resets clear it; a stale entry
                                 * aliases the re-parsed pool) */

/* the stop walk's tick count from a standing serial volume — the
 * engine's own FadeOut law (sd_call.c:1094-1103): the FadeOut state
 * ALWAYS runs its tick first (Sd_XaVolumeSet, -24, THEN the < 2 check
 * advances the state), then Mute, PauseDisc, Cleanup (1/tick each,
 * first-try CD). W187-B F4: a standing volume already < 2 still spends
 * ONE FadeOut tick (the old form returned 0 + 3 = 3 for vol 0/1 — the
 * engine's walk is 1 + 3 = 4; the edge needs a stop fired while the
 * serial volume has already faded, e.g. a second stop after a
 * completed fade). */
static int xa_stop_walk_ticks(int vol) {
    int t = (vol < 2) ? 1 : 0;   /* the FadeOut tick always runs once */
    while (vol >= 2) { vol -= 24; t++; }
    return t + 3;
}
static Sh1AudioBedRow g_bed[SH1_AUDIO_MAX_BED];
static int g_bedCount = 0;
static int g_muted = 0;
static int g_active = 0;        /* the bed is playing                     */
static int g_disabled = 0;      /* FOGPOC_AUDIO=0 / parse absent          */
static int g_rainNow = 0;       /* the weatherDependent gate state        */
static double g_masterVol = 1.0; /* W107: the HOST volume surface (0..100
                                  * -> 0..1 linear, the Lively IPC cmd_volume
                                  * / the wallpaper's AudioTrack volume — the
                                  * player-side bus gain, NOT an engine
                                  * accuracy surface: the game's own master
                                  * volume lives in the SPU output stage) */
static char g_vabName[24];
static int g_reverbDepth = -1;
/* W16X-A: the ambient embed's format marker (the SH1X-AMBIENT schema) —
 * parsed off the audio dict at the boot, surfaced on the status line
 * (the recognition proof: the player NAMES the embed it is playing).
 * Empty = a pre-W16X GLB (the marker is additive; the old corpus keeps
 * parsing unchanged — the graceful-no-op law). */
static char g_audioFormat[24];

/* ==================================================================== */
/* W136-T3: THE SPU VOICE TABLE — the game's OWN allocation law, ported   */
/* verbatim (the law that governs every SFX key-on).                      */
/*                                                                        */
/* THE ENGINE TRUTH (silent-hill-decomp, every line cited):                */
/*   SD_Init (sd_call.c:306-320) calls SdSetReservedVoice(SD_VOICE_       */
/*   COUNT) (sd_call.c:311) — sd_reserved_voice = 24 = SD_VOICE_COUNT     */
/*   (libsd.h:11; the check `voices >= 0x19` rejects only >= 25,          */
/*   smf_snd.c:391-404): the SE allocator may use ALL 24 SPU voices.     */
/*   SdVoKeyOn (smf_snd.c:1217-1295, 0x800A0AA0) — per matching tone:    */
/*     pass 1 (:1259-1268): vc = 0; while (SpuGetKeyStatus(spu_ch_tbl     */
/*       [vc]) != SPU_OFF) { if (++vc > sd_reserved_voice-1) { vc = -1;  */
/*       break; } } — the FIRST voice whose HARDWARE key status is Off.   */
/*     pass 2 (:1271-1285): if vc == -1: vc = 0; while (SmfGetPort(vc)-> */
/*       stat_16 != 0) { ... } — the FIRST voice the DRIVER no longer     */
/*       tracks (smf_port[vc].stat_16 == 0): a voice whose envelope       */
/*       tail is still sounding (hardware on) but whose port was freed   */
/*       by a SdVoKeyOff stop — THE STEAL.                                */
/*     both fail (:1287-1290): vc = -1 — SdUtKeyOnV is NEVER called;      */
/*       Sd_SfxPlay sees voiceIdx(0xFF as u8) >= SD_VOICE_COUNT          */
/*       (sd_call.c:488-496) and returns NO_VALUE — the tone is          */
/*       dropped outright. The engine never steals a driver-TRACKED       */
/*       voice.                                                           */
/*   SdUtKeyOnV's own pre-keyoff (smf_snd.c:1420-1426): rr_off(vo) —      */
/*     ADSR1=0, ADSR2=0, a_mode=5 (smf_io.c:808-816, the release-rate   */
/*     kill) — then do { SpuSetKey(SPU_OFF, voice); } while (status !=   */
/*     2 && status != 0): the stolen voice's OLD sound is cut dead       */
/*     BEFORE the new attrs are written; the key-on itself restarts the  */
/*     voice from envelope 0 (the hardware law: Voice::KeyOn zeroes      */
/*     regs.adsr_volume and re-enters Attack — swanstation spu.cpp:     */
/*     972-988, applied at :1753-1757 after the frame's first sample).   */
/*   The stop family's port-freeing (SdVoKeyOff, smf_snd.c:1297-1332):   */
/*     stat_16 = 0 IMMEDIATELY, the voice enters Release (SpuSetKey      */
/*     SPU_OFF) and keeps sounding its tail — so a re-fire after a stop  */
/*     STEALS the still-releasing voice. That pair (hardware-on +        */
/*     driver-free) is exactly pass 2's target.                           */
/*   The MIDI/seq side's own allocator (voice_check, smf_io.c:818-844)    */
/*   is a DIFFERENT law (pass 2 takes stat == SPU_OFF_ENV_ON || SPU_OFF)  */
/*   — the BGM voices; the SFX path's law is SdVoKeyOn's above.          */
/*                                                                        */
/* THE PORT MODEL: one table of the 24 hardware voices. A slot is         */
/* "hardware-on" while the pool voice bound to it is playing (its        */
/* envelope not yet Off — the pool voice's playing flag IS the key       */
/* status twin); owner == the smf_port stat_16 twin (the sfxId that      */
/* owns the slot; 0 = driver-free). The XA/serial voices never claim a   */
/* slot (the CD serial input is not an SPU voice — spu.cpp:1699-1707).   */
/* Divergences (documented): (1) the port's BGM is the pre-baked event  */
/*   stream, NOT the live KDT interpreter, so the BGM family's own       */
/*   hardware voices (voice_check's law, smf_io.c:818-844) do not hold   */
/*   slots in this table — the engine's SFX allocation competes with     */
/*   them only through pass 1's hardware status (a live-KDT port would   */
/*   bind slots through that own law); (2) a naturally-finished voice   */
/*   collapses to off at once in the port — the engine holds it keyed-on  */
/*   (SPU_ON_ENV_OFF, busy for pass 1) for the ~2 auto-key-off ticks    */
/*   before the walk frees it (allocation-equivalent outside that        */
/*   window: pass 1 takes the slot in both forms once the status is     */
/*   SPU_OFF).                                                             */
/* ==================================================================== */
#define SH1_SPU_VOICE_COUNT 24     /* SD_VOICE_COUNT, libsd.h:11 */
typedef struct {
    int poolIdx;   /* the pool voice sounding on this SPU voice (-1 none) */
    int owner;     /* smf_port[vc].stat_16 twin: the owning sfxId (0 free) */
} Sh1SpuVoiceSlot;
static Sh1SpuVoiceSlot g_spu24[SH1_SPU_VOICE_COUNT];
static int g_spu24Printed = 0;     /* the drop-note once flag */

static void spu24_reset(void) {
    for (int i = 0; i < SH1_SPU_VOICE_COUNT; i++) {
        g_spu24[i].poolIdx = -1;
        g_spu24[i].owner = 0;
    }
    g_spu24Printed = 0;
}

/* SpuGetKeyStatus's busy form for the allocation scan (smf_snd.c:1261):
 * a slot is hardware-ON while a live pool voice bound to it is playing
 * (the envelope not yet Off). serialXa never claims a slot, so a bound
 * pool voice is always an SPU path voice. */
static int spu24_busy(int vc) {
    if (vc < 0 || vc >= SH1_SPU_VOICE_COUNT) return 1;   /* out of domain */
    int pi = g_spu24[vc].poolIdx;
    if (pi < 0 || pi >= g_voiceCount) return 0;           /* nothing bound */
    const Sh1AudioVoice *v = &g_voices[pi];
    return (v->playing && !v->serialXa) ? 1 : 0;
}

/* SdVoKeyOff / SdUtKeyOffV's stat_16 = 0 (smf_snd.c:1317 / :1659): the
 * slot returns to driver-free while its release tail keeps sounding. */
static void spu24_owner_clear(int vc) {
    if (vc < 0 || vc >= SH1_SPU_VOICE_COUNT) return;
    g_spu24[vc].owner = 0;
}

/* SdUtKeyOnV's key-on bind (:1456-1467 — smf_port[vo].* = the new tone's
 * fields, stat_16 = 1 at :1462). */
static void spu24_bind(int vc, int poolIdx, int sfxId) {
    if (vc < 0 || vc >= SH1_SPU_VOICE_COUNT) return;
    g_spu24[vc].poolIdx = poolIdx;
    g_spu24[vc].owner = sfxId;
}

/* W118: the RAW VAB PAYLOAD — the GLB's own embedded SFX bank (the
 * anmRaw precedent's audio twin; the whole .VAB the engine loads for
 * the room's overlay). The retained bytes are the bank of record for
 * the SFX path; the header fields mirror the metadata block. */
static unsigned char *g_vabRaw = NULL;   /* malloc'd .VAB bytes          */
static int g_vabRawSize = 0;              /* == vab.fileSize (fsize)     */
static int g_vabPs = 0, g_vabTs = 0, g_vabVs = 0, g_vabMvol = 0,
           g_vabFsize = 0;
static int g_vabFromGlb = 0;              /* 1 = the embed, 0 = disk     */

static void vab_payload_free(void) {
    free(g_vabRaw);
    g_vabRaw = NULL;
    g_vabRawSize = 0;
    g_vabPs = g_vabTs = g_vabVs = g_vabMvol = g_vabFsize = 0;
    g_vabFromGlb = 0;
}

/* the booted-GLB dir accessor (sh1_main.c; the W115 corpus-scan
 * precedent — declared here so the W118 disk fallback below can probe
 * the GLB's own directory, the sh1_anm.c:1852 candidate law) */
const char *sh1_main_glb_dir(void);

/* the _VabBank header law (ipd2gltf.py:3224-3275): the pVAB/pBAV
 * magic, VabHdr ps@0x12 ts@0x14 vs@0x16 mvol@0x18 pan@0x19, fsize@
 * 0x0C, and the size-table closure sum(size[1..vs])*8 == fsize - (0xA20
 * + ps*0x200) — the ripper's own validity gate. parse_into takes
 * ownership of raw on success (frees on failure); vab_bank_parse (the
 * W118 ambient-bank wrapper) copies the fields into the globals. */
/* ---- the bank descriptor (the parse's own struct form) ---- */
typedef struct {
    unsigned char *raw;    /* owned on success */
    int size;
    int ps, ts, vs, mvol, pan, fsize;
} Sh1VabBankDb;

/* vab_bank_parse's own core: validate + fill, taking ownership of raw on
 * success (freeing it on failure). The vab_bank_parse wrapper below
 * keeps the W118 ambient globals untouched. */
static int vab_bank_parse_into(unsigned char *raw, int n, Sh1VabBankDb *b) {
    if (n < 0x20) { free(raw); return 0; }
    if (memcmp(raw, "pVAB", 4) != 0 && memcmp(raw, "pBAV", 4) != 0) {
        free(raw); return 0;
    }
    int fsize = raw[0x0C] | (raw[0x0D] << 8) | (raw[0x0E] << 16) |
                ((int)raw[0x0F] << 24);
    int ps = raw[0x12] | (raw[0x13] << 8);
    int ts = raw[0x14] | (raw[0x15] << 8);
    int vs = raw[0x16] | (raw[0x17] << 8);
    int mvol = raw[0x18];
    int pan = raw[0x19];
    int vh = 0xA20 + ps * 0x200;              /* smf_snd.c:558 */
    if (fsize <= 0 || fsize > n || vs < 1 || vs > 255 || ps < 0 ||
        ps > 127 || vh > n) { free(raw); return 0; }
    const unsigned char *sz = raw + 0x820 + ps * 0x200;
    long long body = 0;
    for (int i = 1; i <= vs; i++)
        body += (long long)(sz[i * 2] | (sz[i * 2 + 1] << 8)) * 8;
    if (body != (long long)fsize - vh) { free(raw); return 0; }
    b->raw = raw; b->size = n;
    b->ps = ps; b->ts = ts; b->vs = vs;
    b->mvol = mvol; b->pan = pan; b->fsize = fsize;
    return 1;
}

/* the ambient-bank wrapper (the W118 globals) */
static int vab_bank_parse(unsigned char *raw, int n) {
    Sh1VabBankDb b;
    if (!vab_bank_parse_into(raw, n, &b)) return 0;
    g_vabRaw = b.raw;
    g_vabRawSize = b.size;
    g_vabPs = b.ps; g_vabTs = b.ts; g_vabVs = b.vs;
    g_vabMvol = b.mvol; g_vabFsize = b.fsize;
    return 1;
}

/* W118: load the room's SFX bank — the GLB's OWN embedded vabBytes
 * first (the GLB-alone law, the anmRaw precedent: the embed IS the
 * payload of record), the staged disk file as the FALLBACK (input/SND,
 * input/, the booted GLB's dir — the sh1_anm.c:1852 candidate law;
 * never a requirement: absent everywhere = a note, the room still
 * plays its bed through the pre-decoded WAV payloads). */
static void vab_payload_load(const JValue *aud) {
    vab_payload_free();
    const JValue *vab = jget(aud, "vab");
    if (vab) {
        const char *b64 = jstr(vab, "vabBytes", "");
        if (b64 && b64[0]) {
            int need = (int)(strlen(b64) * 3 / 4) + 4;
            unsigned char *raw = (unsigned char *)malloc((size_t)need);
            if (raw) {
                int nb = sh_b64_decode(b64, raw, need);
                if (nb > 0 && vab_bank_parse(raw, nb)) {
                    g_vabFromGlb = 1;
                    return;     /* the embed wins — no disk probe at all */
                }
                free(raw);
                LOG_ERR("sh1_audio: vab.vabBytes invalid (magic/"
                                "header/closure) — the bank not retained\n");
            }
        }
    }
    /* the disk fallback (only when the GLB carried no payload) */
    if (!g_vabName[0]) return;
    char name[32];
    snprintf(name, sizeof(name), "%s", g_vabName);
    if (!strchr(name, '.')) strncat(name, ".VAB", sizeof(name) - strlen(name) - 1);
    const char *dir0 = sh1_main_glb_dir();
    const char *cands[3] = { "input/SND", "input", dir0 };
    for (int pc = 0; pc < 3 && !g_vabRaw; pc++) {
        if (!cands[pc] || !cands[pc][0]) continue;
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", cands[pc], name);
        long len = 0;
        unsigned char *buf = read_whole_file(path, &len);
        if (!buf) continue;
        /* the engine's own file-size law: the bank is the first fsize
         * bytes (g_AudioData[task-160].fileSize — the disc image pads
         * past it); vab_bank_parse validates the closure either way */
        int fsz = (int)len;
        int hdr_fsz = buf[0x0C] | (buf[0x0D] << 8) | (buf[0x0E] << 16) |
                      ((int)buf[0x0F] << 24);
        if (hdr_fsz > 0 && hdr_fsz <= fsz) fsz = hdr_fsz;
        unsigned char *raw = (unsigned char *)malloc((size_t)fsz);
        if (raw) {
            memcpy(raw, buf, (size_t)fsz);
            if (!vab_bank_parse(raw, fsz)) raw = NULL;   /* freed inside */
        }
        free(buf);
        if (g_vabRaw) LOG_INFO("[audio] vab %s: the bank from the DISK "
                             "fallback %s (the GLB carried no vabBytes — "
                             "the anmRaw candidate law)\n", g_vabName, path);
    }
}

/* W118: the FOGPOC_VABDUMP harness (the FOGPOC_BGMDUMP precedent,
 * sh1_bgm.c): print the retained bank's own law + the first VAG's
 * address proof — the payload-recognition evidence. */
static void vab_payload_dump(void) {
    const char *e = getenv("FOGPOC_VABDUMP");
    if (!e || !e[0]) return;
    if (!g_vabRaw) {
        printf("[vab] dump: no bank retained (%s) — the GLB carried no "
               "vabBytes and no disk file was staged\n",
               g_vabName[0] ? g_vabName : "-");
        return;
    }
    int vh = 0xA20 + g_vabPs * 0x200;
    const unsigned char *sz = g_vabRaw + 0x820 + g_vabPs * 0x200;
    /* W122: VAG 1's address accumulates from entry 0 — smf_snd.c:1430-
     * 1433 sums size[0..vag-1] before the *8 (smf_snd.c:1439), so VAG 1
     * sits at size[0]*8 (0 on every bank in input/SND: entry 0 is the
     * dummy the closure law starts at 1); size[1] is VAG 1's own SIZE
     * (== VAG 2's address term), NOT VAG 1's address — the old print
     * showed size[1]*8 as "VAG1 @" (A2.VAB: 18528 = VAG 2's offset). */
    int vag0 = sz[0] | (sz[1] << 8);        /* size[0] — the VAG 1 address term */
    int vag1 = sz[2] | (sz[3] << 8);        /* size[1] — VAG 1's own size */
    long long off0 = (long long)vag0 * 8;    /* VAG 1 address (from vh) */
    printf("[vab] dump: %s %d B (%s) ps=%d ts=%d vs=%d mvol=%d fsize=%d "
           "vh=0x%X closure=OK size[0]=%d size[1]=%d (VAG1 @ vh+%lld) — "
           "the %s law (magic %c%c%c%c)\n",
           g_vabName, g_vabRawSize, g_vabFromGlb ? "GLB embed" : "disk",
           g_vabPs, g_vabTs, g_vabVs, g_vabMvol, g_vabFsize, vh, vag0,
           vag1, off0, "sum(size[1..vs])*8 == fsize - vh (smf_snd.c:1428-33)",
           g_vabRaw[0], g_vabRaw[1], g_vabRaw[2], g_vabRaw[3]);
}

/* W118: the SFX-bank accessors — the retained raw .VAB for the SFX path
 * (a player resolves any sfxId inside it: sfxId-1280 -> g_Vab_InfoTable
 * -> the program/tone; the decode is the same DuckStation law the wav
 * was made with). NULL/0 when the room carries no bank. */
const unsigned char *sh1_audio_vab_bytes(int *sizeOut) {
    if (sizeOut) *sizeOut = g_vabRaw ? g_vabRawSize : 0;
    return g_vabRaw;
}
int sh1_audio_vab_from_glb(void) { return g_vabFromGlb; }

/* ==================================================================== */
/* W183-AUD1: the per-room AMBIENT PROGRAM EMBED (audio.ambient, schema */
/* w183-ambient-1) — the room's OWN ambienceIdx VAB as the structured   */
/* near-PS1 form: the program table (ProgAtr + the VagAtr tone rows) +  */
/* the per-VAG raw sample rows. The parse here is the RECOGNITION        */
/* proof (the same discipline as the W118 vabBytes load): the counts    */
/* ride the status tail, the CLOSURE law verifies the rows against the  */
/* retained bank's own body (sum(vags.size) == fsize - vh,              */
/* smf_snd.c:1428-33), and the FIRST VAG row byte-verifies against the */
/* retained bank through the address law (vh + sum(size[0..vag))*8 —   */
/* the engine's own, smf_io.c:1057-1062). Not gated on the block: a     */
/* pre-W183 GLB parses unchanged (the graceful-no-op law; the counts   */
/* just stay 0). The tone rows carry the SAME VagAtr fields the bed     */
/* voices do, so the SFX dispatch below resolves any of the map's       */
/* sfxIds against the embed without re-walking the bank.                */
/* ==================================================================== */
static int g_ambProgs;         /* the programs[] rows parsed           */
static int g_ambVags;          /* the vags[] rows parsed               */
static int g_ambClosure;       /* the closure law verified vs the bank */
static int g_ambSpot;          /* the first-VAG byte-verification       */

static void ambient_embed_reset(void) {
    g_ambProgs = g_ambVags = 0;
    g_ambClosure = 0;
    g_ambSpot = 0;
}

static void ambient_embed_parse(const JValue *aud) {
    ambient_embed_reset();
    const JValue *amb = jget(aud, "ambient");
    if (!amb || amb->type != JV_OBJ) return;   /* pre-W183: a no-op */
    const JValue *progs = jarr(amb, "programs");
    const JValue *vags = jarr(amb, "vags");
    g_ambProgs = jcount(progs);
    int n = jcount(vags);
    if (n <= 0) {
        LOG_WARN("[audio] ambient: the embed carries no sample rows "
                 "(programs %d, vags 0 — a missing-bank emission; see "
                 "the block's note)\n", g_ambProgs);
        return;
    }
    g_ambVags = n;
    /* the closure + the address-law spot check run only against the
     * RETAINED bank (the W118 vabBytes load above — the GLB-alone law);
     * a room whose bank came from the disk fallback skips both (the
     * embed's rows are still the ripper's own, the counts still ride) */
    if (!g_vabRaw) return;
    long long sum = 0;
    const JValue *v0 = NULL;
    for (int i = 0; i < n; i++) {
        const JValue *v = jat(vags, i);
        if (!v) continue;
        sum += (long long)jint(v, "size", 0);
        if (!v0) v0 = v;
    }
    int vh = 0xA20 + g_vabPs * 0x200;
    g_ambClosure = (sum == (long long)g_vabFsize - vh);
    if (!g_ambClosure)
        LOG_WARN("[audio] ambient: closure law FAILED (sum %lld != fsize "
                 "%d - vh %d) — the embed disagrees with the retained "
                 "bank\n", sum, g_vabFsize, vh);
    /* the first row's BYTES vs the retained bank (the address law) */
    if (v0) {
        int vag = jint(v0, "vag", 0);
        int size = jint(v0, "size", 0);
        const char *b64 = jstr(v0, "bytes", "");
        if (vag >= 1 && vag <= 255 && size > 0 && b64 && b64[0]) {
            const unsigned char *sz = g_vabRaw + 0x820 + g_vabPs * 0x200;
            long long addr = vh;
            for (int k = 0; k < vag; k++)
                addr += (long long)(sz[k * 2] | (sz[k * 2 + 1] << 8)) * 8;
            int nNeed = (int)(strlen(b64) * 3 / 4) + 4;
            unsigned char *raw = (unsigned char *)malloc((size_t)nNeed);
            if (raw) {
                int nb = sh_b64_decode(b64, raw, nNeed);
                g_ambSpot = (nb == size && nb > 0 &&
                             addr + size <= g_vabRawSize &&
                             memcmp(raw, g_vabRaw + addr, (size_t)nb) == 0);
                free(raw);
                if (!g_ambSpot)
                    LOG_WARN("[audio] ambient: the first VAG row (vag %d, "
                             "%d B) does not byte-match the retained bank "
                             "at vh+%lld — a hostile/stale embed\n",
                             vag, size, addr - vh);
            }
        }
    }
    LOG_DBG("[audio] ambient: %d program(s), %d vags, closure %s, spot %s "
             "(the w183-ambient-1 embed — programs/toneRows/vags; the SFX "
             "dispatch resolves sfxIds against the retained bank)\n",
             g_ambProgs, g_ambVags, g_ambClosure ? "OK" : "FAIL",
             g_ambSpot ? "OK" : "n/a");
}


/* the dynamic SDL audio device (the run_window_sdl contract)          */
static void *g_sdlso = NULL;
static unsigned int g_audiodev = 0;
static int g_audioRate = 44100;
static const char *g_backend = "none";   /* W104: sdl2 | waveOut | none */

/* dlopen/dlsym (the sh1_platform sys_dlopen wrapper is declared in
 * fog_poc.c's include list; the wallpaper JNI build provides its own)  */
#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>   /* W104-A: the waveOut structs (winmm types)    */
#define SYS_DLOPEN(n) (void *)LoadLibraryA(n)
#define SYS_DLSYM(h, n) (void *)GetProcAddress((HMODULE)(h), n)
#else
#include <dlfcn.h>
#include <dirent.h>    /* W114 (TASK-1): the chara-GLB corpus scan    */
#define SYS_DLOPEN(n) dlopen(n, RTLD_NOW | RTLD_LOCAL)
#define SYS_DLSYM(h, n) dlsym((h), (n))
#endif

/* W115: the booted-GLB dir accessor (sh1_main.c — the auto-actor's own
 * third search dir): the audio corpus scan probes the chara GLBs BESIDE
 * the booted room GLB when the CWD has no glbs_chara/ (the Android twin's
 * flat assets staging; the desktop zip layout is unaffected). */
const char *sh1_main_glb_dir(void);

/* ------------------------------------------------------------------ */
/* the WAV payload parse (RIFF PCM16 mono + the smpl loop chunk)       */
/* ------------------------------------------------------------------ */
static int wav_parse(const unsigned char *d, int n, Sh1AudioVoice *v) {
    if (n < 44 || d[0] != 'R' || d[1] != 'I' || d[2] != 'F' || d[3] != 'F')
        return 0;
    int fmtRate = 0, bits = 0, ch = 0;
    const unsigned char *data = NULL;
    int dataLen = 0;
    int off = 12;
    while (off + 8 <= n) {
        unsigned cid = d[off] | (d[off + 1] << 8) | (d[off + 2] << 16) |
                      ((unsigned)d[off + 3] << 24);
        int sz = (int)(d[off + 4] | (d[off + 5] << 8) |
                       (d[off + 6] << 16) | ((unsigned)d[off + 7] << 24));
        const unsigned char *body = d + off + 8;
        if (cid == 0x20746D66 && sz >= 16) {           /* "fmt " */
            ch = body[2] | (body[3] << 8);
            fmtRate = (int)(body[4] | (body[5] << 8) | (body[6] << 16) |
                            ((unsigned)body[7] << 24));
            bits = body[14] | (body[15] << 8);
        } else if (cid == 0x61746164) {                 /* "data" */
            data = body;
            dataLen = sz;
        } else if (cid == 0x6C706D73 && sz >= 60) {     /* "smpl" */
            /* the loop record: [0]=id [1]=type(0=forward) [2]=start
             * [3]=end (exclusive) — the second u32 quad at +36.
             * W187-B F12 (W188 reimplemented at the right offset): the
             * record exists ONLY when numSampleLoops (the u32 at +28
             * — the 8th header word, after the 7-u32 fixed header; the
             * ripper's own emission ipd2gltf.py:3419-3421 writes it
             * there, samplerData at +32, then the 24-byte record at
             * +36) is >= 1 — a loopless smpl chunk (the ripper never
             * emits one; a foreign/hostile wav can) has no record at
             * +44..+51, and the old unconditional read picked up
             * samplerData + padding as a bogus loop (the malformed-
             * loop guard below does not necessarily catch it). The
             * guard reads the count first, at its true +28 slot. */
            unsigned nLoops = (unsigned)(body[28] | (body[29] << 8) |
                                         (body[30] << 16) |
                                         ((unsigned)body[31] << 24));
            if (nLoops >= 1) {
                v->loopStart = (int)(body[44] | (body[45] << 8) |
                                     (body[46] << 16) |
                                     ((unsigned)body[47] << 24));
                v->loopEnd = (int)(body[48] | (body[49] << 8) |
                                   (body[50] << 16) |
                                   ((unsigned)body[51] << 24));
                v->looping = 1;
            }
        }
        off += 8 + sz + (sz & 1);
    }
    if (!data || !fmtRate || bits != 16 || ch != 1 || dataLen <= 0)
        return 0;
    int frames = dataLen / 2;
    if (frames <= 0) return 0;
    v->pcm = (short *)malloc((size_t)frames * sizeof(short));
    if (!v->pcm) return 0;
    memcpy(v->pcm, data, (size_t)frames * 2);
    v->frames = frames;
    v->rate = fmtRate;
    if (v->looping && (v->loopStart < 0 || v->loopEnd > frames ||
                       v->loopStart >= v->loopEnd))
        v->looping = 0;              /* malformed loop: one-shot */
    return 1;
}

/* ------------------------------------------------------------------ */
/* the parse — from the parsed GLB JSON tree                           */
/* ------------------------------------------------------------------ */
static const JValue *sh1_audio_node(const JValue *json) {
    const JValue *scenes = jarr(json, "scenes");
    const JValue *sceneDef = jat(scenes, jint(json, "scene", 0));
    if (!sceneDef) return NULL;
    const JValue *ex = jget(sceneDef, "extras");
    if (!ex) return NULL;
    const JValue *sh = jget(ex, "SH1X");
    if (!sh || sh->type != JV_OBJ) return NULL;
    return jget(sh, "audio");
}

/* ------------------------------------------------------------------
 * W99-G (the KDT BGM): the sequencer lives in sh1_bgm.c (included
 * AFTER this file in the unity TU) — these forward declarations let
 * the parse + the mix ride THIS file's call sites.
 * W105: tick/playing/beep joined the set (the dump drives the BGM
 * clock; --audio-test arms the beep through the same mix).        */
int  sh1_bgm_parse(const JValue *aud);
void sh1_bgm_free(void);
void sh1_bgm_start(void);
void sh1_bgm_stop(void);
void sh1_bgm_mix(int *acc, int nOut);   /* W110: the wide accumulator */
void sh1_bgm_tick(double dt);
int  sh1_bgm_playing(void);
/* W135-A6: the crossfade / new-song surface (sh1_bgm.c — the pending
 * song + the two Bgm_* laws) */
int  sh1_bgm_pending_parse(const JValue *aud);
int  sh1_bgm_pending_is(const char *track);
void sh1_bgm_pending_select(const char *track);
void sh1_bgm_crossfade_begin(void);
void sh1_bgm_new_song_now(void);
/* W135-A7: the SD_Call(23) fade-to-silence law (sh1_bgm.c) */
void sh1_bgm_fade_to_silence(void);
/* W153-A: the task map's own BGM rows (the sh1_audio_sd_call dispatch —
 * the verbatim map, sd_call.c:105-149/194-262): task 18 (the Sd_BgmStop-
 * TaskAdd pool ramp), task 22 (bgmFadeSpeed = 1 — the 0.75/s master
 * ramp), and the [768,1279] channel-set family (Sd_SetupBgmMidiChannels
 * -> the pool task 7's song-start step). See sh1_bgm.c's W153-A block. */
void sh1_bgm_stop_task_add(void);
int  sh1_dms_sem_bgm_stop_rows(const char *base);   /* W234: the walk's
                                 * own END stop-row census (sh1_dms.c —
                                 * the persist-family verdict key) */
void sh1_bgm_fade_to_silence_speed1(void);
void sh1_bgm_setup_midi_channels(int task);
/* W149: the XA voice-line duck — sd_call.c:861-866 (the line started, the
 * BGM master target 24/40) / :1128-1133 (the XA stop cleanup, back to
 * 40/40). Guarded inside sh1_bgm.c by the engine's own bgmFadeSpeed. */
void sh1_bgm_xa_duck(int on);
const char *sh1_bgm_track(void);
void sh1_audio_beep_start(double seconds);

/* ------------------------------------------------------------------ */
/* ==================================================================== */
/* W106: the shared bed-row parse — the ROOM bed and the CUTSCENE bed   */
/* ride the SAME law (the WAV decode + the voice pool + the row book-   */
/* keeping). W104-F's pool bound + the row volume multiplier (the      */
/* cutscene rows carry a numeric `volume` — the Sd_SfxPlay call's Q8   */
/* vol arg as a fraction; the W95 room rows carry a descriptive       */
/* string, which jnum turns into the 1.0 default — both consumers      */
/* correct).                                                            */
/* ==================================================================== */
/* W118: the RAW vagBytes decode — the DuckStation SPU::Voice::          */
/* DecodeBlock port (the bgm_adpcm_block twin, sh1_bgm.c:520-575; the   */
/* ripper's own _vadpcm_decode_block, ipd2gltf.py:3194+) + the SPU  */
/* loop-point scan (the _VabBank.decode_vag law, ipd2gltf.py:3301+)     */
/* 3187: flag 0x04 = loop start, 0x01 = loop end (jump after this      */
/* block), 0x02 = the sustain-loop end). The RAW payload's own player  */
/* path: a voice whose wav is absent still plays from the byte-exact   */
/* game data — the "closest to the original" law's playback proof.    */
/* ==================================================================== */
static void vag_adpcm_block(const unsigned char *blk, int *s1p, int *s2p,
                            short *out28) {
    int shift = blk[0] & 0x0F;
    int fidx = (blk[0] >> 4) & 0x07;
    if (shift > 12) shift = 9;   /* spu.h:191-197 */
    if (fidx > 4) fidx = 4;      /* spu.h:191-197 */
    static const int fp[5] = {0, 60, 115, 98, 122};
    static const int fn[5] = {0, 0, -52, -55, -60};
    int s1 = *s1p, s2 = *s2p;
    for (int i = 0; i < 14; i++) {
        unsigned char b = blk[2 + i];
        for (int lo = 0; lo < 2; lo++) {   /* the LOW nibble first */
            int nib = lo ? (b >> 4) : (b & 0x0F);
            int sample = (nib < 8 ? (nib << 12) : (nib << 12) - 0x10000) >> shift;
            unsigned u = (unsigned)(sample + ((s1 * fp[fidx]) >> 6) +
                                    ((s2 * fn[fidx]) >> 6));
            int s32 = (u & 0x80000000u)
                    ? (int)(u - 0x80000000u) - 2147483647 - 1
                    : (int)u;
            if (s32 < -32768) s32 = -32768;
            else if (s32 > 32767) s32 = 32767;
            out28[i * 2 + lo] = (short)s32;
            s2 = s1;
            s1 = s32;
        }
    }
    *s1p = s1;
    *s2p = s2;
}

/* decode a RAW 4-bit SPU-ADPCM VAG block stream into v->pcm + the SPU
 * loop points (rate/frames from the stream; the caller applies the
 * voice's own sampleRate/pitch). Returns 1 on success. */
static int vag_bytes_decode(const unsigned char *raw, int nb,
                            Sh1AudioVoice *v) {
    if (nb <= 0 || (nb & 15)) return 0;    /* 16 B/block, whole blocks */
    int nBlocks = nb / 16;
    int frames = nBlocks * 28;
    short *pcm = (short *)malloc((size_t)frames * sizeof(short));
    if (!pcm) return 0;
    int s1 = 0, s2 = 0, ls = -1, le = -1, leFlags = 0;
    for (int bi = 0; bi < nBlocks; bi++) {
        const unsigned char *blk = raw + bi * 16;
        unsigned f = blk[1];
        if (f & 0x04) ls = bi;      /* loop start: the repeat address */
        if (f & 0x01) { le = bi; leFlags = (int)f; }
        vag_adpcm_block(blk, &s1, &s2, pcm + bi * 28);
    }
    v->pcm = pcm;
    v->frames = frames;
    v->rate = 44100;                 /* the caller re-pins the emitted rate */
    v->loopStart = ls >= 0 ? 28 * ls : -1;
    v->loopEnd = le >= 0 ? 28 * (le + 1) : -1;
    v->looping = (leFlags & 0x02) ? 1 : 0;
    /* the malformed-loop guard (the wav_parse one-shot law, sh1_audio.c:970-972) */
    if (v->looping && (v->loopStart < 0 || v->loopEnd > frames ||
                       v->loopStart >= v->loopEnd))
        v->looping = 0;
    return 1;
}

/* ==================================================================== */
static int bed_rows_parse(const JValue *bed) {
    int nBed = jcount(bed);
    if (nBed > SH1_AUDIO_MAX_BED) {
        /* W187-B F11: the engine's SdVoKeyOn has no row limit (every
         * bootPlay row fires) — the pool cap is the port's own bound;
         * the drop is now noted loudly (the W104-F voice-pool class)
         * instead of silently truncating */
        LOG_WARN("sh1_audio: %d bed rows — the pool cap keeps the first "
                 "%d (the W104-F class)\n", nBed, SH1_AUDIO_MAX_BED);
        nBed = SH1_AUDIO_MAX_BED;
    }
    for (int i = 0; i < nBed; i++) {
        const JValue *row = jat(bed, i);
        if (!row || row->type != JV_OBJ) continue;
        Sh1AudioBedRow *r = &g_bed[g_bedCount];
        memset(r, 0, sizeof(*r));
        snprintf(r->sfx, sizeof(r->sfx), "%s", jstr(row, "sfx", ""));
        r->sfxId = jint(row, "sfxId", 0);
        r->bootPlay = jintb(row, "bootPlay", 0);
        r->weatherDependent = jintb(row, "weatherDependent", 0);
        /* W134-A9: the row's loop verdict for the runtime SFX dispatch —
         * loop:true with no ONE-SHOT classification is the LOOPED form
         * (the driver's Sd_SfxStop stops it later); everything else is
         * the one-shot family (the W110-B verdict, see bed_rows_parse's
         * own one-shot law below) */
        {
            const char *cls0 = jstr(row, "classification", "");
            int rowLoop0 = jint(row, "loop", -1);
            r->loopVerdict = (rowLoop0 == 1 && !strstr(cls0, "ONE-SHOT")) ? 1 : 0;
        }
        const JValue *vs = jarr(row, "voices");
        int nv = jcount(vs);
        int poolWarned = 0;
        for (int k = 0; k < nv && k < SH1_AUDIO_MAX_VOICES; k++) {
            /* W104-F: the TOTAL pool bound (was: no bound — over-read)  */
            if (g_voiceCount >= SH1_AUDIO_VOICE_POOL) {
                if (!poolWarned) {
                    LOG_ERR("sh1_audio: voice pool full (%d) - "
                            "extra bed voices dropped\n",
                            SH1_AUDIO_VOICE_POOL);
                    poolWarned = 1;
                }
                break;
            }
            const JValue *vj = jat(vs, k);
            if (!vj || vj->type != JV_OBJ) continue;
            const char *b64 = jstr(vj, "wav", "");
            /* W118: the RAW payload's own path — a voice whose wav is
             * absent (or a raw-only emission) still plays from its
             * byte-exact vagBytes (the DuckStation decode above, the
             * same law the ripper's wav was made with). The wav stays
             * the primary payload when present. */
            const char *vb64 = jstr(vj, "vagBytes", "");
            if ((!b64 || !b64[0]) && (!vb64 || !vb64[0])) continue;
            const char *use64 = (b64 && b64[0]) ? b64 : vb64;
            int need = (int)(strlen(use64) * 3 / 4) + 4;
            unsigned char *raw = (unsigned char *)malloc((size_t)need);
            if (!raw) continue;
            int nb = sh_b64_decode(use64, raw, need);
            Sh1AudioVoice *v = &g_voices[g_voiceCount];
            memset(v, 0, sizeof(*v));
            v->gain = (float)jnum(vj, "gain", 1.0);
            int ok = 0;
            if (use64 == b64)
                ok = (nb > 0 && wav_parse(raw, nb, v));
            else
                ok = (nb > 0 && vag_bytes_decode(raw, nb, v));
            if (ok) {
                /* the vagBytes path re-pins the emitted sample rate
                 * (the ripper's rateLaw 44100*pitch/0x1000 — the wav
                 * path carries it in the RIFF fmt chunk itself) */
                if (use64 == vb64) {
                    int sr = jint(vj, "sampleRate", 0);
                    if (sr > 0) v->rate = sr;
                }
                /* W236: the voice's reverb gate — the emitted `mode` is
                 * the VagAtr mode byte of the tone the engine keys this
                 * bed voice on (the same field the SFX dispatch reads
                 * from the bank's VagAtr, smf_snd.c:1520-1527:
                 * VagAtr.mode & (1<<2) -> SpuSetReverbVoice(true,
                 * voice) -> the 0x1F801D98/9A reverb_on bit, spu.c:1765-
                 * 1766). The bed path predates the convolver and never
                 * consumed the bit; it feeds g_revAcc (mix_frame_at)
                 * now. */
                v->reverbOn = (jint(vj, "mode", 0) & 4) ? 1 : 0;
                /* W122: the volumeMin BASE-VOLUME term the emitted gain
                 * omits.  The engine's caller-side volume is built BEFORE
                 * the key-on: sd_call.c:427-428 targetVol = volumeSe(127,
                 * Q7_CLAMPED(1.0f) — sd_call.c:284/:300) +
                 * g_Vab_InfoTable[].volumeMin (the row's own emitted
                 * field, ipd2gltf.py:3473), minus the reduction; the
                 * key-on then passes Sd_SeVolumeGet(targetVol) (sd_call.c
                 * :473-474) = Q7_MULT(targetVol, globalVolumeSe=127) —
                 * sd_call.c:1175-1178, :315 — which enters SdUtKeyOnV's
                 * (l_vol*voll)>>7 (smf_snd.c:1498).  The emitted `gain`
                 * bakes ONLY the tone-side l_vol chain with voll assumed
                 * full-scale 127 (ipd2gltf.py:3404-3407), so the base
                 * term rides here: factor = ((base*127)>>7)/127.  The
                 * payload carries the reduction (`volume`) and the base
                 * (`volumeMin`) as SEPARATE factors — the split reproduces
                 * the engine's ((127+vmin) - reduction, then *127>>7) to
                 * <=1 LSB (OPEN's Sfx_Unk1361 vmin -20 vol 144: engine
                 * voll 46, the split 106*0.435294 = 46.14).  Absent/zero
                 * volumeMin (jint default 0) takes base 127 — factor
                 * 126/127 (the engine's OWN voll for a full row is
                 * Sd_SeVolumeGet(127) = 126; the emitted gain had assumed
                 * 127, so even these rows trim 0.8% toward the engine);
                 * a hostile vmin outside the q0_7 s8 field domain
                 * (sd_call.h:258) clamps to it, and base < 0 clamps to
                 * the engine's own >= 0 output law (sd_call.c:446-453).  */
                {
                    int vmin = jint(row, "volumeMin", 0);
                    if (vmin < -128) vmin = -128;
                    if (vmin > 127) vmin = 127;
                    int base = 127 + vmin;
                    if (base < 0) base = 0;
                    v->gain *= (float)(((base * 127) >> 7) / 127.0);
                }
                /* W106: the row's own volume multiplier — the RESOLVED
                 * fraction the ripper emits (gen_cutscene_audio.py:205-
                 * 215): the direct Sd_SfxPlay family carries the
                 * COMPLEMENT 1-volQ8/255 (sd_call.c:432-433's
                 * targetVol -= (targetVol*vol)/255 applied at emit time),
                 * the flags family the plain volQ8/255 (sfx.c:202's
                 * ~adjVol double complement) — either way `volume` is
                 * already the linear fraction applied here, NOT the raw
                 * Q8 arg (applying the raw arg would invert the law). */
                v->gain *= (float)jnum(row, "volume", 1.0);
                /* W110: the SPU pitch register — the emitted Note2Pitch
                 * value (ipd2gltf.py:3531); a legacy/hostile block
                 * without one derives it from the WAV rate (the
                 * rateLaw's own inverse, 44100*pitch/0x1000) and the
                 * hardware cap applies (swanstation spu.cpp:1400:
                 * step = std::min(step, 0x3FFF) — the SPU never plays
                 * faster than just under 44100)                              */
                int pitch = jint(vj, "pitch", 0);
                if (pitch <= 0)
                    pitch = (int)(((long long)v->rate * 0x1000LL + 22050)
                                   / 44100);
                if (pitch < 0) pitch = 0;
                if (pitch > 0x3FFF) pitch = 0x3FFF;
                v->pitch = (unsigned)pitch;
                /* W111: the tone's ADSR register pair — the GLB voice's
                 * "adsr": [adsr1, adsr2] (the ipd2gltf.py:3531 emission —
                 * the VagAtr adsr1/adsr2 u16 fields, VH +0x820+i*32+16,
                 * libsnd.h:131-132). The element reads are the array
                 * value-node law (sh1_bgm.c:1610/:1622's el->type == JV_NUM
                 * pattern); a hostile/non-numeric element or an absent
                 * field leaves the flat W110 law (the exact current
                 * behavior — the reject-not-crash contract).           */
                {
                    const JValue *aj = jarr(vj, "adsr");
                    if (jcount(aj) >= 2) {
                        const JValue *e0 = jat(aj, 0);
                        const JValue *e1 = jat(aj, 1);
                        unsigned a1 = 0, a2 = 0;
                        int ok2 = e0 && e0->type == JV_NUM;
                        int ok3 = e1 && e1->type == JV_NUM;
                        if (ok2 && !(e0->num > -65536.0 &&
                                     e0->num < 65536.0)) ok2 = 0;
                        if (ok3 && !(e1->num > -65536.0 &&
                                     e1->num < 65536.0)) ok3 = 0;
                        if (ok2) a1 = (unsigned)(int)e0->num;
                        if (ok3) a2 = (unsigned)(int)e1->num;
                        if (ok2 && ok3)
                            sh1_adsr_set_regs(&v->adsr, a1, a2);
                    }
                }
                /* W110-B: the ONE-SHOT law — the row's own verdict (the
                 * table's loop:false + the CUTSCENE-ONE-SHOT class, the
                 * W106 decomp-derived stop evidence) OVERRIDES the VAG's
                 * smpl sustain tail. The engine's own SFX VAGs carry the
                 * standard 28-frame tail loop; on the real SPU the tone's
                 * ADSR envelope (the VAB ADSR1/2, e.g. the door tones'
                 * [33023,57323]) decays the looping tail to silence —
                 * the driver never sends a key-off for these one-shots.
                 * The player had NO envelope: the tail looped at CONSTANT
                 * gain FOREVER (a 2.5 ms buzz wall at ~84% FS measured on
                 * NURSE2's door rows — sustained rms 27456 for 100+ s,
                 * drowning the whole cutscene). The full ADSR envelope is
                 * a REMAIN; the one-shot verdict is the corpus' own
                 * decomp-derived classification.                              */
                {
                    const char *cls = jstr(row, "classification", "");
                    int rowLoop = jint(row, "loop", -1);
                    if (rowLoop == 0 || strstr(cls, "ONE-SHOT"))
                        v->looping = 0;
                }
                r->voiceIdx[r->voiceCount++] = g_voiceCount;
                g_voiceCount++;
            } else {
                free(v->pcm);
                v->pcm = NULL;
            }
            free(raw);
        }
        g_bedCount++;
    }
    return g_voiceCount;
}

/* ==================================================================== */
/* W111: the ADSR self-check — the FOGPOC_ADSRDUMP harness (the
 * FOGPOC_BGMDUMP precedent, sh1_bgm.c's bgm_selfcheck). Runs at the
 * room-audio parse when FOGPOC_ADSRDUMP is set: walks the FULL envelope
 * law on a PRIVATE copy of each parsed bed voice's pair (the live voice
 * state stays pristine for the dump/mix), one tick per output frame
 * (the SPU cadence), with a key-off at 3 s so the Release-to-zero law
 * is exercised too. The checkpoint lines carry (frame, level, phase)
 * for the Python gate's independent swanstation port to compare
 * against. FOGPOC_ADSR_PROBE="0xHHHH,0xHHHH;..." walks ADDITIONAL real
 * register pairs (the gate passes VAB pairs that exercise law forms the
 * room's own bed does not carry — the linear modes, a real sustain
 * level) — the probe surface is the envelope LAW, never new game data.
 * ==================================================================== */
#define SH1_ADSR_WALK_S   8.0    /* the walk length (covers the release)  */
#define SH1_ADSR_KEYOFF_S 3.0    /* the key-off time                     */
static void adsr_selfcheck_walk(Sh1Adsr a, const char *tag) {
    const int nFrames = (int)(44100 * SH1_ADSR_WALK_S);
    const int keyOffAt = (int)(44100 * SH1_ADSR_KEYOFF_S);
    printf("[adsr] walk: %d frames @ 44100 (%.1f s); key-off at %d\n",
           nFrames, SH1_ADSR_WALK_S, keyOffAt);
    sh1_adsr_key_on(&a);
    int attack_done = -1, decay_done = -1, sustain_lvl = -1;
    int release_zero = -1;
    for (int f = 0; f < nFrames; f++) {
        if (f == keyOffAt) {
            sh1_adsr_key_off(&a);
            printf("[adsr] keyoff f=%d level=%d phase=%d\n", f, a.level,
                   a.phase);
        }
        if ((f < 600 || (f % 441) == 0))
            printf("[adsr] env f=%d lvl=%d ph=%d\n", f, a.level, a.phase);
        if (attack_done < 0 && a.phase != SH1_ADSR_ATTACK)
            attack_done = f;          /* the first frame past the attack */
        if (decay_done < 0 && a.phase == SH1_ADSR_SUSTAIN) {
            decay_done = f;           /* the sustain entry               */
            sustain_lvl = a.level;    /* the plateau value at the entry  */
        }
        if (release_zero < 0 && f >= keyOffAt && a.phase == SH1_ADSR_OFF)
            release_zero = f;         /* the release reached zero        */
        if (a.phase != SH1_ADSR_OFF)
            sh1_adsr_frame(&a);       /* TickADSR (spu.cpp:1395-1396)    */
    }
    printf("[adsr] done: %s attack_done=%d decay_done=%d sustain_lvl=%d "
           "release_zero=%d end_phase=%d\n",
           tag, attack_done, decay_done, sustain_lvl, release_zero, a.phase);
}

static void adsr_selfcheck(void) {
    const char *e = getenv("FOGPOC_ADSRDUMP");
    if (!e || !e[0]) return;
    int probed = 0;
    for (int i = 0; i < g_voiceCount && i < 32; i++) {
        const Sh1AudioVoice *v = &g_voices[i];
        if (!v->adsr.on) continue;
        char tag[48];
        snprintf(tag, sizeof tag, "voice%d", i);
        printf("[adsr] probe: bed voice %d adsr1=0x%X adsr2=0x%X "
               "pitch=0x%X frames=%d\n",
               i, v->adsr.adsr1, v->adsr.adsr2, v->pitch, v->frames);
        adsr_selfcheck_walk(v->adsr, tag);
        probed++;
        if (probed >= 4) break;      /* the harness cap (the gate's two) */
    }
    if (!probed)
        printf("[adsr] probe: no ADSR voices in the bed (the flat law)\n");
    /* the law-variant probes — REAL VAB register pairs the gate passes */
    const char *pv = getenv("FOGPOC_ADSR_PROBE");
    if (pv && pv[0]) {
        char buf[128];
        snprintf(buf, sizeof buf, "%s", pv);
        char *cur = buf;
        while (*cur && probed < 12) {
            char *end = NULL;
            unsigned long a1 = strtoul(cur, &end, 16);
            if (end == cur) break;
            cur = end;
            while (*cur == ' ' || *cur == ',') cur++;
            unsigned long a2 = strtoul(cur, &end, 16);
            if (end == cur) break;
            cur = end;
            while (*cur == ';' || *cur == ' ') cur++;
            if ((a1 | a2) == 0) continue;   /* the rr_off flat form  */
            Sh1Adsr a;
            memset(&a, 0, sizeof a);
            sh1_adsr_set_regs(&a, (unsigned)(a1 & 0xFFFF),
                              (unsigned)(a2 & 0xFFFF));
            printf("[adsr] probe: pair adsr1=0x%X adsr2=0x%X "
                   "(FOGPOC_ADSR_PROBE)\n", a.adsr1, a.adsr2);
            adsr_selfcheck_walk(a, "probe");
            probed++;
        }
    }
}


/* ==================================================================== */
/* W134-A9: THE SFX RUNTIME DISPATCH — the SdVoKeyOn law (the ~420-id   */
/* family the PoC retained the VAB banks for but never played: doors,   */
/* footsteps, weapons, one-shots, the cutscene sfxCalls — the owner's   */
/* "sound effects are not here").                                       */
/*                                                                      */
/* THE ENGINE LAW (silent-hill-decomp, every line cited at its site):    */
/*   SD_Call(task) (sd_call.c:105-149): the task map — case 0 the load/  */
/*   control family, case 5/6 [1280,1791] Sd_SfxPlay(task, Q7(0), Q7(0)),*/
/*   case 7/8 [1792,2303] Sd_SfxStopStep(task - 0x200), case 11/12      */
/*   [2816,3327] Sd_LastSfxStop, case 16..22 the XA family.             */
/*   Sd_SfxPlay (sd_call.c:406-500): audioIdx = sfxId - Sfx_Base;       */
/*   typeIdx = vabProgIdx >> 8; progIdx = vabProgIdx & 0xFF; the volume */
/*   chain targetVol = volumeSe(127) + volumeMin, then                   */
/*   targetVol -= (targetVol*vol)/255 (the vol arg is SUBTRACTED         */
/*   attenuation); the stereo balance takes (L*|balance|)>>7 off the     */
/*   opposite channel (:433-443); the clamps (:446-453); then           */
/*   SdVoKeyOn(vabProgIdx, noteIdx*0x100, Sd_SeVolumeGet(L),            */
/*   Sd_SeVolumeGet(R)) with Sd_SeVolumeGet = Q7_MULT(v, 127)            */
/*   (:1175-1178, the boot globalVolumeSe 127 :315).                    */
/*   SdVoKeyOn (smf_snd.c:1217-1295): prog = vab_pro & 0x7F; vabid =    */
/*   vab_pro >> 8 (the TYPE SLOT the bank was loaded into — 0 base, 1   */
/*   weapon, 2 ambient, 3 music keys, sd_dat.c:4-9); the compacted-c    */
/*   count (programs with tones != 0 before prog, :1240-46); every tone */
/*   of the program whose key range covers the note fires (:1250-1257 — */
/*   the ALL-TONES-IN-RANGE law); W136-T3: the allocation IS the        */
/*   engine's own 24-voice law now — pass 1 the first hardware-off      */
/*   voice, pass 2 the first driver-free voice (the steal), both fail   */
/*   the NO_VALUE drop (see the g_spu24 section above for the full      */
/*   cites) — and the port fires every matching tone exactly as the    */
/*   engine does.                                                       */
/*   SdUtKeyOnV (smf_snd.c:1371-1450): the VAG address law — the size   */
/*   table u16[256] at VH + 0x820 + (ps<<9); vag_offset = sum(size[0..  */
/*   vag)) then *8 (:1428-1441); the ADSR pair written VERBATIM from     */
/*   VagAtr (:1443-1446); the volume chain (the pan law :1468-1498,     */
/*   mvol entering twice — the decomp's own quirk); the mono collapse    */
/*   (l+r)>>1 (sd_mono_st_flag, :1508-1511 — the PoC's mono bus is the  */
/*   engine's own mono form); the pitch = Note2Pitch(note, fine,        */
/*   VagAtr.center, VagAtr.shift) (:1512).                              */
/*                                                                      */
/* THE BANK-IN-SCOPE LAW: the port retains ONE bank per room — the GLB's */
/* own embedded vabBytes (W118, the ambient slot 2) — plus the engine's  */
/* boot slot-0 BASE.VAB probed once from the staged disk (the engine     */
/* loads task 160 at GameState_Init, game_main.c:36-41). The weapon      */
/* (equip-time, player_control.c:8470-8506) and music-keys (KDT-paired) */
/* slots are outside the port's bank scope — those ids REJECT with a    */
/* print (the engine's own failed-task form: no crash). The BaseAudio    */
/* fallback: with no BASE.VAB staged, the ripper's OWN cross-type       */
/* resolution law serves the row from the retained ambient bank (the     */
/* emitted bed rows' law — e.g. CAFE2's radio rows resolved against      */
/* MAP001.VAB), keeping the dispatch and the ripper's data in          */
/* agreement.                                                           */
/* ==================================================================== */
/* ==================================================================== */
/* g_Vab_InfoTable[420] VERBATIM — silent-hill-decomp/src/bodyprog/
 * sound/sd_dat.c:815+ (s_VabInfo, sd_call.h:252-259):
 *   { u8 audioVabIdx (the TONE index — the radio/Sd_SfxWithPitchPlay
 *     forms use it as the direct tone, sd_call.c:457/:465/:608), s8
 *     __pad_1, u16 vabProgIdx = TYPE_AND_PROG_SFX(type,prog) =
 *     (type<<8)+prog (sd_call.h:78-79), u8 noteIdx, q0_7 volumeMin }.
 * Row i == sfxId 1280+i (Sfx_Base = 1280, sfx_ids.h:7).  The dispatch
 * resolution law is Sd_SfxPlay sd_call.c:406-500: audioIdx = sfxId -
 * Sfx_Base (:419); typeIdx = vabProgIdx >> 8; progIdx = vabProgIdx &
 * 0xFF (:423-424).  Type census: 349 Ambient / 49 BaseAudio / 21
 * Weapon / 1 zero row (Sfx_Base itself — NO_VALUE, sd_call.c:414-417).
 * ==================================================================== */
typedef struct {
    unsigned char tone;       /* audioVabIdx — the tone index        */
    unsigned short progType;  /* (type<<8)|prog — the vabProgIdx     */
    unsigned char note;      /* noteIdx — the MIDI key             */
    signed char volMin;      /* volumeMin — the base-volume term    */
} Sh1VabInfoRow;
static const Sh1VabInfoRow SH1_VAB_INFO[420] = {
    {   0, 0x0000,   0,    0 }, /* 1280 Sfx_Base */
    {   0, 0x0200,  48,  -30 }, /* 1281 Sfx_MenuStartGame */
    {   1, 0x0200,  48,  -30 }, /* 1282  */
    {   0, 0x0100,  48,    0 }, /* 1283 Sfx_Unk1283 */
    {   1, 0x0100,  49,    0 }, /* 1284 Sfx_Unk1284 */
    {   2, 0x0100,  50,    0 }, /* 1285 Sfx_Unk1285 */
    {   3, 0x0100,  51,    0 }, /* 1286 Sfx_Unk1286 */
    {   0, 0x0100,  48,    0 }, /* 1287 Sfx_Unk1287 */
    {   1, 0x0100,  49,    0 }, /* 1288 Sfx_Unk1288 */
    {   2, 0x0100,  50,    0 }, /* 1289 Sfx_Unk1289 */
    {   0, 0x0100,  48,    0 }, /* 1290 Sfx_Unk1290 */
    {   1, 0x0100,  49,    0 }, /* 1291 Sfx_Unk1291 */
    {   2, 0x0100,  50,    0 }, /* 1292 Sfx_Unk1292 */
    {   0, 0x0100,  48,    0 }, /* 1293 Sfx_Unk1293 */
    {   1, 0x0100,  49,    0 }, /* 1294 Sfx_Unk1294 */
    {   2, 0x0100,  50,    0 }, /* 1295 Sfx_Unk1295 */
    {   3, 0x0100,  51,  -50 }, /* 1296 Sfx_Unk1296 */
    {   4, 0x0100,  52,    0 }, /* 1297 Sfx_Unk1297 */
    {   5, 0x0100,  53,    0 }, /* 1298 Sfx_Unk1298 */
    {   0, 0x0100,  48,  -40 }, /* 1299 Sfx_Unk1299 */
    {   0, 0x0100,  48,  -50 }, /* 1300 Sfx_GasWeaponContact */
    {   1, 0x0100,  49,    0 }, /* 1301 Sfx_ChainsawRun */
    {   1, 0x0100,  49,    0 }, /* 1302 Sfx_RockDrillStart */
    {   2, 0x0100,  50,    0 }, /* 1303 Sfx_RockDrillRun */
    {   0, 0x0000,  48,    0 }, /* 1304 Sfx_MenuError */
    {   1, 0x0000,  49,  -10 }, /* 1305 Sfx_MenuMove */
    {   2, 0x0000,  50,  -10 }, /* 1306 Sfx_MenuCancel */
    {   3, 0x0000,  51,    0 }, /* 1307 Sfx_MenuConfirm */
    {   4, 0x0000,  52,    0 }, /* 1308 Sfx_MenuMap */
    {   5, 0x0000,  53,    0 }, /* 1309 Sfx_DoorOpen0 */
    {   6, 0x0000,  54,  -20 }, /* 1310 Sfx_DoorClose0 */
    {   7, 0x0000,   5,    0 }, /* 1311 Sfx_FootstepConcrete */
    {   8, 0x0000,  15,  -40 }, /* 1312 Sfx_FootstepGrass */
    {   9, 0x0000,  25,  -50 }, /* 1313 Sfx_Unk1313 */
    {  10, 0x0000,  58,    0 }, /* 1314 Sfx_Stumble0 */
    {  11, 0x0000,  59,    0 }, /* 1315  */
    {  14, 0x0000,  62,    0 }, /* 1316 Sfx_Unk1316 */
    {  15, 0x0000,  63,    0 }, /* 1317 Sfx_HarryFallGasp */
    {   0, 0x0001,  48,  -40 }, /* 1318 Sfx_Unk1318 */
    {   1, 0x0001,  49,  -60 }, /* 1319 Sfx_Unk1319 */
    {   2, 0x0001,  50,  -40 }, /* 1320 Sfx_HarryHeavyBreath */
    {   3, 0x0001,  51, -100 }, /* 1321 Sfx_RadioInterferenceLoop */
    {   4, 0x0001,  52,  -80 }, /* 1322 Sfx_RadioStaticLoop */
    {   6, 0x0001,  54,  -70 }, /* 1323 Sfx_DoorOpenM2S01 */
    {   7, 0x0001,  55,  -70 }, /* 1324 Sfx_DoorCloseM2S01 */
    {   8, 0x0001,  56,  -60 }, /* 1325 Sfx_MenuHealthItemUse */
    {   9, 0x0001,  57,    0 }, /* 1326 Sfx_Unk1326 */
    {  10, 0x0001,  58,    0 }, /* 1327 Sfx_Unk1327 */
    {  11, 0x0001,  59,    0 }, /* 1328 Sfx_Unk1328 */
    {  12, 0x0001,  60,    0 }, /* 1329 Sfx_Unk1329 */
    {  13, 0x0001,  15,  -80 }, /* 1330 Sfx_FootstepUnk1330 */
    {  12, 0x0000,  95,  -30 }, /* 1331 Sfx_FootstepUnk1331 */
    {   5, 0x0001,   5,  -60 }, /* 1332 Sfx_FootstepMetal */
    {  13, 0x0000,  60,    0 }, /* 1333 Sfx_Stumble1 */
    {  14, 0x0001,  72,    0 }, /* 1334 Sfx_DoorJammed */
    {  15, 0x0001,  73,    0 }, /* 1335 Sfx_UseKey */
    {   0, 0x0002,  48,    0 }, /* 1336 Sfx_DoorOpenM7S01 */
    {   1, 0x0002,  49,    0 }, /* 1337 Sfx_DoorCloseM7S01 */
    {   2, 0x0002,  50,    0 }, /* 1338 Sfx_DoorOpenUnk1338 */
    {   3, 0x0002,  51,    0 }, /* 1339 Sfx_DoorCloseUnk1339 */
    {   4, 0x0002,  52,  -20 }, /* 1340 Sfx_DoorOpenUnk1340 */
    {   5, 0x0002,  53,    0 }, /* 1341 Sfx_DoorCloseUnk1341 */
    {   6, 0x0002,  54,    0 }, /* 1342 Sfx_DoorUnlocked */
    {   7, 0x0002,  55,    0 }, /* 1343 Sfx_DoorPuzzleUnlocked */
    {   8, 0x0002,  56,  -50 }, /* 1344 Sfx_DoorLocked */
    {   9, 0x0002,  57,    0 }, /* 1345  */
    {  10, 0x0002,  75,  -20 }, /* 1346 Sfx_FootstepMetal1 */
    {  11, 0x0002,  84,    0 }, /* 1347  */
    {  12, 0x0002,  85,    0 }, /* 1348  */
    {  13, 0x0002,  86,    0 }, /* 1349 Sfx_DoorLocked1 */
    {  14, 0x0002,  87,    0 }, /* 1350 Sfx_DoorLocked2 */
    {   9, 0x0002,  57,    0 }, /* 1351 Sfx_DoorOpenUnk1351 */
    {  15, 0x0002,  58,    0 }, /* 1352 Sfx_DoorCloseUnk1352 */
    {   2, 0x0200,   5,  -60 }, /* 1353 Sfx_CherylFootstep */
    {   3, 0x0200,  51,  -20 }, /* 1354 Sfx_Unk1354 */
    {   4, 0x0200,  52,  -20 }, /* 1355 Sfx_Unk1355 */
    {   5, 0x0200,  53,    0 }, /* 1356 Sfx_Unk1356 */
    {   6, 0x0200,  54,    0 }, /* 1357 Sfx_Unk1357 */
    {   9, 0x0200,  57,    0 }, /* 1358 Sfx_Unk1358 */
    {  10, 0x0200,  58, -100 }, /* 1359 Sfx_Unk1359 */
    {  12, 0x0200,  60,    0 }, /* 1360 Sfx_Unk1360 */
    {  13, 0x0200,  61,  -20 }, /* 1361 Sfx_Unk1361 */
    {   0, 0x0203,  48,    0 }, /* 1362  */
    {   1, 0x0203,  49,    0 }, /* 1363 Sfx_Unk1363 */
    {   2, 0x0203,  50,    0 }, /* 1364 Sfx_Unk1364 */
    {   3, 0x0203,  51,    0 }, /* 1365 Sfx_Unk1365 */
    {   4, 0x0203,  52,    0 }, /* 1366 Sfx_Unk1366 */
    {   5, 0x0203,  53,    0 }, /* 1367  */
    {   0, 0x0200,  48,    0 }, /* 1368 Sfx_Unk1368 */
    {   1, 0x0200,  49,    0 }, /* 1369 Sfx_Unk1369 */
    {   2, 0x0200,  50,    0 }, /* 1370 Sfx_Unk1370 */
    {   5, 0x0200,  53,    0 }, /* 1371  */
    {   7, 0x0200,  55,    0 }, /* 1372  */
    {   8, 0x0200,  56,    0 }, /* 1373 Sfx_Unk1373 */
    {  11, 0x0200,  59,    0 }, /* 1374 Sfx_Unk1374 */
    {  14, 0x0200,  62,    0 }, /* 1375 Sfx_Unk1375 */
    {   0, 0x0202,  48,    0 }, /* 1376  */
    {   1, 0x0202,  49,    0 }, /* 1377  */
    {   2, 0x0202,  50,    0 }, /* 1378  */
    {   3, 0x0202,  51,    0 }, /* 1379  */
    {   4, 0x0202,  55,    0 }, /* 1380  */
    {   5, 0x0202,  52,    0 }, /* 1381  */
    {   6, 0x0202,  54,    0 }, /* 1382  */
    {   7, 0x0202,  53,  -30 }, /* 1383  */
    {   8, 0x0202,  56,    0 }, /* 1384 Sfx_Unk1384 */
    {   9, 0x0200,  57,    0 }, /* 1385 Sfx_Unk1385 */
    {  15, 0x0200,  63,    0 }, /* 1386 Sfx_Unk1386 */
    {   0, 0x0200,  48,  -50 }, /* 1387 Sfx_Unk1387 */
    {   8, 0x0200,  95,  -80 }, /* 1388 Sfx_Unk1388 */
    {   9, 0x0200, 105,    0 }, /* 1389 Sfx_Unk1389 */
    {  11, 0x0200,  59,    0 }, /* 1390 Sfx_Unk1390 */
    {  14, 0x0200,  62,    0 }, /* 1391 Sfx_Unk1391 */
    {   0, 0x0201,  48,    0 }, /* 1392 Sfx_Unk1392 */
    {   1, 0x0201,  49,    0 }, /* 1393 Sfx_Unk1393 */
    {   2, 0x0201,  50,    0 }, /* 1394 Sfx_Unk1394 */
    {   1, 0x0200,  49,    0 }, /* 1395  */
    {   3, 0x0201,  51,    0 }, /* 1396 Sfx_Unk1396 */
    {   4, 0x0201,  52,    0 }, /* 1397 Sfx_Unk1397 */
    {   5, 0x0201,  53,    0 }, /* 1398 Sfx_Unk1398 */
    {   6, 0x0201,  54,    0 }, /* 1399 Sfx_Unk1399 */
    {   9, 0x0202,  57,    0 }, /* 1400 Sfx_Unk1400 */
    {  10, 0x0202,  58,    0 }, /* 1401 Sfx_Unk1401 */
    {  11, 0x0202,  59,    0 }, /* 1402 Sfx_Unk1402 */
    {  12, 0x0202,  60,    0 }, /* 1403 Sfx_Unk1403 */
    {  13, 0x0202,  61,    0 }, /* 1404 Sfx_Unk1404 */
    {  14, 0x0202,  15,  -80 }, /* 1405 Sfx_RomperFootstep */
    {   0, 0x0203,  48,    0 }, /* 1406 Sfx_Unk1406 */
    {   1, 0x0203,  49,    0 }, /* 1407  */
    {   2, 0x0203,  50,    0 }, /* 1408  */
    {   3, 0x0203,  51,    0 }, /* 1409 Sfx_Unk1409 */
    {   4, 0x0203,  52,    0 }, /* 1410 Sfx_Unk1410 */
    {   6, 0x0203,  54,    0 }, /* 1411 Sfx_Unk1411 */
    {   7, 0x0203,  55,    0 }, /* 1412  */
    {   8, 0x0203,  25,  -30 }, /* 1413 Sfx_GroanerFootstep */
    {   9, 0x0203,  56,    0 }, /* 1414 Sfx_Unk1414 */
    {   2, 0x0200,  49,    0 }, /* 1415  */
    {   3, 0x0200,  51,    0 }, /* 1416 Sfx_Unk1416 */
    {   4, 0x0200,  52,    0 }, /* 1417 Sfx_Unk1417 */
    {   5, 0x0200,  53,  -50 }, /* 1418 Sfx_Unk1418 */
    {   6, 0x0200,  54,  -10 }, /* 1419 Sfx_Unk1419 */
    {   7, 0x0200,  55,    0 }, /* 1420 Sfx_Unk1420 */
    {  12, 0x0200,  60,  -30 }, /* 1421 Sfx_Unk1421 */
    {  13, 0x0200,  38,    0 }, /* 1422 Sfx_Unk1422 */
    {  14, 0x0200,  25,    0 }, /* 1423 Sfx_Unk1423 */
    {   0, 0x0204,  48,    0 }, /* 1424 Sfx_Unk1424 */
    {   1, 0x0204,  49,    0 }, /* 1425 Sfx_Unk1425 */
    {   2, 0x0204,  50,    0 }, /* 1426 Sfx_Unk1426 */
    {   3, 0x0204,  51,    0 }, /* 1427 Sfx_Unk1427 */
    {   4, 0x0204,  52,    0 }, /* 1428  */
    {   7, 0x0204,  55,    0 }, /* 1429 Sfx_Unk1429 */
    {   8, 0x0200,  56,    0 }, /* 1430 Sfx_Unk1430 */
    {  12, 0x0201,  82,  -20 }, /* 1431 Sfx_Unk1431 */
    {  13, 0x0201,  83,  -20 }, /* 1432 Sfx_Unk1432 */
    {   2, 0x0200,  50,    0 }, /* 1433 Sfx_Unk1433 */
    {   7, 0x0200,  55,    0 }, /* 1434 Sfx_Unk1434 */
    {   8, 0x0200,  56,  -20 }, /* 1435 Sfx_Unk1435 */
    {   9, 0x0200,  57,    0 }, /* 1436 Sfx_Unk1436 */
    {  15, 0x0200,  72,    0 }, /* 1437 Sfx_Unk1437 */
    {   0, 0x0201,  48,    0 }, /* 1438 Sfx_Unk1438 */
    {   1, 0x0201,  51,    0 }, /* 1439 Sfx_Unk1439 */
    {   2, 0x0201,  52,    0 }, /* 1440 Sfx_Unk1440 */
    {   3, 0x0201,  53,    0 }, /* 1441 Sfx_Unk1441 */
    {   4, 0x0201,  54,    0 }, /* 1442 Sfx_Unk1442 */
    {   5, 0x0201,  56,    0 }, /* 1443 Sfx_Unk1443 */
    {   6, 0x0201,  59,    0 }, /* 1444 Sfx_Unk1444 */
    {   7, 0x0201,  61,    0 }, /* 1445 Sfx_Unk1445 */
    {   8, 0x0201,  62,    0 }, /* 1446 Sfx_Unk1446 */
    {   5, 0x0200,  35, -120 }, /* 1447 Sfx_CatMeow */
    {   9, 0x0201,  63,    0 }, /* 1448 Sfx_Unk1448 */
    {  10, 0x0201,  64,    0 }, /* 1449 Sfx_Unk1449 */
    {  15, 0x0202,  84,    0 }, /* 1450 Sfx_Unk1450 */
    {   1, 0x0200,  36,    0 }, /* 1451 Sfx_Unk1451 */
    {   4, 0x0200,  37,    0 }, /* 1452 Sfx_Unk1452 */
    {   5, 0x0200,  38,    0 }, /* 1453 Sfx_Unk1453 */
    {   6, 0x0200,  39,    0 }, /* 1454 Sfx_Unk1454 */
    {  13, 0x0200,  61,    0 }, /* 1455 Sfx_Unk1455 */
    {   0, 0x0201,  75,  -70 }, /* 1456 Sfx_Unk1456 */
    {   1, 0x0201,  76,  -70 }, /* 1457 Sfx_Unk1457 */
    {  14, 0x0201,  84,  -40 }, /* 1458 Sfx_Unk1458 */
    {  15, 0x0201,  85,  -40 }, /* 1459 Sfx_Unk1459 */
    {   2, 0x0200,  50,    0 }, /* 1460 Sfx_Unk1460 */
    {   1, 0x0200,  74,  -30 }, /* 1461 Sfx_Unk1461 */
    {   4, 0x0200,  72,  -40 }, /* 1462 Sfx_Unk1462 */
    {   5, 0x0200,  73,  -30 }, /* 1463 Sfx_Unk1463 */
    {   8, 0x0201,  56,    0 }, /* 1464 Sfx_Unk1464 */
    {   6, 0x0200,  52,  -20 }, /* 1465 Sfx_Unk1465 */
    {  10, 0x0200,  76,    0 }, /* 1466 Sfx_Unk1466 */
    {  15, 0x0201,  84, -110 }, /* 1467 Sfx_Unk1467 */
    {   2, 0x0202,  49,    0 }, /* 1468 Sfx_Unk1468 */
    {   4, 0x0202,  50,    0 }, /* 1469  */
    {   6, 0x0202,  51,    0 }, /* 1470  */
    {   0, 0x0200,  36,    0 }, /* 1471 Sfx_Unk1471 */
    {   1, 0x0200,   5,  -30 }, /* 1472 Sfx_Unk1472 */
    {   2, 0x0200,  37,    0 }, /* 1473 Sfx_Unk1473 */
    {   4, 0x0200,  39,    0 }, /* 1474 Sfx_Unk1474 */
    {   5, 0x0200,  40,    0 }, /* 1475 Sfx_Unk1475 */
    {   6, 0x0200,  41,  -80 }, /* 1476 Sfx_Unk1476 */
    {   7, 0x0200,  42,    0 }, /* 1477 Sfx_Unk1477 */
    {   8, 0x0200,  43,    0 }, /* 1478 Sfx_Unk1478 */
    {   9, 0x0200,  44,    0 }, /* 1479 Sfx_Unk1479 */
    {  15, 0x0200,  65,    0 }, /* 1480 Sfx_Unk1480 */
    {   1, 0x0200,  49,    0 }, /* 1481 Sfx_Unk1481 */
    {   2, 0x0200,  50,    0 }, /* 1482 Sfx_Unk1482 */
    {   5, 0x0200,  53,    0 }, /* 1483 Sfx_Unk1483 */
    {   6, 0x0200,  54,    0 }, /* 1484 Sfx_Unk1484 */
    {   7, 0x0200,  55,    0 }, /* 1485 Sfx_Unk1485 */
    {  10, 0x0200,  56,    0 }, /* 1486 Sfx_Unk1486 */
    {  15, 0x0200,  63,  -80 }, /* 1487 Sfx_Unk1487 */
    {  11, 0x0200,  59,  -30 }, /* 1488 Sfx_Unk1488 */
    {   7, 0x0201,  85,  -70 }, /* 1489 Sfx_Unk1489 */
    {   8, 0x0201,  55,  -20 }, /* 1490 Sfx_Unk1490 */
    {   9, 0x0201,  56,  -20 }, /* 1491 Sfx_Unk1491 */
    {   2, 0x0200,  50,    0 }, /* 1492 Sfx_Unk1492 */
    {   2, 0x0200,  50,  -90 }, /* 1493 Sfx_Unk1493 */
    {   4, 0x0200,  52,    0 }, /* 1494 Sfx_Unk1494 */
    {   5, 0x0200,  53,    0 }, /* 1495 Sfx_Unk1495 */
    {   6, 0x0200,  54,  -40 }, /* 1496 Sfx_Unk1496 */
    {   7, 0x0200,  72,    0 }, /* 1497 Sfx_Unk1497 */
    {   9, 0x0200,  56,    0 }, /* 1498 Sfx_Unk1498 */
    {  10, 0x0200,  57,    0 }, /* 1499 Sfx_Unk1499 */
    {  12, 0x0200,  59,    0 }, /* 1500 Sfx_Unk1500 */
    {  13, 0x0200,  58,    0 }, /* 1501 Sfx_Unk1501 */
    {  11, 0x0200,  60,  -30 }, /* 1502 Sfx_Unk1502 */
    {   0, 0x0201,  48,  -30 }, /* 1503 Sfx_Unk1503 */
    {   2, 0x0201,  49,    0 }, /* 1504 Sfx_Unk1504 */
    {   3, 0x0201,  50,    0 }, /* 1505 Sfx_Unk1505 */
    {   0, 0x0203,  48,    0 }, /* 1506  */
    {   1, 0x0203,  49,    0 }, /* 1507  */
    {   2, 0x0203,  50,    0 }, /* 1508  */
    {   3, 0x0203,  51,  -30 }, /* 1509  */
    {   4, 0x0203,  52,    0 }, /* 1510  */
    {   5, 0x0203,  53,    0 }, /* 1511  */
    {   6, 0x0203,  35,  -80 }, /* 1512  */
    {   7, 0x0203,  54,    0 }, /* 1513  */
    {   8, 0x0203,  55,    0 }, /* 1514  */
    {   9, 0x0203,  56,    0 }, /* 1515  */
    {  10, 0x0203,  57,  -30 }, /* 1516  */
    {  11, 0x0203,  58,    0 }, /* 1517  */
    {  12, 0x0203,  59,    0 }, /* 1518  */
    {  13, 0x0203,  60,    0 }, /* 1519  */
    {  14, 0x0200,  84,    0 }, /* 1520 Sfx_Unk1520 */
    {   0, 0x0200,  48,    0 }, /* 1521 Sfx_Unk1521 */
    {  14, 0x0200,  68, -110 }, /* 1522 Sfx_Unk1522 */
    {   4, 0x0200,  52,    0 }, /* 1523 Sfx_Unk1523 */
    {   2, 0x0200,  50,    0 }, /* 1524 Sfx_Unk1524 */
    {   4, 0x0200,  52,  -20 }, /* 1525 Sfx_Unk1525 */
    {   3, 0x0200,  51,  -40 }, /* 1526 Sfx_Unk1526 */
    {   5, 0x0200,  53,  -20 }, /* 1527 Sfx_Unk1527 */
    {   0, 0x0202,  48,    0 }, /* 1528 Sfx_Unk1528 */
    {  15, 0x0200, 105,  -80 }, /* 1529 Sfx_Unk1529 */
    {   0, 0x0201,  48,    0 }, /* 1530 Sfx_Unk1530 */
    {   2, 0x0200,  50,  -70 }, /* 1531 Sfx_Unk1531 */
    {   6, 0x0200,  54,    0 }, /* 1532 Sfx_Unk1532 */
    {  14, 0x0200,  55,    0 }, /* 1533 Sfx_Unk1533 */
    {  15, 0x0200,  73,  -20 }, /* 1534 Sfx_Unk1534 */
    {   1, 0x0200,  49,    0 }, /* 1535 Sfx_Unk1535 */
    {   3, 0x0200,  51,  -70 }, /* 1536 Sfx_Unk1536 */
    {   1, 0x0201,  49,    0 }, /* 1537 Sfx_Unk1537 */
    {   2, 0x0200,  49,    0 }, /* 1538 Sfx_Unk1538 */
    {   4, 0x0200,  52,    0 }, /* 1539 Sfx_Unk1539 */
    {   5, 0x0200,  53,    0 }, /* 1540 Sfx_Unk1540 */
    {   6, 0x0200,  54,    0 }, /* 1541 Sfx_Unk1541 */
    {   1, 0x0200,  49,  -30 }, /* 1542 Sfx_Unk1542 */
    {   2, 0x0200,  35,  -90 }, /* 1543 Sfx_Unk1543 */
    {   1, 0x0202,  49,    0 }, /* 1544  */
    {   2, 0x0202,  50,    0 }, /* 1545  */
    {   3, 0x0202,  51,    0 }, /* 1546  */
    {   4, 0x0202,  55,    0 }, /* 1547  */
    {   5, 0x0202,  52,  -30 }, /* 1548  */
    {   6, 0x0202,  54,  -30 }, /* 1549  */
    {   7, 0x0202,  53,  -30 }, /* 1550  */
    {   8, 0x0202,  56,    0 }, /* 1551  */
    {   2, 0x0200,  49,  -60 }, /* 1552 Sfx_Unk1552 */
    {   4, 0x0200,  52,  -60 }, /* 1553 Sfx_Unk1553 */
    {   5, 0x0200,  53,    0 }, /* 1554 Sfx_Unk1554 */
    {   6, 0x0200,  54,    0 }, /* 1555 Sfx_Unk1555 */
    {   7, 0x0200,  55,    0 }, /* 1556 Sfx_Unk1556 */
    {  12, 0x0200,  25,  -90 }, /* 1557 Sfx_Unk1557 */
    {   1, 0x0200,  56,  -20 }, /* 1558  */
    {   8, 0x0200,  57,  -20 }, /* 1559 Sfx_Unk1559 */
    {   9, 0x0200,  58,  -20 }, /* 1560  */
    {  10, 0x0200,  59,  -20 }, /* 1561  */
    {  11, 0x0200,  60,  -20 }, /* 1562  */
    {  13, 0x0200,  61,  -80 }, /* 1563 Sfx_Unk1563 */
    {  14, 0x0200,  61,  -80 }, /* 1564 Sfx_Unk1564 */
    {   3, 0x0200,  15,  -60 }, /* 1565 Sfx_Unk1565 */
    {   0, 0x0200,  48,  -20 }, /* 1566  */
    {  15, 0x0200,  62,  -20 }, /* 1567 Sfx_Unk1567 */
    {   0, 0x0201,  48,    0 }, /* 1568 Sfx_Unk1568 */
    {   1, 0x0201,  49,    0 }, /* 1569 Sfx_Unk1569 */
    {   2, 0x0201,  50,    0 }, /* 1570 Sfx_Unk1570 */
    {   3, 0x0201,  51,    0 }, /* 1571 Sfx_Unk1571 */
    {   4, 0x0201,  52,    0 }, /* 1572 Sfx_Unk1572 */
    {   5, 0x0201,  53,    0 }, /* 1573 Sfx_Unk1573 */
    {  13, 0x0200,  67,    0 }, /* 1574 Sfx_Unk1574 */
    {   2, 0x0200,  50,    0 }, /* 1575 Sfx_Unk1575 */
    {  15, 0x0200,  84,    0 }, /* 1576 Sfx_Unk1576 */
    {   1, 0x0200,  49,    0 }, /* 1577 Sfx_Unk1577 */
    {   0, 0x0202,  35,  -20 }, /* 1578 Sfx_Unk1578 */
    {   1, 0x0202,  48,  -30 }, /* 1579 Sfx_Unk1579 */
    {   2, 0x0202,  49,  -30 }, /* 1580 Sfx_Unk1580 */
    {   3, 0x0200,  51,  -20 }, /* 1581 Sfx_Unk1581 */
    {   4, 0x0200,  52,  -20 }, /* 1582 Sfx_Unk1582 */
    {   3, 0x0202,  50,    0 }, /* 1583 Sfx_Unk1583 */
    {   4, 0x0202,  51,  -30 }, /* 1584 Sfx_Unk1584 */
    {   5, 0x0202,  52,    0 }, /* 1585 Sfx_Unk1585 */
    {   2, 0x0200,  50,    0 }, /* 1586 Sfx_Unk1586 */
    {   4, 0x0200,  52,    0 }, /* 1587 Sfx_Unk1587 */
    {   8, 0x0200,  56,    0 }, /* 1588 Sfx_Unk1588 */
    {   9, 0x0200,  57,    0 }, /* 1589 Sfx_Unk1589 */
    {   0, 0x0200,  48,    0 }, /* 1590 Sfx_Unk1590 */
    {   5, 0x0200,  53,    0 }, /* 1591 Sfx_Unk1591 */
    {   6, 0x0200,  54,    0 }, /* 1592 Sfx_Unk1592 */
    {   7, 0x0200,  55,    0 }, /* 1593 Sfx_Unk1593 */
    {   1, 0x0200,  49,    0 }, /* 1594 Sfx_Unk1594 */
    {   2, 0x0200,  50,    0 }, /* 1595 Sfx_Unk1595 */
    {   0, 0x0200,  48,  -60 }, /* 1596 Sfx_Unk1596 */
    {   1, 0x0200,  49,  -20 }, /* 1597 Sfx_Unk1597 */
    {   3, 0x0200,  51,  -10 }, /* 1598 Sfx_Unk1598 */
    {   2, 0x0200,  50,    0 }, /* 1599 Sfx_Unk1599 */
    {   4, 0x0200,  15,  -30 }, /* 1600 Sfx_Unk1600 */
    {   6, 0x0200,  54,  -20 }, /* 1601 Sfx_Unk1601 */
    {   7, 0x0200,  55,  -20 }, /* 1602 Sfx_Unk1602 */
    {   8, 0x0200,  56,    0 }, /* 1603  */
    {  12, 0x0200,  82,  -40 }, /* 1604 Sfx_Unk1604 */
    {  13, 0x0200,  83,  -40 }, /* 1605 Sfx_Unk1605 */
    {   1, 0x0200,  35,  -50 }, /* 1606 Sfx_Unk1606 */
    {   2, 0x0200,  95,  -50 }, /* 1607 Sfx_Unk1607 */
    {   5, 0x0200, 105,  -50 }, /* 1608 Sfx_Unk1608 */
    {  14, 0x0200,  84,  -20 }, /* 1609 Sfx_Unk1609 */
    {  15, 0x0200,  85,  -20 }, /* 1610 Sfx_Unk1610 */
    {   5, 0x0200,  53,    0 }, /* 1611 Sfx_Unk1611 */
    {   0, 0x0200,  48,    0 }, /* 1612 Sfx_Unk1612 */
    {   1, 0x0200,  49,    0 }, /* 1613 Sfx_Unk1613 */
    {  13, 0x0201,  83,    0 }, /* 1614 Sfx_Unk1614 */
    {   1, 0x0200,  49,  -30 }, /* 1615 Sfx_Unk1615 */
    {   2, 0x0200,  50,  -80 }, /* 1616 Sfx_Unk1616 */
    {   4, 0x0200,  52,  -60 }, /* 1617 Sfx_Unk1617 */
    {   5, 0x0200,  53,    0 }, /* 1618 Sfx_Unk1618 */
    {   6, 0x0200,  54,    0 }, /* 1619 Sfx_Unk1619 */
    {   7, 0x0200,  55,    0 }, /* 1620 Sfx_Unk1620 */
    {   8, 0x0200,  56,    0 }, /* 1621 Sfx_Unk1621 */
    {   0, 0x0200,  48,    0 }, /* 1622 Sfx_Unk1622 */
    {   3, 0x0200,  51,    0 }, /* 1623 Sfx_Unk1623 */
    {   9, 0x0200,  57,    0 }, /* 1624 Sfx_Unk1624 */
    {  10, 0x0200,  58,    0 }, /* 1625 Sfx_Unk1625 */
    {  11, 0x0200,  59,    0 }, /* 1626 Sfx_Unk1626 */
    {  12, 0x0200,  60,    0 }, /* 1627 Sfx_Unk1627 */
    {  13, 0x0200,  61,    0 }, /* 1628 Sfx_Unk1628 */
    {  14, 0x0200,  62,    0 }, /* 1629 Sfx_Unk1629 */
    {   0, 0x0201,  48,    0 }, /* 1630 Sfx_Unk1630 */
    {   1, 0x0201,  49,    0 }, /* 1631 Sfx_Unk1631 */
    {   2, 0x0201,  50,    0 }, /* 1632 Sfx_Unk1632 */
    {   3, 0x0201,  51,    0 }, /* 1633 Sfx_Unk1633 */
    {   4, 0x0201,  52,    0 }, /* 1634 Sfx_Unk1634 */
    {   5, 0x0201,  53,  -60 }, /* 1635 Sfx_Unk1635 */
    {   6, 0x0201,  54,  -50 }, /* 1636 Sfx_Unk1636 */
    {   7, 0x0201,  55,  -20 }, /* 1637 Sfx_Unk1637 */
    {  15, 0x0200,  63,    0 }, /* 1638 Sfx_Unk1638 */
    {   2, 0x0200,  50,  -50 }, /* 1639 Sfx_Unk1639 */
    {  14, 0x0200,  72,    0 }, /* 1640 Sfx_Unk1640 */
    {   0, 0x0200,  48,    0 }, /* 1641  */
    {   2, 0x0200,  50,  -30 }, /* 1642 Sfx_Unk1642 */
    {   4, 0x0200,  52,    0 }, /* 1643 Sfx_Unk1643 */
    {   5, 0x0200,  53,    0 }, /* 1644 Sfx_Unk1644 */
    {   6, 0x0200,  54,    0 }, /* 1645 Sfx_Unk1645 */
    {   7, 0x0200,  55,    0 }, /* 1646 Sfx_Unk1646 */
    {   0, 0x0201,  48,  -30 }, /* 1647 Sfx_Unk1647 */
    {   1, 0x0201,  49,    0 }, /* 1648 Sfx_Unk1648 */
    {   2, 0x0201,  50,    0 }, /* 1649 Sfx_Unk1649 */
    {   3, 0x0201,  51,    0 }, /* 1650 Sfx_Unk1650 */
    {   4, 0x0201,  52,    0 }, /* 1651 Sfx_Unk1651 */
    {   5, 0x0201,  53,    0 }, /* 1652 Sfx_Unk1652 */
    {   6, 0x0201,  54,  -30 }, /* 1653 Sfx_Unk1653 */
    {   7, 0x0201,  55,    0 }, /* 1654 Sfx_Unk1654 */
    {   9, 0x0201,  57,    0 }, /* 1655 Sfx_Unk1655 */
    {  10, 0x0201,  58,    0 }, /* 1656 Sfx_Unk1656 */
    {  11, 0x0201,  59,    0 }, /* 1657 Sfx_Unk1657 */
    {   8, 0x0200,  61,    0 }, /* 1658 Sfx_Unk1658 */
    {   1, 0x0200,  49,    0 }, /* 1659  */
    {   3, 0x0200,  51,    0 }, /* 1660 Sfx_Unk1660 */
    {  14, 0x0200,  72,    0 }, /* 1661 Sfx_Unk1661 */
    {   2, 0x0200,  50,  -20 }, /* 1662 Sfx_Unk1662 */
    {   6, 0x0200,  54,    0 }, /* 1663 Sfx_Unk1663 */
    {   1, 0x0200,  49,    0 }, /* 1664 Sfx_Unk1664 */
    {  14, 0x0200,  73,    0 }, /* 1665 Sfx_Unk1665 */
    {  12, 0x0201,  60,    0 }, /* 1666 Sfx_Unk1666 */
    {  13, 0x0201,  61,    0 }, /* 1667 Sfx_Unk1667 */
    {  14, 0x0201,  62,    0 }, /* 1668 Sfx_Unk1668 */
    {  15, 0x0200,  75,    0 }, /* 1669 Sfx_Unk1669 */
    {   1, 0x0200,  49,    0 }, /* 1670 Sfx_Unk1670 */
    {   2, 0x0200,  50,    0 }, /* 1671 Sfx_Unk1671 */
    {   3, 0x0200,  51,    0 }, /* 1672 Sfx_Unk1672 */
    {   5, 0x0200,  53,    0 }, /* 1673 Sfx_Unk1673 */
    {   6, 0x0200,  54,    0 }, /* 1674 Sfx_Unk1674 */
    {   7, 0x0200,  55,    0 }, /* 1675 Sfx_Unk1675 */
    {   8, 0x0200,  56,  -20 }, /* 1676  */
    {   9, 0x0200,  57,    0 }, /* 1677  */
    {  10, 0x0200,  58,  -60 }, /* 1678  */
    {  11, 0x0200,  59,  -60 }, /* 1679  */
    {  12, 0x0200,  60,  -10 }, /* 1680  */
    {  13, 0x0200,  61,  -10 }, /* 1681  */
    {  14, 0x0200,  62,  -20 }, /* 1682  */
    {  15, 0x0200,  63,  -20 }, /* 1683  */
    {   0, 0x0201,  48,  -30 }, /* 1684  */
    {   1, 0x0201,  49,  -30 }, /* 1685  */
    {   2, 0x0201,  50,  -30 }, /* 1686  */
    {   3, 0x0201,  51,  -30 }, /* 1687  */
    {   4, 0x0201,  52,  -50 }, /* 1688 Sfx_Unk1688 */
    {   5, 0x0201,  52,  -50 }, /* 1689 Sfx_Unk1689 */
    {   6, 0x0201,  53,  -50 }, /* 1690 Sfx_Unk1690 */
    {   7, 0x0201,  53,  -50 }, /* 1691  */
    {   0, 0x0202,  48,  -80 }, /* 1692 Sfx_Unk1692 */
    {   1, 0x0202,  49,  -60 }, /* 1693  */
    {   2, 0x0202,  50,  -60 }, /* 1694 Sfx_Unk1694 */
    {   3, 0x0202,  51,  -60 }, /* 1695 Sfx_Unk1695 */
    {   4, 0x0202,  52,  -60 }, /* 1696  */
    {   5, 0x0202,  53,  -60 }, /* 1697  */
    {   6, 0x0202,  54,  -60 }, /* 1698  */
    {   8, 0x0201,  54,  -30 }, /* 1699 Sfx_Unk1699 */
};

/* PitchTbl[12][128] VERBATIM — silent-hill-decomp/src/bodyprog/libsd/
 * smf_tables.h:31-152: the Note2Pitch law's own table (smf_io.c:29-
 * 57: row = (final_note - sample_note) % 12, col = the cent offset).
 * SdUtKeyOnV's key-on writes s_attr.pitch = Note2Pitch(note, fine,
 * VagAtr.center, VagAtr.shift) — smf_snd.c:1512.  */
static const unsigned short SH1_PITCH_TBL[12][128] = {
    {0x1000, 0x1001, 0x1003, 0x1005, 0x1007, 0x1009, 0x100B, 0x100C, 0x100E, 0x1010, 0x1012, 0x1014, 0x1016, 0x1018, 0x1019, 0x101B, 0x101D, 0x101F, 0x1021, 0x1023, 0x1025, 0x1027, 0x1028, 0x102A, 0x102C, 0x102E, 0x1030, 0x1032, 0x1034, 0x1035, 0x1037, 0x1039, 0x103B, 0x103D, 0x103F, 0x1041, 0x1043, 0x1044, 0x1046, 0x1048, 0x104A, 0x104C, 0x104E, 0x1050, 0x1052, 0x1054, 0x1055, 0x1057, 0x1059, 0x105B, 0x105D, 0x105F, 0x1061, 0x1063, 0x1065, 0x1066, 0x1068, 0x106A, 0x106C, 0x106E, 0x1070, 0x1072, 0x1074, 0x1076, 0x1078, 0x1079, 0x107B, 0x107D, 0x107F, 0x1081, 0x1083, 0x1085, 0x1087, 0x1089, 0x108B, 0x108D, 0x108E, 0x1090, 0x1092, 0x1094, 0x1096, 0x1098, 0x109A, 0x109C, 0x109E, 0x10A0, 0x10A2, 0x10A4, 0x10A5, 0x10A7, 0x10A9, 0x10AB, 0x10AD, 0x10AF, 0x10B1, 0x10B3, 0x10B5, 0x10B7, 0x10B9, 0x10BB, 0x10BD, 0x10BF, 0x10C0, 0x10C2, 0x10C4, 0x10C6, 0x10C8, 0x10CA, 0x10CC, 0x10CE, 0x10D0, 0x10D2, 0x10D4, 0x10D6, 0x10D8, 0x10DA, 0x10DC, 0x10DE, 0x10E0, 0x10E1, 0x10E3, 0x10E5, 0x10E7, 0x10E9, 0x10EB, 0x10ED, 0x10EF, 0x10F1},
    {0x10F3, 0x10F5, 0x10F7, 0x10F9, 0x10FB, 0x10FD, 0x10FF, 0x1101, 0x1103, 0x1105, 0x1107, 0x1109, 0x110B, 0x110D, 0x110F, 0x1111, 0x1113, 0x1114, 0x1116, 0x1118, 0x111A, 0x111C, 0x111E, 0x1120, 0x1122, 0x1124, 0x1126, 0x1128, 0x112A, 0x112C, 0x112E, 0x1130, 0x1132, 0x1134, 0x1136, 0x1138, 0x113A, 0x113C, 0x113E, 0x1140, 0x1142, 0x1144, 0x1146, 0x1148, 0x114A, 0x114C, 0x114E, 0x1150, 0x1152, 0x1154, 0x1156, 0x1158, 0x115A, 0x115C, 0x115E, 0x1160, 0x1162, 0x1164, 0x1166, 0x1168, 0x116A, 0x116C, 0x116E, 0x1170, 0x1172, 0x1174, 0x1176, 0x1178, 0x117A, 0x117C, 0x117E, 0x1180, 0x1182, 0x1184, 0x1186, 0x1188, 0x118A, 0x118D, 0x118F, 0x1191, 0x1193, 0x1195, 0x1197, 0x1199, 0x119B, 0x119D, 0x119F, 0x11A1, 0x11A3, 0x11A5, 0x11A7, 0x11A9, 0x11AB, 0x11AD, 0x11AF, 0x11B1, 0x11B3, 0x11B5, 0x11B7, 0x11B9, 0x11BB, 0x11BD, 0x11BF, 0x11C2, 0x11C4, 0x11C6, 0x11C8, 0x11CA, 0x11CC, 0x11CE, 0x11D0, 0x11D2, 0x11D4, 0x11D6, 0x11D8, 0x11DA, 0x11DC, 0x11DE, 0x11E0, 0x11E2, 0x11E5, 0x11E7, 0x11E9, 0x11EB, 0x11ED, 0x11EF, 0x11F1, 0x11F3},
    {0x11F5, 0x11F7, 0x11F9, 0x11FB, 0x11FD, 0x11FF, 0x1202, 0x1204, 0x1206, 0x1208, 0x120A, 0x120C, 0x120E, 0x1210, 0x1212, 0x1214, 0x1216, 0x1219, 0x121B, 0x121D, 0x121F, 0x1221, 0x1223, 0x1225, 0x1227, 0x1229, 0x122B, 0x122D, 0x1230, 0x1232, 0x1234, 0x1236, 0x1238, 0x123A, 0x123C, 0x123E, 0x1240, 0x1243, 0x1245, 0x1247, 0x1249, 0x124B, 0x124D, 0x124F, 0x1251, 0x1253, 0x1256, 0x1258, 0x125A, 0x125C, 0x125E, 0x1260, 0x1262, 0x1264, 0x1267, 0x1269, 0x126B, 0x126D, 0x126F, 0x1271, 0x1273, 0x1275, 0x1278, 0x127A, 0x127C, 0x127E, 0x1280, 0x1282, 0x1284, 0x1287, 0x1289, 0x128B, 0x128D, 0x128F, 0x1291, 0x1293, 0x1296, 0x1298, 0x129A, 0x129C, 0x129E, 0x12A0, 0x12A2, 0x12A5, 0x12A7, 0x12A9, 0x12AB, 0x12AD, 0x12AF, 0x12B2, 0x12B4, 0x12B6, 0x12B8, 0x12BA, 0x12BC, 0x12BE, 0x12C1, 0x12C3, 0x12C5, 0x12C7, 0x12C9, 0x12CC, 0x12CE, 0x12D0, 0x12D2, 0x12D4, 0x12D6, 0x12D9, 0x12DB, 0x12DD, 0x12DF, 0x12E1, 0x12E3, 0x12E6, 0x12E8, 0x12EA, 0x12EC, 0x12EE, 0x12F1, 0x12F3, 0x12F5, 0x12F7, 0x12F9, 0x12FC, 0x12FE, 0x1300, 0x1302, 0x1304},
    {0x1306, 0x1309, 0x130B, 0x130D, 0x130F, 0x1311, 0x1314, 0x1316, 0x1318, 0x131A, 0x131D, 0x131F, 0x1321, 0x1323, 0x1325, 0x1328, 0x132A, 0x132C, 0x132E, 0x1330, 0x1333, 0x1335, 0x1337, 0x1339, 0x133C, 0x133E, 0x1340, 0x1342, 0x1344, 0x1347, 0x1349, 0x134B, 0x134D, 0x1350, 0x1352, 0x1354, 0x1356, 0x1359, 0x135B, 0x135D, 0x135F, 0x1361, 0x1364, 0x1366, 0x1368, 0x136A, 0x136D, 0x136F, 0x1371, 0x1373, 0x1376, 0x1378, 0x137A, 0x137C, 0x137F, 0x1381, 0x1383, 0x1385, 0x1388, 0x138A, 0x138C, 0x138E, 0x1391, 0x1393, 0x1395, 0x1397, 0x139A, 0x139C, 0x139E, 0x13A1, 0x13A3, 0x13A5, 0x13A7, 0x13AA, 0x13AC, 0x13AE, 0x13B0, 0x13B3, 0x13B5, 0x13B7, 0x13BA, 0x13BC, 0x13BE, 0x13C0, 0x13C3, 0x13C5, 0x13C7, 0x13CA, 0x13CC, 0x13CE, 0x13D0, 0x13D3, 0x13D5, 0x13D7, 0x13DA, 0x13DC, 0x13DE, 0x13E0, 0x13E3, 0x13E5, 0x13E7, 0x13EA, 0x13EC, 0x13EE, 0x13F1, 0x13F3, 0x13F5, 0x13F7, 0x13FA, 0x13FC, 0x13FE, 0x1401, 0x1403, 0x1405, 0x1408, 0x140A, 0x140C, 0x140F, 0x1411, 0x1413, 0x1416, 0x1418, 0x141A, 0x141D, 0x141F, 0x1421, 0x1423, 0x1426},
    {0x1428, 0x142A, 0x142D, 0x142F, 0x1431, 0x1434, 0x1436, 0x1438, 0x143B, 0x143D, 0x143F, 0x1442, 0x1444, 0x1447, 0x1449, 0x144B, 0x144E, 0x1450, 0x1452, 0x1455, 0x1457, 0x1459, 0x145C, 0x145E, 0x1460, 0x1463, 0x1465, 0x1467, 0x146A, 0x146C, 0x146E, 0x1471, 0x1473, 0x1476, 0x1478, 0x147A, 0x147D, 0x147F, 0x1481, 0x1484, 0x1486, 0x1489, 0x148B, 0x148D, 0x1490, 0x1492, 0x1494, 0x1497, 0x1499, 0x149C, 0x149E, 0x14A0, 0x14A3, 0x14A5, 0x14A7, 0x14AA, 0x14AC, 0x14AF, 0x14B1, 0x14B3, 0x14B6, 0x14B8, 0x14BB, 0x14BD, 0x14BF, 0x14C2, 0x14C4, 0x14C7, 0x14C9, 0x14CB, 0x14CE, 0x14D0, 0x14D3, 0x14D5, 0x14D7, 0x14DA, 0x14DC, 0x14DF, 0x14E1, 0x14E3, 0x14E6, 0x14E8, 0x14EB, 0x14ED, 0x14F0, 0x14F2, 0x14F4, 0x14F7, 0x14F9, 0x14FC, 0x14FE, 0x1500, 0x1503, 0x1505, 0x1508, 0x150A, 0x150D, 0x150F, 0x1511, 0x1514, 0x1516, 0x1519, 0x151B, 0x151E, 0x1520, 0x1523, 0x1525, 0x1527, 0x152A, 0x152C, 0x152F, 0x1531, 0x1534, 0x1536, 0x1539, 0x153B, 0x153D, 0x1540, 0x1542, 0x1545, 0x1547, 0x154A, 0x154C, 0x154F, 0x1551, 0x1554, 0x1556, 0x1559},
    {0x155B, 0x155D, 0x1560, 0x1562, 0x1565, 0x1567, 0x156A, 0x156C, 0x156F, 0x1571, 0x1574, 0x1576, 0x1579, 0x157B, 0x157E, 0x1580, 0x1583, 0x1585, 0x1588, 0x158A, 0x158D, 0x158F, 0x1592, 0x1594, 0x1597, 0x1599, 0x159C, 0x159E, 0x15A1, 0x15A3, 0x15A6, 0x15A8, 0x15AB, 0x15AD, 0x15B0, 0x15B2, 0x15B5, 0x15B7, 0x15BA, 0x15BC, 0x15BF, 0x15C1, 0x15C4, 0x15C6, 0x15C9, 0x15CB, 0x15CE, 0x15D0, 0x15D3, 0x15D5, 0x15D8, 0x15DA, 0x15DD, 0x15DF, 0x15E2, 0x15E4, 0x15E7, 0x15E9, 0x15EC, 0x15EF, 0x15F1, 0x15F4, 0x15F6, 0x15F9, 0x15FB, 0x15FE, 0x1600, 0x1603, 0x1605, 0x1608, 0x160A, 0x160D, 0x1610, 0x1612, 0x1615, 0x1617, 0x161A, 0x161C, 0x161F, 0x1621, 0x1624, 0x1627, 0x1629, 0x162C, 0x162E, 0x1631, 0x1633, 0x1636, 0x1638, 0x163B, 0x163E, 0x1640, 0x1643, 0x1645, 0x1648, 0x164A, 0x164D, 0x1650, 0x1652, 0x1655, 0x1657, 0x165A, 0x165D, 0x165F, 0x1662, 0x1664, 0x1667, 0x1669, 0x166C, 0x166F, 0x1671, 0x1674, 0x1676, 0x1679, 0x167C, 0x167E, 0x1681, 0x1683, 0x1686, 0x1689, 0x168B, 0x168E, 0x1690, 0x1693, 0x1696, 0x1698, 0x169B, 0x169E},
    {0x16A0, 0x16A3, 0x16A5, 0x16A8, 0x16AB, 0x16AD, 0x16B0, 0x16B2, 0x16B5, 0x16B8, 0x16BA, 0x16BD, 0x16C0, 0x16C2, 0x16C5, 0x16C7, 0x16CA, 0x16CD, 0x16CF, 0x16D2, 0x16D5, 0x16D7, 0x16DA, 0x16DD, 0x16DF, 0x16E2, 0x16E4, 0x16E7, 0x16EA, 0x16EC, 0x16EF, 0x16F2, 0x16F4, 0x16F7, 0x16FA, 0x16FC, 0x16FF, 0x1702, 0x1704, 0x1707, 0x170A, 0x170C, 0x170F, 0x1712, 0x1714, 0x1717, 0x171A, 0x171C, 0x171F, 0x1722, 0x1724, 0x1727, 0x172A, 0x172C, 0x172F, 0x1732, 0x1734, 0x1737, 0x173A, 0x173C, 0x173F, 0x1742, 0x1744, 0x1747, 0x174A, 0x174D, 0x174F, 0x1752, 0x1755, 0x1757, 0x175A, 0x175D, 0x175F, 0x1762, 0x1765, 0x1768, 0x176A, 0x176D, 0x1770, 0x1772, 0x1775, 0x1778, 0x177A, 0x177D, 0x1780, 0x1783, 0x1785, 0x1788, 0x178B, 0x178E, 0x1790, 0x1793, 0x1796, 0x1798, 0x179B, 0x179E, 0x17A1, 0x17A3, 0x17A6, 0x17A9, 0x17AC, 0x17AE, 0x17B1, 0x17B4, 0x17B6, 0x17B9, 0x17BC, 0x17BF, 0x17C1, 0x17C4, 0x17C7, 0x17CA, 0x17CC, 0x17CF, 0x17D2, 0x17D5, 0x17D7, 0x17DA, 0x17DD, 0x17E0, 0x17E2, 0x17E5, 0x17E8, 0x17EB, 0x17ED, 0x17F0, 0x17F3, 0x17F6},
    {0x17F9, 0x17FB, 0x17FE, 0x1801, 0x1804, 0x1806, 0x1809, 0x180C, 0x180F, 0x1812, 0x1814, 0x1817, 0x181A, 0x181D, 0x181F, 0x1822, 0x1825, 0x1828, 0x182B, 0x182D, 0x1830, 0x1833, 0x1836, 0x1839, 0x183B, 0x183E, 0x1841, 0x1844, 0x1847, 0x1849, 0x184C, 0x184F, 0x1852, 0x1855, 0x1857, 0x185A, 0x185D, 0x1860, 0x1863, 0x1866, 0x1868, 0x186B, 0x186E, 0x1871, 0x1874, 0x1876, 0x1879, 0x187C, 0x187F, 0x1882, 0x1885, 0x1887, 0x188A, 0x188D, 0x1890, 0x1893, 0x1896, 0x1898, 0x189B, 0x189E, 0x18A1, 0x18A4, 0x18A7, 0x18AA, 0x18AC, 0x18AF, 0x18B2, 0x18B5, 0x18B8, 0x18BB, 0x18BE, 0x18C0, 0x18C3, 0x18C6, 0x18C9, 0x18CC, 0x18CF, 0x18D2, 0x18D4, 0x18D7, 0x18DA, 0x18DD, 0x18E0, 0x18E3, 0x18E6, 0x18E9, 0x18EB, 0x18EE, 0x18F1, 0x18F4, 0x18F7, 0x18FA, 0x18FD, 0x1900, 0x1902, 0x1905, 0x1908, 0x190B, 0x190E, 0x1911, 0x1914, 0x1917, 0x191A, 0x191D, 0x191F, 0x1922, 0x1925, 0x1928, 0x192B, 0x192E, 0x1931, 0x1934, 0x1937, 0x193A, 0x193D, 0x193F, 0x1942, 0x1945, 0x1948, 0x194B, 0x194E, 0x1951, 0x1954, 0x1957, 0x195A, 0x195D, 0x1960, 0x1963},
    {0x1965, 0x1968, 0x196B, 0x196E, 0x1971, 0x1974, 0x1977, 0x197A, 0x197D, 0x1980, 0x1983, 0x1986, 0x1989, 0x198C, 0x198F, 0x1992, 0x1995, 0x1998, 0x199B, 0x199D, 0x19A0, 0x19A3, 0x19A6, 0x19A9, 0x19AC, 0x19AF, 0x19B2, 0x19B5, 0x19B8, 0x19BB, 0x19BE, 0x19C1, 0x19C4, 0x19C7, 0x19CA, 0x19CD, 0x19D0, 0x19D3, 0x19D6, 0x19D9, 0x19DC, 0x19DF, 0x19E2, 0x19E5, 0x19E8, 0x19EB, 0x19EE, 0x19F1, 0x19F4, 0x19F7, 0x19FA, 0x19FD, 0x1A00, 0x1A03, 0x1A06, 0x1A09, 0x1A0C, 0x1A0F, 0x1A12, 0x1A15, 0x1A18, 0x1A1B, 0x1A1E, 0x1A21, 0x1A24, 0x1A27, 0x1A2A, 0x1A2D, 0x1A30, 0x1A33, 0x1A36, 0x1A39, 0x1A3C, 0x1A3F, 0x1A42, 0x1A45, 0x1A48, 0x1A4B, 0x1A4E, 0x1A51, 0x1A55, 0x1A58, 0x1A5B, 0x1A5E, 0x1A61, 0x1A64, 0x1A67, 0x1A6A, 0x1A6D, 0x1A70, 0x1A73, 0x1A76, 0x1A79, 0x1A7C, 0x1A7F, 0x1A82, 0x1A85, 0x1A88, 0x1A8B, 0x1A8F, 0x1A92, 0x1A95, 0x1A98, 0x1A9B, 0x1A9E, 0x1AA1, 0x1AA4, 0x1AA7, 0x1AAA, 0x1AAD, 0x1AB0, 0x1AB3, 0x1AB7, 0x1ABA, 0x1ABD, 0x1AC0, 0x1AC3, 0x1AC6, 0x1AC9, 0x1ACC, 0x1ACF, 0x1AD2, 0x1AD5, 0x1AD9, 0x1ADC, 0x1ADF, 0x1AE2, 0x1AE5},
    {0x1AE8, 0x1AEB, 0x1AEE, 0x1AF1, 0x1AF5, 0x1AF8, 0x1AFB, 0x1AFE, 0x1B01, 0x1B04, 0x1B07, 0x1B0A, 0x1B0E, 0x1B11, 0x1B14, 0x1B17, 0x1B1A, 0x1B1D, 0x1B20, 0x1B23, 0x1B27, 0x1B2A, 0x1B2D, 0x1B30, 0x1B33, 0x1B36, 0x1B39, 0x1B3D, 0x1B40, 0x1B43, 0x1B46, 0x1B49, 0x1B4C, 0x1B4F, 0x1B53, 0x1B56, 0x1B59, 0x1B5C, 0x1B5F, 0x1B62, 0x1B66, 0x1B69, 0x1B6C, 0x1B6F, 0x1B72, 0x1B75, 0x1B79, 0x1B7C, 0x1B7F, 0x1B82, 0x1B85, 0x1B89, 0x1B8C, 0x1B8F, 0x1B92, 0x1B95, 0x1B98, 0x1B9C, 0x1B9F, 0x1BA2, 0x1BA5, 0x1BA8, 0x1BAC, 0x1BAF, 0x1BB2, 0x1BB5, 0x1BB8, 0x1BBC, 0x1BBF, 0x1BC2, 0x1BC5, 0x1BC8, 0x1BCC, 0x1BCF, 0x1BD2, 0x1BD5, 0x1BD8, 0x1BDC, 0x1BDF, 0x1BE2, 0x1BE5, 0x1BE9, 0x1BEC, 0x1BEF, 0x1BF2, 0x1BF5, 0x1BF9, 0x1BFC, 0x1BFF, 0x1C02, 0x1C06, 0x1C09, 0x1C0C, 0x1C0F, 0x1C13, 0x1C16, 0x1C19, 0x1C1C, 0x1C20, 0x1C23, 0x1C26, 0x1C29, 0x1C2D, 0x1C30, 0x1C33, 0x1C36, 0x1C3A, 0x1C3D, 0x1C40, 0x1C43, 0x1C47, 0x1C4A, 0x1C4D, 0x1C51, 0x1C54, 0x1C57, 0x1C5A, 0x1C5E, 0x1C61, 0x1C64, 0x1C67, 0x1C6B, 0x1C6E, 0x1C71, 0x1C75, 0x1C78, 0x1C7B, 0x1C7E},
    {0x1C82, 0x1C85, 0x1C88, 0x1C8C, 0x1C8F, 0x1C92, 0x1C96, 0x1C99, 0x1C9C, 0x1C9F, 0x1CA3, 0x1CA6, 0x1CA9, 0x1CAD, 0x1CB0, 0x1CB3, 0x1CB7, 0x1CBA, 0x1CBD, 0x1CC1, 0x1CC4, 0x1CC7, 0x1CCB, 0x1CCE, 0x1CD1, 0x1CD5, 0x1CD8, 0x1CDB, 0x1CDF, 0x1CE2, 0x1CE5, 0x1CE9, 0x1CEC, 0x1CEF, 0x1CF3, 0x1CF6, 0x1CF9, 0x1CFD, 0x1D00, 0x1D03, 0x1D07, 0x1D0A, 0x1D0D, 0x1D11, 0x1D14, 0x1D17, 0x1D1B, 0x1D1E, 0x1D22, 0x1D25, 0x1D28, 0x1D2C, 0x1D2F, 0x1D32, 0x1D36, 0x1D39, 0x1D3D, 0x1D40, 0x1D43, 0x1D47, 0x1D4A, 0x1D4D, 0x1D51, 0x1D54, 0x1D58, 0x1D5B, 0x1D5E, 0x1D62, 0x1D65, 0x1D69, 0x1D6C, 0x1D6F, 0x1D73, 0x1D76, 0x1D7A, 0x1D7D, 0x1D80, 0x1D84, 0x1D87, 0x1D8B, 0x1D8E, 0x1D91, 0x1D95, 0x1D98, 0x1D9C, 0x1D9F, 0x1DA3, 0x1DA6, 0x1DA9, 0x1DAD, 0x1DB0, 0x1DB4, 0x1DB7, 0x1DBB, 0x1DBE, 0x1DC1, 0x1DC5, 0x1DC8, 0x1DCC, 0x1DCF, 0x1DD3, 0x1DD6, 0x1DDA, 0x1DDD, 0x1DE0, 0x1DE4, 0x1DE7, 0x1DEB, 0x1DEE, 0x1DF2, 0x1DF5, 0x1DF9, 0x1DFC, 0x1E00, 0x1E03, 0x1E06, 0x1E0A, 0x1E0D, 0x1E11, 0x1E14, 0x1E18, 0x1E1B, 0x1E1F, 0x1E22, 0x1E26, 0x1E29, 0x1E2D, 0x1E30},
    {0x1E34, 0x1E37, 0x1E3B, 0x1E3E, 0x1E42, 0x1E45, 0x1E49, 0x1E4C, 0x1E50, 0x1E53, 0x1E57, 0x1E5A, 0x1E5E, 0x1E61, 0x1E65, 0x1E68, 0x1E6C, 0x1E6F, 0x1E73, 0x1E76, 0x1E7A, 0x1E7D, 0x1E81, 0x1E84, 0x1E88, 0x1E8B, 0x1E8F, 0x1E93, 0x1E96, 0x1E9A, 0x1E9D, 0x1EA1, 0x1EA4, 0x1EA8, 0x1EAB, 0x1EAF, 0x1EB2, 0x1EB6, 0x1EB9, 0x1EBD, 0x1EC1, 0x1EC4, 0x1EC8, 0x1ECB, 0x1ECF, 0x1ED2, 0x1ED6, 0x1ED9, 0x1EDD, 0x1EE1, 0x1EE4, 0x1EE8, 0x1EEB, 0x1EEF, 0x1EF2, 0x1EF6, 0x1EFA, 0x1EFD, 0x1F01, 0x1F04, 0x1F08, 0x1F0C, 0x1F0F, 0x1F13, 0x1F16, 0x1F1A, 0x1F1D, 0x1F21, 0x1F25, 0x1F28, 0x1F2C, 0x1F2F, 0x1F33, 0x1F37, 0x1F3A, 0x1F3E, 0x1F42, 0x1F45, 0x1F49, 0x1F4C, 0x1F50, 0x1F54, 0x1F57, 0x1F5B, 0x1F5E, 0x1F62, 0x1F66, 0x1F69, 0x1F6D, 0x1F71, 0x1F74, 0x1F78, 0x1F7B, 0x1F7F, 0x1F83, 0x1F86, 0x1F8A, 0x1F8E, 0x1F91, 0x1F95, 0x1F99, 0x1F9C, 0x1FA0, 0x1FA4, 0x1FA7, 0x1FAB, 0x1FAF, 0x1FB2, 0x1FB6, 0x1FBA, 0x1FBD, 0x1FC1, 0x1FC5, 0x1FC8, 0x1FCC, 0x1FD0, 0x1FD3, 0x1FD7, 0x1FDB, 0x1FDE, 0x1FE2, 0x1FE6, 0x1FE9, 0x1FED, 0x1FF1, 0x1FF4, 0x1FF8, 0x1FFC}
};

/* ---- the engine's boot slot-0 bank (BASE.VAB) ---- */
/* g_baseVabAudiosTaskId = { 160, 162, 0 } (game_main.c:36-41): task 160
 * = 1ST/BASE.VAB into the type-0 slot BEFORE anything else, and the
 * slot PERSISTS for the whole session (menu beeps, doors, Harry's
 * footsteps all resolve there during gameplay). The port's twin: probed
 * ONCE per process from the staged disk candidates (the W118 disk
 * fallback law's own three dirs); kept across room re-parses (never
 * freed — the ambient slot alone is per-room). */
static Sh1VabBankDb g_vabBase;
static int g_vabBaseTried = 0;

static void sfx_base_bank_load(void) {
    if (g_vabBaseTried) return;
    g_vabBaseTried = 1;
    const char *dir0 = sh1_main_glb_dir();
    const char *cands[3] = { "input/SND", "input", dir0 };
    for (int pc = 0; pc < 3 && !g_vabBase.raw; pc++) {
        if (!cands[pc] || !cands[pc][0]) continue;
        char path[1024];
        snprintf(path, sizeof(path), "%s/BASE.VAB", cands[pc]);
        long len = 0;
        unsigned char *buf = read_whole_file(path, &len);
        if (!buf) continue;
        /* the engine's own file-size law (the W118 disk fallback's): the
         * bank is the first fsize bytes — the disc pads past it */
        int fsz = (int)len;
        int hdr_fsz = buf[0x0C] | (buf[0x0D] << 8) | (buf[0x0E] << 16) |
                      ((int)buf[0x0F] << 24);
        if (hdr_fsz > 0 && hdr_fsz <= fsz) fsz = hdr_fsz;
        unsigned char *raw = (unsigned char *)malloc((size_t)fsz);
        if (raw) {
            memcpy(raw, buf, (size_t)fsz);
            Sh1VabBankDb b;
            if (vab_bank_parse_into(raw, fsz, &b)) {
                g_vabBase = b;
                LOG_INFO("[sfx] BASE.VAB retained from %s (ps=%d ts=%d vs=%d "
                       "mvol=%d pan=%d) — the engine's boot slot-0 law, "
                       "task 160 (game_main.c:36-41), kept for the session\n",
                       path, b.ps, b.ts, b.vs, b.mvol, b.pan);
            }
        }
        free(buf);
    }
    if (!g_vabBase.raw)
        LOG_WARN("[sfx] BASE.VAB not staged (probed input/SND, input, the "
               "GLB dir) — the BaseAudio rows fall back to the retained "
               "ambient bank (the ripper's own cross-type law)\n");
}

/* ---- Note2Pitch (smf_io.c:29-57, verbatim on PitchTbl) ---- */
static unsigned sh1_note2pitch(int note, int cent, int sampleNote,
                               int sampleCent) {
    int totalCent = cent + sampleCent;
    int pitchSteps = (totalCent < 0) ? (totalCent + 127) : totalCent;
    pitchSteps = (pitchSteps >> 7);
    int finalNote = note + pitchSteps;
    int centOffset = totalCent - (pitchSteps << 7);
    /* the engine's own arithmetic keeps cent in range for u8 bank fields;
     * a hostile value clamps (the reject-not-crash contract) */
    if (centOffset < 0) centOffset = 0;
    if (centOffset > 127) centOffset = 127;
    int noteDiff = finalNote - sampleNote;
    if (noteDiff >= 0)
        return (unsigned short)(SH1_PITCH_TBL[noteDiff % 12][centOffset]
                                << (noteDiff / 12));
    int absDiff = -noteDiff;
    return (unsigned short)(SH1_PITCH_TBL[(12 - (absDiff % 12)) % 12]
                            [centOffset] >> ((absDiff + 11) / 12));
}

/* ---- the SdUtKeyOnV volume chain (smf_snd.c:1469-1508, verbatim) ---- */
/* Returns the register-domain mono level (the port's mono bus IS the
 * engine's sd_mono_st_flag collapse (l+r)>>1, smf_snd.c:1503-1508). */
static int sfx_keyon_volume(const Sh1VabBankDb *bank, int prog,
                             const unsigned char *atr, int voll, int volr) {
    int bankMvol = bank->mvol;                       /* VabHdr.mvol @0x18 */
    int bankPan = bank->pan;                         /* VabHdr.pan  @0x19 */
    const unsigned char *pa = bank->raw + 0x20 + prog * 16;   /* ProgAtr */
    int progMvol = pa[1];                            /* ProgAtr.mvol */
    int progMpan = pa[4];                            /* ProgAtr.mpan */
    int toneVol = atr[2];                            /* VagAtr.vol   */
    int tonePan = atr[3];                             /* VagAtr.pan   */
    int pan = (bankPan + progMpan + tonePan) - 0x80;  /* smf_snd.c:1469 */
    if (pan < 0) pan = 0;
    if (pan > 0x7F) pan = 0x7F;
    int m = (bankMvol * progMvol * toneVol) >> 7;    /* :1480-1481 */
    int l, r;
    if (pan >= 0x40) {                                /* :1484-1488 */
        r = m;
        l = ((0x40 - (pan & 0x3F)) * (r * 2)) >> 7;
    } else {                                          /* :1489-1494 */
        l = m;
        r = pan;
        r = (r * (l * 2)) >> 7;
    }
    l = (l * bankMvol) >> 7;                          /* :1497/:1500 */
    r = (r * bankMvol) >> 7;
    int lv = (l * voll) >> 7;                         /* :1498/:1501 */
    int rv = (r * volr) >> 7;
    int mono = (lv + rv) >> 1;                         /* :1503-1508 */
    if (mono < 0) mono = 0;
    if (mono > 0x3FFF) mono = 0x3FFF;  /* the SPU voice vol register domain */
    return mono;
}

/* ---- the fired-SFX bookkeeping: g_Sd_AudioPlayingIdxList's twin ---- */
/* sd_call.c:477-484: the engine clears the prior list entries of the
 * same sfxId (the voices keep sounding — only the tracking drops) and
 * records the new voice. The stop family (Sd_SfxStopStep -> SdVoKeyOff,
 * sd_call.c:663-678) keys off the voices bound to the id. W203-B: the
 * record also latches the voice's key-on pitch — the engine's own base
 * capture (Sd_SfxPlay, sd_call.c:486-497: SpuGetVoiceAttr's attr.pitch
 * into g_Sd_AudioPlayingPitchList[voiceIdx] — Sd_SfxAttributesUpdate's
 * relative-pitch law reads it back, :550). */
#define SH1_AUDIO_MAX_SFX_BIND 96
static struct { int sfxId; int voiceIdx; int basePitch; } g_sfxBind[SH1_AUDIO_MAX_SFX_BIND];
static int g_sfxBindN = 0;

/* the W123 SFX extension: the cutscene bed rows suppressed because the
 * W122 walk fires the same sfxId (the double-fire law, sh1_dms.c) */
static int g_csSup[SH1_AUDIO_MAX_BED];

static void sfx_bind_reset(void) { g_sfxBindN = 0; }

static void sfx_bind_record(int sfxId, int voiceIdx) {
    for (int i = 0; i < g_sfxBindN; i++)
        if (g_sfxBind[i].sfxId == sfxId) g_sfxBind[i].voiceIdx = -1;
    if (g_sfxBindN >= SH1_AUDIO_MAX_SFX_BIND) return;   /* the cap */
    g_sfxBind[g_sfxBindN].sfxId = sfxId;
    g_sfxBind[g_sfxBindN].voiceIdx = voiceIdx;
    g_sfxBind[g_sfxBindN].basePitch =
        (voiceIdx >= 0 && voiceIdx < g_voiceCount) ?
            (int)g_voices[voiceIdx].pitch : 0x1000;   /* the key-on latch */
    g_sfxBindN++;
}

/* W136-T3: Sd_SfxPlay's unconditional clear (sd_call.c:477-484) — the
 * prior list entries of the id drop EVEN on the NO_VALUE form (a dropped
 * key-on still unbinds the old voices: they keep sounding, untracked). */
static void sfx_bind_clear(int sfxId) {
    for (int i = 0; i < g_sfxBindN; i++)
        if (g_sfxBind[i].sfxId == sfxId) g_sfxBind[i].voiceIdx = -1;
}

/* W203-B: Sd_SfxAttributesUpdate (sd_call.c:502-592, 0x800463C0) — the
 * LIVE-voice attribute write, VERBATIM:
 *   - sfxId == Sfx_Base (1280) -> the silent return (the guard :511-514);
 *   - audioIdx = sfxId - Sfx_Base; volumeLeft = gSDVolConfig.volumeSe
 *     (=127) + g_Vab_InfoTable[audioIdx].volumeMin (:517);
 *   - the voice lookup: the g_Sd_AudioPlayingIdxList scan (:531-538) —
 *     the engine's loop takes the LAST hit; ABSENT -> the no-op RETURN
 *     (:540-543; the no-op-if-not-playing law; the radio loops' fixed
 *     22/23 ride the bind table the same way — spu24_bind covers them);
 *   - audioPitch = the key-on-latched base pitch + pitch*2 (:550);
 *   - convertedVol = volumeLeft - (volumeLeft*vol)/255 (:551-552 — the
 *     INVERTED attenuation: vol=255/Q8_CLAMPED(1.0) MUTE, vol=0 full);
 *   - Sd_SharedVolSet(L=R=convertedVol) (:554) + the stereo balance
 *     (:556-567) + the >=0 clamps (:577-585);
 *   - attr.volume = Sd_SeVolumeGet(L<<7) = Q7_MULT(L<<7, globalVolumeSe
 *     =127) = L*127 (the SPU register domain) — the PoC's mono form:
 *     ((L+R)*127)>>1, v->gain = mono/16383.0f (the established domain);
 *   - attr.pitch = audioPitch (mask 0x1F — the vol L/R + the pitch);
 *     v->pitch = audioPitch (the 0..0x3FFF register domain, the
 *     spu.cpp:1400 cap), v->rate = the key-on's own rate law.
 * The first caller: the UFO2 hum envelope (the W203-B sem_hum law in
 * sh1_dms.c — the remaining four drivers follow the same twin). */
int sh1_audio_sfx_attributes_update(int sfxId, int balance, int vol,
                                     int pitch) {
    if (g_disabled) return 0;
    if (sfxId == 1280) return 0;                    /* Sfx_Base :511-514 */
    int idx = sfxId - 1280;
    if (idx < 0 || idx >= 420) return 0;
    const Sh1VabInfoRow *row = &SH1_VAB_INFO[idx];
    /* the playing-list scan — the LAST binding wins (the engine's own
     * loop order); absent -> the no-op return (:531-538/:540-543) */
    int voiceIdx = -1, basePitch = 0x1000;
    for (int i = g_sfxBindN - 1; i >= 0; i--) {
        if (g_sfxBind[i].sfxId == sfxId && g_sfxBind[i].voiceIdx >= 0) {
            voiceIdx = g_sfxBind[i].voiceIdx;
            basePitch = g_sfxBind[i].basePitch;
            break;
        }
    }
    if (voiceIdx < 0 || voiceIdx >= g_voiceCount) return 0;
    Sh1AudioVoice *v = &g_voices[voiceIdx];
    int volumeLeft = 127 + row->volMin;             /* :517 */
    int audioPitch = basePitch + pitch * 2;          /* :550 */
    if (audioPitch < 0) audioPitch = 0;
    if (audioPitch > 0x3FFF) audioPitch = 0x3FFF;
    int convertedVol = volumeLeft - (volumeLeft * vol) / 255;   /* :551-552 */
    int volL = convertedVol, volR = convertedVol;    /* Sd_SharedVolSet */
    if (balance < 0)
        volR -= (convertedVol * (-balance)) >> 7;    /* :559-560 */
    else if (balance > 0)
        volL -= (convertedVol * balance) >> 7;       /* :564-565 */
    if (volL < 0) volL = 0;                          /* :577-585 */
    if (volR < 0) volR = 0;
    int mono = ((volL + volR) * 127) >> 1;           /* Sd_SeVolumeGet(L<<7) */
    if (mono > 0x3FFF) mono = 0x3FFF;
    v->gain = (float)mono / 16383.0f;
    v->pitch = (unsigned)audioPitch;
    v->rate = (int)((44100LL * (long long)(unsigned)audioPitch +
                     0x800LL) / 0x1000LL);
    LOG_DBG("[sfx] %d attributes: vol arg %d -> converted %d (L %d R %d)"
           ", gain %.3f, pitch %d (base %d + %d*2)\n",
           sfxId, vol, convertedVol, volL, volR, (double)v->gain,
           audioPitch, basePitch, pitch);
    return 1;
}

/* the row's loop verdict — the ripper's own classification (the decomp
 * play/stop evidence): a bed row of the same sfxId carrying loop:true
 * and no ONE-SHOT class is the LOOPED form (Sd_SfxStop stops it later);
 * everything else is the one-shot family (the W110-B verdict: the VAG
 * tail loop dies with the natural end — sh1_audio.c bed_rows_parse's
 * own law). */
static int sfx_loop_verdict(int sfxId) {
    for (int i = 0; i < g_bedCount; i++)
        if (g_bed[i].sfxId == sfxId) return g_bed[i].loopVerdict;
    return 0;
}

/* ---- the dispatch core: Sd_SfxPlay -> SdVoKeyOn -> SdUtKeyOnV ---- */
static int sfx_keyon_dispatch(int sfxId, int sdVol, int balance) {
    if (g_disabled) return -1;
    if (sfxId == 1280) {   /* Sfx_Base — NO_VALUE (sd_call.c:414-417) */
        LOG_DBG("[sfx] %d REJECT: Sfx_Base itself — NO_VALUE (sd_call.c:414-417)\n", sfxId);
        return -1;
    }
    int idx = sfxId - 1280;                       /* sd_call.c:419 */
    if (idx < 0 || idx >= 420) {
        /* the table's own domain: 420 rows (ids 1280..1699). The engine
         * would read past g_Vab_InfoTable — the port rejects. */
        LOG_DBG("[sfx] %d REJECT: id out of the 420-row g_Vab_InfoTable "
               "domain (1280..1699, sd_dat.c:815)\n", sfxId);
        return -1;
    }
    const Sh1VabInfoRow *row = &SH1_VAB_INFO[idx];
    int type = row->progType >> 8;                 /* sd_call.c:423 */
    int prog = row->progType & 0x7F;               /* sd_call.c:424 */
    int note = row->note;

    /* ---- the bank-in-scope law (see the section banner) ---- */
    Sh1VabBankDb bankView;
    const Sh1VabBankDb *bank = NULL;
    const char *bankTag = "";
    if (type == 2) {                                /* the ambient slot */
        if (g_vabRaw) {
            bankView.raw = g_vabRaw; bankView.size = g_vabRawSize;
            bankView.ps = g_vabPs; bankView.ts = g_vabTs; bankView.vs = g_vabVs;
            bankView.mvol = g_vabMvol; bankView.pan = g_vabRaw[0x19];
            bankView.fsize = g_vabFsize;
            bank = &bankView; bankTag = "ambient slot 2 (the room bank)";
        }
    } else if (type == 0) {                         /* the boot slot-0 */
        if (g_vabBase.raw) {
            bank = &g_vabBase; bankTag = "base slot 0 (BASE.VAB, the boot law)";
        } else if (g_vabRaw) {
            bankView.raw = g_vabRaw; bankView.size = g_vabRawSize;
            bankView.ps = g_vabPs; bankView.ts = g_vabTs; bankView.vs = g_vabVs;
            bankView.mvol = g_vabMvol; bankView.pan = g_vabRaw[0x19];
            bankView.fsize = g_vabFsize;
            bank = &bankView;
            bankTag = "ambient fallback (the ripper's cross-type law — "
                      "BASE.VAB not staged)";
        }
    } else if (type == 1 || type == 3) {
        LOG_DBG("[sfx] %d REJECT: the %s slot's bank is not loaded by the "
               "port (the %s VAB loads at %s — outside the port's bank "
               "scope; the engine's failed-task form)\n",
               sfxId, type == 1 ? "Weapon" : "MusicKeys",
               type == 1 ? "weapon" : "music-keys",
               type == 1 ? "equip (player_control.c:8470-8506)"
                         : "the KDT pairing (sd_call.c:1554-1573)");
        return -1;
    }
    if (!bank) {
        LOG_DBG("[sfx] %d REJECT: no VAB bank in scope for the row's type "
               "%d (the room carries no retained bank — the engine's "
               "failed-task form)\n", sfxId, type);
        return -1;
    }
    int vh = 0xA20 + bank->ps * 0x200;
    if (prog > 127 || 0x20 + prog * 16 + 5 > vh) {
        LOG_DBG("[sfx] %d REJECT: prog %d out of the bank's program table\n",
               sfxId, prog);
        return -1;
    }
    const unsigned char *pa = bank->raw + 0x20 + prog * 16;
    int tones = pa[0];                              /* ProgAtr.tones */
    if (tones <= 0) {
        LOG_DBG("[sfx] %d REJECT: program %d carries no tones in %s\n",
               sfxId, prog, bankTag);
        return -1;
    }

    /* ---- the Sd_SfxPlay volume law (sd_call.c:427-453) ---- */
    int targetVol = 127 + row->volMin;              /* volumeSe = Q7_CLAMPED(1.0) = 127 */
    targetVol -= (targetVol * sdVol) / 255;        /* :428 (the SD_Call form vol=0) */
    int volL = targetVol, volR = targetVol;        /* Sd_SharedVolSet :385-390 */
    if (balance < 0)      volR -= (volL * (-balance)) >> 7;   /* :437 */
    else if (balance > 0) volL -= (volL * balance) >> 7;      /* :441 */
    if (volL < 0) volL = 0;                        /* :446-453 */
    if (volR < 0) volR = 0;
    int voll = (volL * 127) >> 7;                  /* Sd_SeVolumeGet :1175-1178 */
    int volr = (volR * 127) >> 7;

    /* ---- W187-B F2: THE RADIO DIRECT-TONE FORMS (sd_call.c:455-470) ----
     * Sd_SfxPlay special-cases the two radio loops: the DIRECT
     * SdUtKeyOnV on the FIXED SPU voice — 22 for Sfx_RadioInterferenceLoop
     * (1321), 23 for Sfx_RadioStaticLoop (1322) — with tone = the row's
     * own audioVabIdx (NO tone-walk, no key-range gate but SdUtKeyOnV's
     * own re-gate), fine = 0 / 120 (the static's +120-cent pitch), note
     * = the row's noteIdx. The rows: 1321 { tone 3, prog 1, note 51,
     * volMin -100 }, 1322 { tone 4, prog 1, note 52, volMin -80 }
     * (sd_dat.c:1316-1317). The stop side already knows the reserved
     * voice (sh1_audio_sfx_stop_last = stop(1322) via 23, sd_call.c:
     * 653-656). SdUtKeyOnV's own law below: the DIRECT index
     * vag_atr[(prog*16)+tone] (smf_snd.c:1411), its two gates (:1413
     * vag==0 -> -1, :1418 the min/max re-read), the pre-keyoff rr_off
     * + key-off wait (:1420-1426), the VAG address law (:1428-1441),
     * the volume chain, and Note2Pitch(note, fine, center, shift)
     * (:1512) — fine is the NEW term (the generic SdVoKeyOn walk passes
     * pitch & 0xFF = 0, smf_snd.c:1291). */
    if (sfxId == 1321 || sfxId == 1322) {
        const int rvc  = (sfxId == 1321) ? 22 : 23;   /* the fixed voice */
        const int fine = (sfxId == 1321) ? 0 : 120;   /* :457/:467        */
        const unsigned char *szTab = bank->raw + 0x820 + bank->ps * 0x200;
        int nVagAtr = bank->ps * 16;
        int playI = prog * 16 + row->tone;            /* the DIRECT index */
        if (playI < 0 || playI >= nVagAtr) {
            LOG_DBG("[sfx] %d REJECT: the direct tone index %d past the "
                   "bank's vag_atr table\n", sfxId, row->tone);
            sfx_bind_clear(sfxId);
            return 0;
        }
        const unsigned char *atr = bank->raw + 0x820 + playI * 32;
        int vag = atr[22] | (atr[23] << 8);
        if (vag == 0) {                               /* :1413 -> -1 */
            LOG_DBG("[sfx] %d REJECT: SdUtKeyOnV's direct VAG 0 "
                   "(smf_snd.c:1413)\n", sfxId);
            sfx_bind_clear(sfxId);
            return 0;
        }
        if (atr[6] > note || atr[7] < note) {         /* :1418 -> NO_VALUE */
            LOG_DBG("[sfx] %d REJECT: SdUtKeyOnV's direct min/max re-gate "
                   "(smf_snd.c:1418 — the direct tone %d does not cover "
                   "note %d)\n", sfxId, row->tone, note);
            sfx_bind_clear(sfxId);
            return 0;
        }
        if (vag > 255) {
            LOG_DBG("[sfx] %d REJECT: the direct VAG %d out of the size "
                   "table's u16 domain\n", sfxId, vag);
            sfx_bind_clear(sfxId);
            return 0;
        }
        /* the VAG address law (smf_snd.c:1428-1441) */
        int vh = 0xA20 + bank->ps * 0x200;
        unsigned vagOff = 0;
        for (int i = 0; i < vag; i++)
            vagOff += (unsigned)(szTab[i * 2] | (szTab[i * 2 + 1] << 8));
        unsigned vagAddr = vagOff * 8;
        int vagLen = (szTab[vag * 2] | (szTab[vag * 2 + 1] << 8)) * 8;
        if ((long long)vagAddr + vagLen > (long long)bank->size - vh) {
            LOG_DBG("[sfx] %d REJECT: the direct VAG %d runs past the bank "
                   "body\n", sfxId, vag);
            sfx_bind_clear(sfxId);
            return 0;
        }
        /* the pre-keyoff on the FIXED voice (SdUtKeyOnV's rr_off + the
         * key-off wait, :1420-1426 — the steal block's own form) */
        if (g_spu24[rvc].poolIdx >= 0 && g_spu24[rvc].poolIdx < g_voiceCount) {
            Sh1AudioVoice *old = &g_voices[g_spu24[rvc].poolIdx];
            if (old->playing && !old->serialXa) {
                sh1_adsr_set_regs(&old->adsr, 0, 0);  /* rr_off's pair */
                old->playing = 0;                     /* the hard cut    */
                old->counter = 0;
            }
        }
        if (g_voiceCount >= SH1_AUDIO_VOICE_POOL) {
            LOG_ERR("sh1_audio: voice pool full (%d) — SFX %d dropped\n",
                    SH1_AUDIO_VOICE_POOL, sfxId);
            sfx_bind_clear(sfxId);
            return 0;
        }
        Sh1AudioVoice *v = &g_voices[g_voiceCount];
        memset(v, 0, sizeof(*v));
        if (!vag_bytes_decode(bank->raw + vh + vagAddr, vagLen, v)) {
            LOG_DBG("[sfx] %d REJECT: the direct VAG %d undecodable\n",
                   sfxId, vag);
            sfx_bind_clear(sfxId);
            return 0;
        }
        int mono = sfx_keyon_volume(bank, prog, atr, voll, volr);
        v->gain = (float)mono / 16383.0f;
        unsigned pitch = sh1_note2pitch(note, fine, atr[4], atr[5]);
        if (pitch > 0x3FFF) pitch = 0x3FFF;           /* spu.cpp:1400 */
        v->pitch = pitch;
        v->rate = (int)((44100LL * (long long)pitch + 0x800LL) / 0x1000LL);
        sh1_adsr_set_regs(&v->adsr,
                          atr[16] | (atr[17] << 8),
                          atr[18] | (atr[19] << 8));
        if (!sfx_loop_verdict(sfxId)) v->looping = 0;
        v->counter = 0;
        v->playing = 1;
        v->reverbOn = (atr[1] & 4) ? 1 : 0;           /* smf_snd.c:1520-1527 */
        sh1_adsr_key_on(&v->adsr);
        g_active = 1;
        sfx_bind_record(sfxId, g_voiceCount);
        spu24_bind(rvc, g_voiceCount, sfxId);          /* voiceIdx 22/23 */
        g_voiceCount++;
        LOG_DBG("[sfx] %d: the DIRECT radio form — SPU voice %d, tone %d "
               "(audioVabIdx), fine %d, note %d -> pitch 0x%X\n",
               sfxId, rvc, row->tone, fine, note, pitch);
        return 1;
    }

    /* ---- the compacted-c count (smf_snd.c:1240-1246) ---- */
    int c = 0;
    for (int pc = 0; pc < prog; pc++)
        if (bank->raw[0x20 + pc * 16] != 0) c++;

    /* ---- the tone walk (the ALL-TONES-IN-RANGE law, :1250-1257) ---- */
    const unsigned char *szTab = bank->raw + 0x820 + bank->ps * 0x200;
    int nVagAtr = bank->ps * 16;
    int loopVerdict = sfx_loop_verdict(sfxId);
    int fired = 0;
    int dropped = 0;   /* the 24-voice NO_VALUE form (smf_snd.c:1287-1290) */
    LOG_DBG("[sfx] %d fires (SdVoKeyOn: type %d prog %d note %d volMin %d, "
           "%s): walking the program's %d tone(s)%s\n",
           sfxId, type, prog, note, row->volMin, bankTag, tones,
           loopVerdict ? " [the LOOPED form — the bed-row verdict]" : "");
    for (int tone = 0; tone < tones; tone++) {
        /* the engine's positional gate: vag_atr[(c*16)+tone] (the
         * compacted index — smf_snd.c:1252) */
        int gateI = c * 16 + tone;
        if (gateI < 0 || gateI >= nVagAtr) continue;
        const unsigned char *gateAtr = bank->raw + 0x820 + gateI * 32;
        int gvag = gateAtr[22] | (gateAtr[23] << 8);
        int gmin = gateAtr[6], gmax = gateAtr[7];
        if (gvag == 0 || gmin > note || gmax < note) continue;   /* :1254 */
        /* SdUtKeyOnV's OWN direct form: vag_atr[(prog*16)+tone]
         * (smf_snd.c:1411 — the engine's two indices coincide on the
         * well-formed banks: all programs before the target carry tones,
         * c == prog; the quirk is ported verbatim)
         * W187-B F5: SdUtKeyOnV re-reads the DIRECT index and gates BOTH
         * vag == 0 (:1413 -> -1) AND note >= min && max >= note (:1418 ->
         * NO_VALUE) — on an ill-formed bank (an earlier program with
         * tones == 0, c != prog) a tone whose compacted-index atr passed
         * the walk's gate but whose direct-index atr rejects the note is
         * SKIPPED by the engine. The old comment claimed "verbatim" with
         * only the index arithmetic — the re-gate is now ported too. */
        int playI = prog * 16 + tone;
        if (playI < 0 || playI >= nVagAtr) continue;
        const unsigned char *atr = bank->raw + 0x820 + playI * 32;
        int vag = atr[22] | (atr[23] << 8);
        if (vag <= 0 || vag > 255) continue;
        if (atr[6] > note || atr[7] < note) continue;   /* :1418 */

        /* ---- the VAG address law (smf_snd.c:1428-1441) ---- */
        unsigned vagOff = 0;
        for (int i = 0; i < vag; i++)
            vagOff += (unsigned)(szTab[i * 2] | (szTab[i * 2 + 1] << 8));
        unsigned vagAddr = vagOff * 8;              /* :1439 */
        int vagLen = (szTab[vag * 2] | (szTab[vag * 2 + 1] << 8)) * 8;
        if ((long long)vagAddr + vagLen > (long long)bank->size - vh) {
            LOG_DBG("[sfx]   tone %d REJECT: VAG %d runs past the bank body\n",
                   tone, vag);
            continue;
        }

        /* ---- THE SPU VOICE-STEAL LAW (W136-T3, smf_snd.c:1259-1290) ----
         * SdVoKeyOn's own allocation, verbatim: pass 1 takes the first
         * hardware-off voice; pass 2 (the steal) takes the first voice
         * the driver no longer tracks; both fail -> the tone is dropped
         * outright (NO_VALUE — the engine never steals a tracked voice). */
        int vc = 0;
        while (spu24_busy(vc)) {                    /* :1259-1268 pass 1 */
            if (++vc > SH1_SPU_VOICE_COUNT - 1) { vc = -1; break; }
        }
        if (vc == -1) {
            vc = 0;
            while (g_spu24[vc].owner != 0) {        /* :1271-1285 pass 2 */
                if (++vc > SH1_SPU_VOICE_COUNT - 1) { vc = -1; break; }
            }
        }
        if (vc == -1) {
            /* :1287-1290 — SdUtKeyOnV never runs; Sd_SfxPlay's u8
             * voiceIdx = 0xFF >= SD_VOICE_COUNT -> NO_VALUE
             * (sd_call.c:488-496). The engine drops just THIS tone. */
            if (!g_spu24Printed) {
                g_spu24Printed = 1;
                LOG_ERR("sh1_audio: the 24-voice law held (all SPU "
                        "voices busy + tracked — later drops are silent, "
                        "smf_snd.c:1261-1290)\n");
            }
            LOG_DBG("[sfx]   tone %d DROP: no SPU voice — all 24 busy and "
                   "tracked, NO_VALUE (smf_snd.c:1261-1290 + "
                   "sd_call.c:488-496)\n", tone);
            dropped++;
            continue;
        }
        if (g_spu24[vc].poolIdx >= 0 && g_spu24[vc].poolIdx < g_voiceCount) {
            Sh1AudioVoice *old = &g_voices[g_spu24[vc].poolIdx];
            if (old->playing && !old->serialXa) {
                /* SdUtKeyOnV's pre-keyoff (smf_snd.c:1420-1426): rr_off
                 * (ADSR 0/0 + a_mode 5, smf_io.c:808-816) + SpuSetKey
                 * SPU_OFF until status 2/0 — the stolen voice's old sound
                 * is cut dead; the key-on then restarts the voice from
                 * envelope 0 (Voice::KeyOn, spu.cpp:972-988). */
                sh1_adsr_set_regs(&old->adsr, 0, 0);  /* rr_off's pair */
                old->playing = 0;                     /* the hard cut    */
                old->counter = 0;
                LOG_DBG("[sfx]   tone %d STEAL: SPU voice %d taken "
                       "(stat_16==0, smf_snd.c:1271-1285) — the old sound "
                       "cut (rr_off, smf_io.c:808-816 + the key-off wait, "
                       "smf_snd.c:1420-1426; the restart, spu.cpp:972-988)\n",
                       tone, vc);
            }
        }

        /* ---- the pool voice (the port's storage; the engine's SPU voice
         * vc above is the law's own slot — W104-F's pool bound remains
         * the player-side container) ---- */
        if (g_voiceCount >= SH1_AUDIO_VOICE_POOL) {
            LOG_ERR("sh1_audio: voice pool full (%d) — SFX %d "
                    "tone %d dropped\n", SH1_AUDIO_VOICE_POOL, sfxId, tone);
            continue;      /* the port's own storage bound — the engine's
                             * 24-voice law above is the accurate gate */
        }
        Sh1AudioVoice *v = &g_voices[g_voiceCount];
        memset(v, 0, sizeof(*v));
        if (!vag_bytes_decode(bank->raw + vh + vagAddr, vagLen, v)) {
            LOG_DBG("[sfx]   tone %d REJECT: VAG %d undecodable (%d B)\n",
                   tone, vag, vagLen);
            continue;
        }
        /* the SdUtKeyOnV attr writes (:1435-1512) */
        int mono = sfx_keyon_volume(bank, prog, atr, voll, volr);
        v->gain = (float)mono / 16383.0f;           /* the register/FS domain */
        unsigned pitch = sh1_note2pitch(note, 0, atr[4], atr[5]);
        if (pitch > 0x3FFF) pitch = 0x3FFF;         /* spu.cpp:1400 */
        v->pitch = pitch;
        v->rate = (int)((44100LL * (long long)pitch + 0x800LL) / 0x1000LL);
        sh1_adsr_set_regs(&v->adsr,
                          atr[16] | (atr[17] << 8),
                          atr[18] | (atr[19] << 8));
        if (!loopVerdict) v->looping = 0;           /* the W110-B one-shot */
        v->counter = 0;                             /* spu.cpp:975 */
        v->playing = 1;
        v->reverbOn = (atr[1] & 4) ? 1 : 0;         /* VagAtr.mode & (1<<2)
                                                     * — SpuSetReverbVoice
                                                     * (smf_snd.c:1520-1527) */
        sh1_adsr_key_on(&v->adsr);                  /* spu.cpp:986 */
        g_active = 1;
        sfx_bind_record(sfxId, g_voiceCount);
        spu24_bind(vc, g_voiceCount, sfxId);          /* smf_port bind :1456-1467 */
        g_voiceCount++;
        fired++;
        LOG_DBG("[sfx]   tone %d: VAG %d @ vh+%u len %d -> %d frames, "
               "pitch 0x%X, gain %.3f, adsr 0x%X/0x%X, loop %d, "
               "spu %d, rev %d\n",
               tone, vag, vagAddr, vagLen, v->frames, v->pitch,
               (double)v->gain, v->adsr.adsr1, v->adsr.adsr2, v->looping,
               vc, v->reverbOn);
    }
    if (!fired && !dropped)
        LOG_DBG("[sfx] %d REJECT: no tone of program %d covers note %d "
               "in %s (the key-range gate, smf_snd.c:1254)\n",
               sfxId, prog, note, bankTag);
    else if (!fired) {
        sfx_bind_clear(sfxId);   /* the unconditional clear, sd_call.c:477-484 */
        LOG_DBG("[sfx] %d: 0 voice(s) fired, %d tone(s) dropped — NO_VALUE "
               "(the 24-voice law, smf_snd.c:1261-1290; Sd_SfxPlay returns "
               "NO_VALUE, sd_call.c:488-499)\n", sfxId, dropped);
    }
    else
        LOG_DBG("[sfx] %d: %d voice(s) fired (Sd_SfxPlay sd_call.c:406-500; "
               "SdVoKeyOn's 24-voice law, smf_snd.c:1259-1290%s)\n", sfxId,
               fired, dropped ? "; the drop form" : "");
    return fired;
}

/* ---- the public surface (the Sd_Sfx* family) ---- */
/* sh1_audio_sfx_play: SD_Call's own form — sdVol is Sd_SfxPlay's q0_8
 * THIRD arg (the SUBTRACTED attenuation: 0 = full volume, 255 = silent;
 * SD_Call dispatches vol = Q7(0) = 0, sd_call.c:124), balance the q0_7
 * stereo arg. Returns the voices fired (the engine returns the voice
 * index — the port fires every in-range tone). */
int sh1_audio_sfx_play(int sfxId, int sdVol, int balance) {
    return sfx_keyon_dispatch(sfxId, sdVol, balance);
}

/* the positional form — Sfx_WithFlagsPlay (sfx.c:151-204): the 2^-x
 * distance attenuation (Sfx_DistanceAttenuatedVolumeGet, sfx.c:98-149)
 * then the ~adjVol u8 complement into Sd_SfxPlay's subtraction arg
 * (sfx.c:202). volQ8 is the source volume in the engine's loudness
 * domain (255 = 1.0). The PoC's listener is the camera (no player
 * chara) so the engine's camera-to-player term collapses to its own
 * >= 1.0 clamp (sfx.c:116-119); the source term carries the law. */
static const int SH1_SFX_POW2NEG[33] = { 4096, 4045, 3922, 3838, 3756, 3675, 3596, 3519, 3443, 3370, 3298, 3227, 3158, 3090, 3024, 2959, 2896, 2834, 2773, 2714, 2655, 2598, 2543, 2488, 2435, 2383, 2332, 2282, 2233, 2185, 2138, 2092, 2048 };
/* W187-B F1: the decomp's g_Sfx_Pow2NegFracTable is Q12()-built —
 * TO_FIXED truncates toward zero (fixed_point.h:30-31) — so the three
 * entries whose product carries a fractional part > 0.5 truncate DOWN:
 * Q12(0.788f) = 3227 (3227.65), Q12(0.621f) = 2543 (2543.62),
 * Q12(0.582f) = 2383 (2383.87) at indices 11/22/25. The old values
 * (3228/2544/2384) were ROUND-to-nearest — the PS1 compiler truncates.
 * The float32 domain matters: 0.788f = 0.78799998760223388671875, so
 * x*4096 = 3227.6479 -> 3227 (verified: every OTHER entry truncates to
 * the carried value — the full 33-entry recomputation differs at
 * exactly these three). */

static int sfx_pow2neg(int xQ12) {
    /* Math_Pow2Neg (sfx.c:29-79) — verbatim, with the negative-shift
     * carried in 64 bits (the engine's s32 << is UB at the extremes;
     * the clamp law below owns the result either way) */
    int fracPart = xQ12 & 0xFFF;                    /* Q12_FRACT */
    int intPart = xQ12 >> 12;                      /* FP_FROM */
    if (intPart >= 12) return 0;                   /* :41-44 */
    if (intPart < -20) return 0x7FFFFFFF;           /* :45-48 */
    int alpha = (xQ12 & 0x7F) << 5;                /* :50 — the engine's
                                                    * own mixed-domain quirk
                                                    * (alpha from the RAW
                                                    * word's low bits) */
    int idx = fracPart >> 7;                       /* :51 */
    if (idx < 0) idx = 0;
    if (idx > 31) idx = 31;
    long long tableVal = SH1_SFX_POW2NEG[idx];
    if (intPart > 0) tableVal >>= intPart;
    else if (intPart < 0) tableVal <<= -intPart;
    if (alpha != 0) {
        long long nextVal = SH1_SFX_POW2NEG[idx + 1 <= 32 ? idx + 1 : 32];
        if (intPart > 0) nextVal >>= intPart;
        else if (intPart < 0) nextVal <<= -intPart;
        tableVal = ((tableVal * (4096 - alpha)) >> 12) +
                   ((nextVal * alpha) >> 12);       /* Q12_MULT_PRECISE :75 */
    }
    return (int)tableVal;
}

static int sfx_pow2neg_clamped(int xQ12) {
    int v = sfx_pow2neg(xQ12);                     /* sfx.c:81-96 */
    if (v > 4 * 4096) v = 4 * 4096;                /* Q12(4.0) */
    else if (v < 0) v = 0;
    return v;
}

/* ==================================================================== */
/* W136-T3: THE PAN-BY-ANGLE LAW — Vc_StereoBalanceGet, verbatim           */
/* (src/bodyprog/view/vc_util.c:361-388, 0x80040A64):                     */
/*                                                                        */
/*   q0_7 Vc_StereoBalanceGet(const VECTOR3* soundPos)                    */
/*   {   if (g_GameWork.config.soundType) return 0;   // mono config      */
/*       vwGetViewPosition(&camPos);                                      */
/*       offset.vx = Q12_TO_Q6(soundPos->vx - camPos.vx);   // >> 6       */
/*       offset.vy = Q12_TO_Q6(soundPos->vy - camPos.vy);                 */
/*       offset.vz = Q12_TO_Q6(soundPos->vz - camPos.vz);                 */
/*       VectorNormal(&offset, &dir);        // the GTE unit form,        */
/*                                            4096 = 1.0 (Q19.12)        */
/*       Vw_CoordHierarchyMatrixCompute(vwGetViewCoord(), &viewMat);      */
/*       dot     = Math_MultiplyMatrix(viewMat, dir);                     */
/*       balance = CLAMP(dot, -127, 127);                                  */
/*       return balance; }                                                 */
/*                                                                        */
/* Math_MultiplyMatrix (include/bodyprog/math/math.h:137-140) — the dot   */
/* of the matrix's FIRST COLUMN with the vector, >> 17:                   */
/*   (m[0][0]*vx + m[1][0]*vy + m[2][0]*vz) >> 17                        */
/* With the Q12 unit dir (|v| = 4096) and the Q12 rotation entries        */
/* (4096 = 1.0), perfect alignment gives (4096*4096)>>17 = 128 — the      */
/* CLAMP(-127, 127) domain closes exactly. The view matrix's first        */
/* column is the camera's RIGHT axis (Vw_CoordHierarchyMatrixCompute of   */
/* the VIEW coordinate — the vwSetViewInfoDirectMatrix product,           */
/* vc_util.c:335); balance > 0 attenuates the LEFT channel in             */
/* Sd_SfxPlay (sd_call.c:441) — the sound appears on the right.            */
/*                                                                        */
/* THE LISTENER BASIS: the port's fire sites carry the camera-relative     */
/* offset, so the law needs only the view matrix's first column. The      */
/* audio module holds it as a Q12 triple (4096 = 1.0); no camera staged   */
/* => the mono default (balance 0 — the engine's own mono form is the     */
/* config gate at vc_util.c:371-374). Since W171 the camera side stages   */
/* it every tick at the engine's own push point (vc_set_data_to_vw_       */
/* system, sh1_vcam.c — vc_main.c:2904/:2926/:2930; the W80 cutscene       */
/* compose twin in sh1_playback_selfview.c), so production fires pan;     */
/* the FOGPOC_SFXVIEW knob below remains the test override.               */
/* ==================================================================== */
static int g_sfxViewCol[3] = {0, 0, 0};   /* the view-matrix first column,
                                           * Q12; {0,0,0} = not staged */

void sh1_audio_sfx_listener_view(double colX, double colY, double colZ) {
    /* the future camera wiring point (the vcam/render side hands the
     * audio module the view matrix's first column; normalizing here
     * keeps the caller's float domain honest) */
    double m = sqrt(colX * colX + colY * colY + colZ * colZ);
    if (m < 1e-12) { g_sfxViewCol[0] = g_sfxViewCol[1] = g_sfxViewCol[2] = 0; return; }
    g_sfxViewCol[0] = (int)(colX / m * 4096.0 + (colX >= 0 ? 0.5 : -0.5));
    g_sfxViewCol[1] = (int)(colY / m * 4096.0 + (colY >= 0 ? 0.5 : -0.5));
    g_sfxViewCol[2] = (int)(colZ / m * 4096.0 + (colZ >= 0 ? 0.5 : -0.5));
}

static int sfx_stereo_balance_get(double dx, double dy, double dz) {
    /* Vc_StereoBalanceGet (vc_util.c:361-388) — the camera-relative
     * direction (the listener-relative offset the fire sites carry) */
    if (g_sfxViewCol[0] == 0 && g_sfxViewCol[1] == 0 &&
        g_sfxViewCol[2] == 0)
        return 0;                    /* no basis staged — the mono default
                                       * (vc_util.c:371-374's own form) */
    /* the engine's Q12_TO_Q6 shift (:378-380) then VectorNormal — the
     * GTE unit vector, 4096 = 1.0 (the Q6 scale cancels in the
     * normalize). W187-B F7: the integer form below ROUNDs half-away
     * from zero where the engine's >>6 FLOORS (the inputs are doubles,
     * not the engine's integer Q12) — a <=1-Q6-unit stand-in per axis
     * before the normalize, plus the sqrt-based stand-in for the GTE's
     * own lookup normalizer; both documented divergences of the
     * no-GTE-path listener form */
    long long ox = (long long)(dx * 64.0 + (dx >= 0 ? 0.5 : -0.5));
    long long oy = (long long)(dy * 64.0 + (dy >= 0 ? 0.5 : -0.5));
    long long oz = (long long)(dz * 64.0 + (dz >= 0 ? 0.5 : -0.5));
    long long mag2 = ox * ox + oy * oy + oz * oz;
    if (mag2 <= 0) return 0;         /* the zero offset: centered */
    long long mag = (long long)(sqrt((double)mag2) + 0.5);
    if (mag == 0) return 0;
    /* the unit vector in Q12 (VectorNormal's own domain) */
    int vx = (int)(ox * 4096 / mag);
    int vy = (int)(oy * 4096 / mag);
    int vz = (int)(oz * 4096 / mag);
    /* Math_MultiplyMatrix (math.h:137-140): the first-column dot, >> 17 */
    int dot = (int)((((long long)g_sfxViewCol[0] * vx) +
                     ((long long)g_sfxViewCol[1] * vy) +
                     ((long long)g_sfxViewCol[2] * vz)) >> 17);
    if (dot > 127) dot = 127;        /* CLAMP(dot, -127, 127) :386 */
    if (dot < -127) dot = -127;
    return dot;
}

int sh1_audio_sfx_play_at(int sfxId, int volQ8, double x, double y,
                           double z) {
    if (volQ8 < 0) volQ8 = 0;                      /* sfx.c:172-179 */
    if (volQ8 > 255) volQ8 = 255;
    int camAtten = 4096;   /* the listener == the camera: the engine's own
                            * clamp law (sfx.c:116-119) caps the
                            * camera-to-player curve at Q12(1.0) */
    long long dQ12 = (long long)(sqrt(x * x + y * y + z * z) * 4096.0 + 0.5);
    int srcAtten = sfx_pow2neg_clamped(
        (int)((dQ12 - 6 * 4096) / 4));             /* sfx.c:124-126 */
    long long adjVol = (camAtten * (long long)srcAtten) >> 12;  /* :128 */
    if (adjVol > 32 * 256) adjVol = 32 * 256;      /* :129-132 (Q8(32)) */
    else if (adjVol < 0) adjVol = 0;
    adjVol = (volQ8 * adjVol) >> 12;               /* :138 */
    if (adjVol > 255) adjVol = 255;                 /* :139-146 */
    else if (adjVol < 0) adjVol = 0;
    int sdVol = (int)(255 - adjVol);                /* ~adjVol through the
                                                     * q0_8 u8 param (sfx.c:202) */
    /* W136-T3: the pan-by-angle law — Vc_StereoBalanceGet(pos)
     * (sfx.c:168 -> vc_util.c:361-388) feeds Sd_SfxPlay's balance arg
     * (sfx.c:202); the form below carries the full engine law (the
     * normalize + the view-matrix first-column dot + CLAMP(-127,127)). */
    int balance = sfx_stereo_balance_get(x, y, z);
    return sfx_keyon_dispatch(sfxId, sdVol, balance);
}

/* W155: Sfx_WithFlagsPlay(sfxId, &pos, vol, flags) — src/bodyprog/sound/
 * sfx.c:151-204, in the cutscene's own domain (the source position is a
 * literal Q12_VECTOR3, and the two listeners are the cutscene's player
 * and camera). The engine's law, VERBATIM:
 *
 *   Sfx_DistanceAttenuatedVolumeGet (sfx.c:98-149):
 *     vwGetViewPosition(&g_Sfx_CameraPosition);
 *     g_Sfx_PlayerPosition = &PLAYER_CHARA().position;
 *     offset = camPos - playerPos;
 *     camDistAtten = Math_Pow2NegClamped((Sqrt12(|offset|^2) - Q12(2.5f)) / 10);
 *     if (camDistAtten > Q12(1.0f)) camDistAtten = Q12(1.0f);      // :116-119
 *     offset = playerPos - pos;
 *     srcDistAtten = Math_Pow2NegClamped((Sqrt12(|offset|^2) - Q12(6.0f)) / 4);
 *     adjVol = Q12_MULT_PRECISE(camDistAtten, srcDistAtten);
 *     if (adjVol > Q8(32.0f)) adjVol = Q8(32.0f); else if (adjVol < 0) 0;
 *     adjVol = Q12_MULT_PRECISE(vol, adjVol);
 *     if (adjVol > Q8_CLAMPED(1.0f)) ... ; if (adjVol < 0) 0;
 *
 *   Sfx_WithFlagsAndPitchPlay (sfx.c:156-204):
 *     balance = (flags & SfxFlag_Mono || g_GameWork.config.soundType)
 *             ? Q7(0.0f) : Vc_StereoBalanceGet(pos);              // :158-166
 *     vol = CLAMP(vol, Q8_CLAMPED(0.0f), Q8_CLAMPED(1.0f));       // :168-176
 *     adjVol = (flags & SfxFlag_NoDistAtten) ? vol
 *            : Sfx_DistanceAttenuatedVolumeGet(pos, vol);         // :178-185
 *     if (adjVol > Q8_CLAMPED(1.0f)) adjVol = Q8_CLAMPED(1.0f);   // :187-191
 *     Sd_SfxPlay(sfxId, balance, ~adjVol);                        // :201-203
 *
 * The two listeners DIFFER (source-to-player for the attenuation,
 * source-to-camera for the balance), so the source position alone is not
 * enough — the caller passes all three. */
int sh1_audio_sfx_play_at_world(int sfxId, int volQ8,
                                double sx, double sy, double sz,
                                double px, double py, double pz,
                                double cx, double cy, double cz,
                                int flags) {
    /* the volume clamp (sfx.c:171-179): Q8_CLAMPED(0.0f) .. Q8_CLAMPED(1.0f) */
    if (volQ8 < 0) volQ8 = 0;
    if (volQ8 > 255) volQ8 = 255;
    long long adjVol;
    if (flags & 2) {                       /* SfxFlag_NoDistAtten (sfx.c:181) */
        adjVol = volQ8;
    } else {
        /* the camera-to-player curve (sfx.c:106-119) */
        double cdx = cx - px, cdy = cy - py, cdz = cz - pz;
        long long camD = (long long)(sqrt(cdx * cdx + cdy * cdy + cdz * cdz)
                                     * 4096.0 + 0.5);
        int camAtten = sfx_pow2neg_clamped((int)((camD - 10240) / 10));
        if (camAtten > 4096) camAtten = 4096;      /* :116-119 */
        /* the source-to-player curve (sfx.c:122-126) */
        double sdx = px - sx, sdy = py - sy, sdz = pz - sz;
        long long srcD = (long long)(sqrt(sdx * sdx + sdy * sdy + sdz * sdz)
                                     * 4096.0 + 0.5);
        int srcAtten = sfx_pow2neg_clamped((int)((srcD - 6 * 4096) / 4));
        adjVol = ((long long)camAtten * srcAtten) >> 12;   /* :128 */
        if (adjVol > 32 * 256) adjVol = 32 * 256;          /* :129-132 */
        else if (adjVol < 0) adjVol = 0;
        adjVol = ((long long)volQ8 * adjVol) >> 12;        /* :138 */
        if (adjVol > 255) adjVol = 255;                    /* :139-146 */
        else if (adjVol < 0) adjVol = 0;
    }
    /* the final clamp (sfx.c:190-193) */
    if (adjVol > 255) adjVol = 255;
    /* the balance (sfx.c:161-169): Mono (or the mono soundType) -> 0 */
    int balance = 0;
    if (!(flags & 1)) {                     /* SfxFlag_Mono */
        balance = sfx_stereo_balance_get(sx - cx, sy - cy, sz - cz);
    }
    return sfx_keyon_dispatch(sfxId, (int)(255 - adjVol), balance);
}

/* ==================================================================== */
/* W197/FOOTSTEP: Sfx_WithPitchPlay (sfx.c:206-238) -> Sd_SfxWithPitch */
/* Play (sd_call.c:594-651) — the Npc_FootstepSoundPlay family's own    */
/* dispatch.  The engine law, VERBATIM:                                  */
/*                                                                      */
/*   Sfx_WithPitchPlay(sfxId, pos, vol, pitch) (sfx.c:206-238):         */
/*     balance = g_GameWork.config.soundType ? 0                        */
/*             : Vc_StereoBalanceGet(pos);            // :212-219       */
/*     vol = CLAMP(vol, Q8_CLAMPED(0.0), Q8_CLAMPED(1.0)); // :222-229  */
/*     volCpy = Sfx_DistanceAttenuatedVolumeGet(pos, vol); // :231      */
/*     if (volCpy > Q8_CLAMPED(1.0f)) volCpy = Q8_CLAMPED(1.0f);        */
/*     Sd_SfxWithPitchPlay(sfxId, balance, ~volCpy, pitch); // :237     */
/*                                                                      */
/*   Sd_SfxWithPitchPlay (sd_call.c:594-651):                           */
/*     audioIdx = sfxId - Sfx_Base;                                     */
/*     toneIdx  = g_Vab_InfoTable[audioIdx].audioVabIdx;  // DIRECT     */
/*     noteIdx  = g_Vab_InfoTable[audioIdx].noteIdx                      */
/*              + (s8)((pitch * 5) / 127);             // :609           */
/*     pitchCents = pitch > 0 ? ABS(pitch*5) % 127                      */
/*                : 127 - (ABS(pitch*5) % 127);        // :611-618       */
/*     volMin = volumeSe(127) + volumeMin;                              */
/*     volumeLeft = volMin - (volMin * vol) / 255;    // :620-622        */
/*     Sd_SharedVolSet (L=R); the Q7_MULT balance (:631-636); the       */
/*     clamps (:640-647); then SdUtKeyOn(type, prog, tone, note,        */
/*     fine, Sd_SeVolumeGet(L), Sd_SeVolumeGet(R))     // :649-650       */
/*                                                                      */
/*   SdUtKeyOn (smf_snd.c:1539-1581) = the 2-pass voice allocation      */
/*   (pass 1 the first hardware-off voice, pass 2 the first driver-     */
/*   free — SdVoKeyOn's own law) then SdUtKeyOnV(voice, ...) with the   */
/*   DIRECT index vag_atr[(prog*16)+tone] (:1411), the vag==0 gate      */
/*   (:1413), the min/max note re-gate (:1418), the VAG address law     */
/*   (:1428-1441) and Note2Pitch(note, fine, center, shift) (:1512).    */
/* ==================================================================== */
static int sfx_pitch_keyon_dispatch(int sfxId, int sdVol, int balance,
                                    int pitch) {
    if (g_disabled) return -1;
    if (sfxId == 1280) {   /* Sfx_Base — NO_VALUE (sd_call.c:600-603) */
        LOG_DBG("[sfx] %d REJECT: Sfx_Base itself — the pitch form "
               "(sd_call.c:600-603)\n", sfxId);
        return -1;
    }
    int idx = sfxId - 1280;                       /* sd_call.c:605 */
    if (idx < 0 || idx >= 420) {
        LOG_DBG("[sfx] %d REJECT: id out of the 420-row g_Vab_InfoTable "
               "domain (the pitch form)\n", sfxId);
        return -1;
    }
    const Sh1VabInfoRow *row = &SH1_VAB_INFO[idx];
    int type = row->progType >> 8;                /* sd_call.c:606 */
    int prog = row->progType & 0xFF;              /* sd_call.c:607 — the
                                                  * VERBATIM 0xFF form (a
                                                  * prog >= 128 row then
                                                  * falls to SdUtKeyOnV's
                                                  * own >= 0x80 gate below,
                                                  * exactly as the engine;
                                                  * no real row carries it —
                                                  * max prog of the 420 rows
                                                  * is 4) */
    int tone = row->tone;                         /* the DIRECT tone :608 */
    /* the note + fine law (:609-618) — (s8) TRUNCATES toward zero */
    int note = row->note + (int)((signed char)((pitch * 5) / 127));
    int p5 = pitch > 0 ? (pitch * 5) : -(pitch * 5);
    int fine = pitch > 0 ? (p5 % 127) : (127 - (p5 % 127));
    /* SdUtKeyOnV's own domain gate (:1392-1395) */
    if (tone >= 0x10 || prog >= 0x80 || note >= 0x80 || note < 0) {
        LOG_DBG("[sfx] %d REJECT: the pitch form's SdUtKeyOnV domain "
               "gate (tone %d prog %d note %d — smf_snd.c:1392)\n",
               sfxId, tone, prog, note);
        return -1;
    }
    /* the bank-in-scope law (the same class as sfx_keyon_dispatch) */
    Sh1VabBankDb bankView;
    const Sh1VabBankDb *bank = NULL;
    const char *bankTag = "";
    if (type == 2) {
        if (g_vabRaw) {
            bankView.raw = g_vabRaw; bankView.size = g_vabRawSize;
            bankView.ps = g_vabPs; bankView.ts = g_vabTs; bankView.vs = g_vabVs;
            bankView.mvol = g_vabMvol; bankView.pan = g_vabRaw[0x19];
            bankView.fsize = g_vabFsize;
            bank = &bankView; bankTag = "ambient slot 2 (the room bank)";
        }
    } else if (type == 0) {
        if (g_vabBase.raw) {
            bank = &g_vabBase; bankTag = "base slot 0 (BASE.VAB)";
        } else if (g_vabRaw) {
            bankView.raw = g_vabRaw; bankView.size = g_vabRawSize;
            bankView.ps = g_vabPs; bankView.ts = g_vabTs; bankView.vs = g_vabVs;
            bankView.mvol = g_vabMvol; bankView.pan = g_vabRaw[0x19];
            bankView.fsize = g_vabFsize;
            bank = &bankView;
            bankTag = "ambient fallback (the ripper's cross-type law)";
        }
    } else if (type == 1 || type == 3) {
        LOG_DBG("[sfx] %d REJECT: the %s slot's bank is not loaded by "
               "the port (the pitch form)\n", sfxId,
               type == 1 ? "Weapon" : "MusicKeys");
        return -1;
    }
    if (!bank) {
        LOG_DBG("[sfx] %d REJECT: no VAB bank in scope for the row's "
               "type %d (the pitch form)\n", sfxId, type);
        return -1;
    }
    int vh = 0xA20 + bank->ps * 0x200;
    if (prog > 127 || 0x20 + prog * 16 + 5 > vh) {
        LOG_DBG("[sfx] %d REJECT: prog %d out of the bank's program "
               "table (the pitch form)\n", sfxId, prog);
        return -1;
    }
    /* Sd_SfxWithPitchPlay's volume chain (sd_call.c:620-647): the
     * SUBTRACTED attenuation form (the ~adjVol complement), then the
     * Q7_MULT stereo balance, the Q7(0) clamps */
    int volMin = 127 + row->volMin;               /* :620 */
    int volL = volMin - (volMin * sdVol) / 255;   /* :622 */
    int volR = volL;                              /* Sd_SharedVolSet :624 */
    if (balance < 0)      volR -= (volL * (-balance)) >> 7;  /* Q7_MULT :631 */
    else if (balance > 0) volL -= (volL * balance) >> 7;     /* Q7_MULT :635 */
    if (volL < 0) volL = 0;                       /* :640-643 */
    if (volR < 0) volR = 0;
    int voll = (volL * 127) >> 7;                 /* Sd_SeVolumeGet */
    int volr = (volR * 127) >> 7;
    /* SdUtKeyOnV's direct-index gates (:1411-1418) */
    const unsigned char *szTab = bank->raw + 0x820 + bank->ps * 0x200;
    int nVagAtr = bank->ps * 16;
    int playI = prog * 16 + tone;                 /* the DIRECT index */
    if (playI < 0 || playI >= nVagAtr) {
        LOG_DBG("[sfx] %d REJECT: the direct tone index %d past the "
               "bank's vag_atr table (the pitch form)\n", sfxId, tone);
        return -1;
    }
    const unsigned char *atr = bank->raw + 0x820 + playI * 32;
    int vag = atr[22] | (atr[23] << 8);
    if (vag == 0) {                               /* :1413 -> -1 */
        LOG_DBG("[sfx] %d REJECT: SdUtKeyOnV's direct VAG 0 (the pitch "
               "form, smf_snd.c:1413)\n", sfxId);
        return -1;
    }
    if (atr[6] > note || atr[7] < note) {         /* :1418 -> NO_VALUE */
        LOG_DBG("[sfx] %d REJECT: the pitch form's min/max re-gate "
               "(tone %d does not cover note %d — smf_snd.c:1418)\n",
               sfxId, tone, note);
        return -1;
    }
    if (vag > 255) {
        LOG_DBG("[sfx] %d REJECT: the direct VAG %d out of the size "
               "table's u16 domain (the pitch form)\n", sfxId, vag);
        return -1;
    }
    /* the VAG address law (smf_snd.c:1428-1441) */
    unsigned vagOff = 0;
    for (int i = 0; i < vag; i++)
        vagOff += (unsigned)(szTab[i * 2] | (szTab[i * 2 + 1] << 8));
    unsigned vagAddr = vagOff * 8;
    int vagLen = (szTab[vag * 2] | (szTab[vag * 2 + 1] << 8)) * 8;
    if ((long long)vagAddr + vagLen > (long long)bank->size - vh) {
        LOG_DBG("[sfx] %d REJECT: the direct VAG %d runs past the bank "
               "body (the pitch form)\n", sfxId, vag);
        return -1;
    }
    /* SdUtKeyOn's 2-pass allocation (smf_snd.c:1544-1572) — the same
     * law as SdVoKeyOn's (the port's spu24 twin) */
    int vc = 0;
    while (spu24_busy(vc)) {
        if (++vc > SH1_SPU_VOICE_COUNT - 1) { vc = -1; break; }
    }
    if (vc == -1) {
        vc = 0;
        while (g_spu24[vc].owner != 0) {
            if (++vc > SH1_SPU_VOICE_COUNT - 1) { vc = -1; break; }
        }
    }
    if (vc == -1) {
        LOG_DBG("[sfx] %d REJECT: the 24-voice law held (the pitch "
               "form, smf_snd.c:1550-1572)\n", sfxId);
        return -1;
    }
    /* the pre-keyoff on the taken voice (SdUtKeyOnV :1420-1426) */
    if (g_spu24[vc].poolIdx >= 0 && g_spu24[vc].poolIdx < g_voiceCount) {
        Sh1AudioVoice *old = &g_voices[g_spu24[vc].poolIdx];
        if (old->playing && !old->serialXa) {
            sh1_adsr_set_regs(&old->adsr, 0, 0);  /* rr_off's pair */
            old->playing = 0;                     /* the hard cut    */
            old->counter = 0;
        }
    }
    if (g_voiceCount >= SH1_AUDIO_VOICE_POOL) {
        LOG_ERR("sh1_audio: voice pool full (%d) — SFX %d dropped "
                "(the pitch form)\n", SH1_AUDIO_VOICE_POOL, sfxId);
        return -1;
    }
    Sh1AudioVoice *v = &g_voices[g_voiceCount];
    memset(v, 0, sizeof(*v));
    if (!vag_bytes_decode(bank->raw + vh + vagAddr, vagLen, v)) {
        LOG_DBG("[sfx] %d REJECT: the direct VAG %d undecodable (the "
               "pitch form)\n", sfxId, vag);
        return -1;
    }
    int mono = sfx_keyon_volume(bank, prog, atr, voll, volr);
    v->gain = (float)mono / 16383.0f;
    unsigned pitchReg = sh1_note2pitch(note, fine, atr[4], atr[5]);
    if (pitchReg > 0x3FFF) pitchReg = 0x3FFF;     /* spu.cpp:1400 */
    v->pitch = pitchReg;
    v->rate = (int)((44100LL * (long long)pitchReg + 0x800LL) / 0x1000LL);
    sh1_adsr_set_regs(&v->adsr,
                      atr[16] | (atr[17] << 8),
                      atr[18] | (atr[19] << 8));
    if (!sfx_loop_verdict(sfxId)) v->looping = 0;
    v->counter = 0;
    v->playing = 1;
    v->reverbOn = (atr[1] & 4) ? 1 : 0;           /* smf_snd.c:1520-1527 */
    sh1_adsr_key_on(&v->adsr);
    g_active = 1;
    sfx_bind_record(sfxId, g_voiceCount);
    spu24_bind(vc, g_voiceCount, sfxId);
    g_voiceCount++;
    LOG_DBG("[sfx] %d: the PITCH form — SPU voice %d, tone %d (direct), "
           "note %d + fine %d (pitch %d) -> pitch reg 0x%X, %s\n",
           sfxId, vc, tone, note, fine, pitch, pitchReg, bankTag);
    return 1;
}

/* W197/FOOTSTEP: Sfx_WithPitchPlay in the cutscene's own domain — the
 * same dual-listener attenuation + pan laws as sh1_audio_sfx_play_at_
 * world (Sfx_DistanceAttenuatedVolumeGet sfx.c:98-149; Vc_StereoBalance-
 * Get sfx.c:218), then the Sd_SfxWithPitchPlay dispatch above.  The
 * ~volCpy u8 complement rides sdVol (255 - adjVol) exactly as the
 * WithFlags twin. */
int sh1_audio_sfx_pitch_play_at_world(int sfxId, int volQ8,
                                      double sx, double sy, double sz,
                                      double px, double py, double pz,
                                      double cx, double cy, double cz,
                                      int pitch) {
    if (volQ8 < 0) volQ8 = 0;                      /* sfx.c:222-229 */
    if (volQ8 > 255) volQ8 = 255;
    /* the camera-to-player curve (sfx.c:106-119) */
    double cdx = cx - px, cdy = cy - py, cdz = cz - pz;
    long long camD = (long long)(sqrt(cdx * cdx + cdy * cdy + cdz * cdz)
                                 * 4096.0 + 0.5);
    int camAtten = sfx_pow2neg_clamped((int)((camD - 10240) / 10));
    if (camAtten > 4096) camAtten = 4096;
    /* the source-to-player curve (sfx.c:122-126) */
    double sdx = px - sx, sdy = py - sy, sdz = pz - sz;
    long long srcD = (long long)(sqrt(sdx * sdx + sdy * sdy + sdz * sdz)
                                 * 4096.0 + 0.5);
    int srcAtten = sfx_pow2neg_clamped((int)((srcD - 6 * 4096) / 4));
    long long adjVol = ((long long)camAtten * srcAtten) >> 12;   /* :128 */
    if (adjVol > 32 * 256) adjVol = 32 * 256;      /* :129-132 */
    else if (adjVol < 0) adjVol = 0;
    adjVol = ((long long)volQ8 * adjVol) >> 12;    /* :138 */
    if (adjVol > 255) adjVol = 255;                /* :139-146 */
    else if (adjVol < 0) adjVol = 0;
    if (adjVol > 255) adjVol = 255;                /* :232-235 */
    int balance = sfx_stereo_balance_get(sx - cx, sy - cy, sz - cz);
    return sfx_pitch_keyon_dispatch(sfxId, (int)(255 - adjVol), balance,
                                    pitch);
}

/* ==================================================================== */
/* W136-T3: THE SPU REVERB REGISTERS (data only) — the game's own        */
/* parameter block, carried verbatim.                                    */
/*                                                                        */
/* THE ENGINE TRUTH (silent-hill-decomp, every value cited):              */
/*   SD_InitStruct (sd_call.c:322-345, 0x80045E44) runs ONCE per         */
/*   process:                                                             */
/*     SdSetAutoKeyOffMode(0)              (sd_call.c:326 — mode 0     */
/*                                           ARMS the auto key-off     */
/*                                           walk: SdAutoKeyOffCheck's */
/*                                           own gate `if (sd_keyoff_  */
/*                                           mode == 0)`, smf_snd.c:   */
/*                                           843; a voice whose envelope*/
/*                                           dies keyed-on (SPU_ON_ENV_*/
/*                                           OFF) is counted 2 ticks,  */
/*                                           then force-keyed-off and  */
/*                                           freed, stat_16 = 0,       */
/*                                           smf_snd.c:845-867)         */
/*     SdUtSetReverbType(1)                (sd_call.c:327 — the mode     */
/*                                           write, smf_snd.c:1113-1127:  */
/*                                           SpuSetReverbModeParam with   */
/*                                           r_attr.mode = 1; mode 1 =    */
/*                                           SPU_REV_MODE_ROOM, libspu.  */
/*                                           h:197)                       */
/*     SpuClearReverbWorkArea(1)           (sd_call.c:328 — the ROOM     */
/*                                           work area zeroed)           */
/*     SdUtReverbOn()                      (sd_call.c:329 — smf_snd.c:  */
/*                                           1100-1104: SpuReserveReverb */
/*                                           WorkArea + SpuSetReverb ON) */
/*     gSDVolConfig.reverbDepth = 20       (sd_call.c:332)               */
/*     SdUtSetReverbDepth(20, 20)          (sd_call.c:334 — smf_snd.c:  */
/*                                           1129-1138: depth.left =     */
/*                                           (ldepth << 0x10) >> 8 =     */
/*                                           20 << 8 = 0x1400 — the      */
/*                                           vLOUT/vROUT reverb output   */
/*                                           volumes)                    */
/*     Sd_SetReverbEnable(0)               (sd_call.c:335 — smf_snd.c    */
/*                                           SdSetSerialAttr(0,1,0): the */
/*                                           SERIAL (CD/XA) input's       */
/*                                           reverb OFF at boot)         */
/*   The per-ambient-task depths: loading an ambient VAB (task 170..204, */
/*   sd_call.c:1314-1321) reads g_Sd_ReverbDepths[task - 170] (sd_dat.c: */
/*   31-37) and calls Sd_SetReverbDepth (sd_call.c:1256-1264) when it    */
/*   differs from the current depth — the ROOM presets table.           */
/*   Per-voice: SdUtKeyOnV keys the voice's reverb bit from VagAtr.mode  */
/*   & (1 << 2) (smf_snd.c:1520-1527 — SpuSetReverbVoice(true, voice)).  */
/*                                                                        */
/* THE DATA (verbatim):                                                   */
/*   _spu_rev_param[172]   smf_tables.h:6-29 — the game's OWN copy of    */
/*                         the preset table (the libsd link resolves     */
/*                         _spu_rev_param from the game's data, not      */
/*                         LIBSPU's): 10 mode blocks of 17 u32 (34 u16)  */
/*                         each — block m = entries [17m .. 17m+16];     */
/*                         the block = 2 leading zero u16 + the 32       */
/*                         coefficient u16 in swanstation's rev[0..31]   */
/*                         order (spu.h:270-305: FB_SRC_A, FB_SRC_B,     */
/*                         IIR_ALPHA, ACC_COEF_A..D, IIR_COEF, FB_ALPHA, */
/*                         FB_X, IIR_DEST_A[2], ACC_SRC_A[2], ACC_SRC_   */
/*                         B[2], IIR_SRC_A[2], IIR_DEST_B[2], ACC_SRC_   */
/*                         C[2], ACC_SRC_D[2], IIR_SRC_B[2], MIX_DEST_  */
/*                         A[2], MIX_DEST_B[2], IN_COEF[2] — the regis- */
/*                         ter block 0x1DC0..0x1DFE, spu.cpp:302/:582). */
/*                         The 2 trailing entries (170..171) are the     */
/*                         table's own padding (172 = 10*17 + 2).        */
/*   _spu_rev_startaddr[10]  lib/libspu/s_rmp0.o .data (the linked      */
/*                         game's own table, dumped from the object:     */
/*                         feff fb28 fc18 f6f8 f204 ea44 e128 cff8 cff8  */
/*                         f880) — the per-mode work-area start; mode 1  */
/*                         (ROOM) = 0xFB28.                              */
/*   sd_reverb_area_size[10]  smf_tables.h:1-4 — the per-mode work-area  */
/*                         size; ROOM = 0x26C0. (W236, disassembly-     */
/*                         verified: the game writes the RAW startaddr  */
/*                         to mBASE 0x1F801DA2 — s_srmp.o :0x46c-0x478  */
/*                         loads _spu_rev_startaddr[mode], calls _spu_  */
/*                         FsetRXX(0xD1, value, 0), which writes it at  */
/*                         0x1F801800 + 0xD1*2 (spu.o:0x90c); startaddr */
/*                         is in 8-BYTE units — startaddr[m]*8 +        */
/*                         area_size[m] = 0x80000 exactly, every work   */
/*                         area ends at the 512K top (ROOM 0xFB28*8 =   */
/*                         0x7D940); swanstation's write law:           */
/*                         base_address = value << 2, current = base,   */
/*                         spu.c:1767-1771.)                            */
/*   g_Sd_ReverbDepths[36]  sd_dat.c:31-37 — the ambient task depths.    */
/*                                                                        */
/* WHAT THE CONVOLVER DOES (the law the data serves — swanstation     */
/* src/core/spu.cpp:1553-1633, SPU::ProcessReverb):                      */
/*   - the input pair (voice sum + the reverb-enabled voices' output)    */
/*     downsamples 44100 -> 22050 (Reverb4422, spu.cpp:1489-1513) through */
/*     the 20-tap s_reverb_resample_coefficients;                        */
/*   - the 22050-rate network per side: IIR_INPUT_A/B = ((IIR_SRC_A *    */
/*     IIR_COEF + downsampled * IN_COEF) >> 14) >> 1 (:1571-1578);       */
/*     IIR_A/B = ((IIR_INPUT * IIR_ALPHA + IIASM(IIR_ALPHA, IIR_DEST))  */
/*     >> 14) >> 1 (:1579-1586) — written back at IIR_DEST_A/B;          */
/*     ACC = the four ACC_SRC_* * ACC_COEF_* terms (:1592-1595);         */
/*     MDA = sat((ACC + FB_A * -FB_ALPHA) >> 1), MDB = sat(FB_A +        */
/*     ((MDA * FB_ALPHA + FB_B * -FB_X) >> 1) >> 1) — written at         */
/*     MIX_DEST_A/B (:1597-1608);                                        */
/*   - the result upsamples 22050 -> 44100 (Reverb2244, spu.cpp:1516-    */
/*     1528) and the OUTPUT applies vLOUT/vROUT (ApplyVolume(out,        */
/*     vLOUT/vROUT) — the depth registers, :1631-1632).                  */
/*   W236: the convolver IS wired (src/sh1_reverb.h, included below) —   */
/*   this block is the exact register data it consumes, and the per-voice */
/*   reverbOn gate (VagAtr.mode & 4) is its input bit.                    */
/* ==================================================================== */
static const unsigned int SH1_SPU_REV_PARAM[172] = {
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x005B007D, 0x54B86D80, 0x0000BED0, 0xBA800000, 0x53005800, 0x033304D6,
    0x022703F0, 0x01EF0374, 0x01B50334, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x013601B4, 0x005C00B8, 0x80008000, 0x00000000, 0x00250033,
    0x4FA870F0, 0x4410BCE0, 0x9C00C0F0, 0x4EC05280, 0x031B03E4, 0x02AF03A4,
    0x02660372, 0x025D031C, 0x018E025C, 0x0135022F, 0x00B701D2, 0x00B5018F,
    0x008000B4, 0x0026004C, 0x80008000, 0x00000000, 0x007F00B1, 0x4FA870F0,
    0x4510BCE0, 0xB4C0BEF0, 0x4EC05280, 0x076B0904, 0x065F0824, 0x061607A2,
    0x05ED076C, 0x042E05EC, 0x0305050F, 0x02B70462, 0x0265042F, 0x01B20264,
    0x00800100, 0x80008000, 0x00000000, 0x00A900E3, 0x4FA86F60, 0x4510BCE0,
    0xA680BEF0, 0x52C05680, 0x0B580DFB, 0x0A3C0D09, 0x09730BD9, 0x08DA0B59,
    0x05E908D9, 0x04B007EC, 0x03D206EF, 0x031D05EA, 0x0238031C, 0x00AA0154,
    0x80008000, 0x00000000, 0x013901A5, 0x50006000, 0xB8004C00, 0xC000BC00,
    0x5C006000, 0x11BB15BA, 0x10BD14C2, 0x0DC111BC, 0x0DC311C0, 0x09C10DC0,
    0x07C10BC4, 0x06CD0A00, 0x05C109C2, 0x041A05C0, 0x013A0274, 0x80008000,
    0x00000000, 0x0231033D, 0x50007E00, 0xB000B400, 0xB0004C00, 0x54006000,
    0x1A311ED6, 0x183B1D14, 0x16B21BC2, 0x15EF1A32, 0x105515EE, 0x0F2D1334,
    0x0C5D11F6, 0x0AE11056, 0x07A20AE0, 0x02320464, 0x80008000, 0x00000000,
    0x00010001, 0x7FFF7FFF, 0x00000000, 0x81000000, 0x00000000, 0x0FFF1FFF,
    0x00051005, 0x00000000, 0x00051005, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x10021004, 0x00020004, 0x80008000, 0x00000000, 0x00010001,
    0x7FFF7FFF, 0x00000000, 0x00000000, 0x00000000, 0x0FFF1FFF, 0x00051005,
    0x00000000, 0x00051005, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x10021004, 0x00020004, 0x80008000, 0x00000000, 0x00130017, 0x4FA870F0,
    0x4510BCE0, 0x8500BEF0, 0x54C05F80, 0x02AF0371, 0x01DF02E5, 0x01D702B0,
    0x026A0358, 0x011E01D6, 0x00B1012D, 0x0059011F, 0x00E301A0, 0x00400058,
    0x00140028, 0x80008000, 0x00000000, 0x00000000,
};

/* sd_reverb_area_size[10] — smf_tables.h:1-4, verbatim */
static const unsigned int SH1_SPU_REV_AREA_SIZE[10] = {
    0x00000080, 0x000026C0, 0x00001F40, 0x00004840, 0x00006FE0,
    0x0000ADE0, 0x0000F6C0, 0x00018040, 0x00018040, 0x00003C00
};

/* _spu_rev_startaddr[10] — lib/libspu/s_rmp0.o .data, verbatim (the
 * reverb work-area start per mode; ROOM = 0xFB28) */
static const unsigned int SH1_SPU_REV_STARTADDR[10] = {
    0x0000FEFF, 0x0000FB28, 0x0000FC18, 0x0000F6F8, 0x0000F204,
    0x0000EA44, 0x0000E128, 0x0000CFF8, 0x0000CFF8, 0x0000F880
};

/* g_Sd_ReverbDepths[36] — sd_dat.c:31-37, verbatim (the ambient task
 * depth presets; the task's row = g_Sd_ReverbDepths[task - 170]) */
static const unsigned char SH1_SD_REVERB_DEPTHS[36] = {
    20, 10, 40, 40, 60,  60,  60, 20,
    20, 20, 40, 40, 60,  60,  60, 60,
    40, 20, 20, 60, 60, 120, 20, 10,
    20, 60, 20, 20, 120, 20,  20, 40,
    40, 40, 20, 0
};

/* the ROOM mode's 32 coefficient u16 (block 1 of SH1_SPU_REV_PARAM,
 * entries 17..33 — the 17 u32 minus the 2 leading zero u16) */
static void spu_reverb_room_regs16(unsigned short out32[32]) {
    const unsigned int *blk = &SH1_SPU_REV_PARAM[1 * 17 + 1];
    for (int i = 0; i < 16; i++) {
        out32[i * 2]     = (unsigned short)(blk[i] & 0xFFFFu);
        out32[i * 2 + 1] = (unsigned short)(blk[i] >> 16);
    }
}

/* W236 — THE REVERB CONVOLVER (the wiring of the data above; the law
 * map: the convolver itself is transcribed VERBATIM from swanstation
 * src/core/spu.c:806-951 at HEAD b3ba834 — the C89 core commit 01a6ed6,
 * cross-verified identical to the old C++ SPU::ProcessReverb
 * spu.cpp:1551-1633; the algorithm is Mednafen's, spu.c:803 — in
 * src/sh1_reverb.h, the swanstation GPL-3.0 attribution kept). The
 * attach point is swanstation's own make_frame (spu.c:1133-1199):
 * reverb_in = the reverb_on voices' per-frame sum (CLAMP16'd on entry,
 * spu.c:1185), reverb_out ADDED to the dry voice sum BEFORE the DAC's
 * Clamp16 + main-volume — the same mix law the W110 accumulator
 * carries. Double-verified by the law gate (tools/rev_law_gate.py: this
 * exact header vs the INDEPENDENT Python transcription, 96 cases x 2048
 * frames, per-frame post-volume outputs + the final-RAM FNV; make
 * rev_law_gate). The state sits here (before spu_reverb_boot_dump and
 * the two parse sites) because C requires declare-before-use; the
 * accumulator is the same 2048-frame chunk contract as the mix's
 * SH1_AUDIO_MIX_CHUNK. The push/pop below keeps the header BYTE-IDENTI-
 * CAL to the law-gate-verified transcription: sh1_reverb_set_volumes
 * (the fuzz gate's raw-register path, tools/rev_law_gate.c) is the one
 * helper unused in this TU — the repo's unused-static precedent is
 * sh1_math.c:12's __attribute__ pattern, applied here at the include
 * site instead so the verbatim file stays untouched. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "sh1_reverb.h"
#pragma GCC diagnostic pop
#define SH1_REV_MIX_CHUNK 2048   /* == SH1_AUDIO_MIX_CHUNK (mix_frame_at) */
static Sh1ReverbState g_rev;     /* spu.c:336-368: the regs union, base/
                                  * current address, resample position,
                                  * vLOUT/vROUT, the down/upsample windows,
                                  * the 512K work RAM                    */
static int g_revArmed = 0;       /* the once-per-process boot arm          */
static int g_revLastDepth = 20;  /* the boot depth (SdUtSetReverbDepth(20,
                                  * 20), sd_call.c:334) — the PERSIST law's
                                  * fallback (gSDVolConfig.reverbDepth,
                                  * sd_call.c:1314-1321)                  */
static int g_revAcc[SH1_REV_MIX_CHUNK];  /* the reverb_on voices' per-frame
                                  * sum — the 0x1F801D98/9A reverb_on
                                  * register's contribution set
                                  * (spu.c:1765-1766)                     */

/* the boot reverb dump — the once-per-process SD_InitStruct law
 * (sd_call.c:322-345): the ROOM mode registers the game writes, data
 * only (the print IS the record: every value above carries its cite). */
static int g_spuRevDumped = 0;
static void spu_reverb_boot_dump(void) {
    if (g_spuRevDumped) return;
    g_spuRevDumped = 1;
    unsigned short regs[32];
    spu_reverb_room_regs16(regs);
    if (!sh1_log_verbose()) return;   /* W143: the prose rides --verbose */
    printf("[reverb] the boot law: mode 1 = SPU_REV_MODE_ROOM "
           "(SdUtSetReverbType(1), sd_call.c:327; libspu.h:197) — the "
           "game's own preset block, smf_tables.h:6-29 block 1\n");
    printf("[reverb]   mBASE 0x%X (the RAW _spu_rev_startaddr[1] the "
           "game writes to 0x1F801DA2, s_srmp.o :0x46c-0x478; the work "
           "area at byte 0x%X, size 0x%X — the W236 units law: "
           "startaddr*8 + size = 0x80000, every area ends at the 512K "
           "top; swanstation base = value << 2, spu.c:1767-1771)\n",
           (int)SH1_SPU_REV_STARTADDR[1],
           (int)(SH1_SPU_REV_STARTADDR[1] * 8u),
           (int)SH1_SPU_REV_AREA_SIZE[1]);
    printf("[reverb]   depth L/R 0x1400 (SdUtSetReverbDepth(20, 20), "
           "sd_call.c:334 — (20 << 0x10) >> 8, smf_snd.c:1129-1138)\n");
    printf("[reverb]   rev[0..31] =");
    for (int i = 0; i < 32; i++) printf(" %04X", regs[i]);
    printf("  (the rev[0..31] order, spu.h:270-305)\n");
    printf("[reverb]   master ON (SdUtReverbOn, sd_call.c:329); the "
           "serial-input reverb OFF (Sd_SetReverbEnable(0), "
           "sd_call.c:335)\n");
    printf("[reverb]   the CONVOLVER IS WIRED (W236): the verbatim "
           "process_reverb (spu.c:806-951, swanstation GPL-3.0; the old "
           "C++ form spu.cpp:1551-1633) ticks per 44.1 kHz frame at the "
           "mix — the wet term adds BEFORE the DAC clamp (make_frame, "
           "spu.c:1133-1199)\n");
    printf("[reverb]   convolver live at this dump: armed %d, mBASE raw "
           "0x%X -> base byte 0x%X (size 0x%X), vLOUT/vROUT 0x%X/0x%X, "
           "current_address 0x%X (halfword units), resample pos %d\n",
           g_revArmed,
           (int)SH1_SPU_REV_STARTADDR[1],
           (int)(g_rev.base_address * 2u),
           (int)SH1_SPU_REV_AREA_SIZE[1],
           (int)(unsigned short)g_rev.vLOUT,
           (int)(unsigned short)g_rev.vROUT,
           (int)g_rev.current_address,
           g_rev.resample_buffer_position);
}

/* the room's own depth — the ambient task's g_Sd_ReverbDepths row
 * (sd_call.c:1314-1321: on load, a differing depth calls
 * Sd_SetReverbDepth, sd_call.c:1256-1264). The ripper's per-room
 * reverbDepth is the same table's value; the print carries the law. */
static void spu_reverb_room_depth(int depth) {
    if (depth < 0) return;
    LOG_DBG("[reverb] room depth %d (Sd_SetReverbDepth, sd_call.c:1256-1264"
           " — gSDVolConfig.reverbDepth = %d, SdUtSetReverbDepth(%d, %d)"
           " -> vLOUT/vROUT 0x%X; the ambient task law sd_call.c:1314-1321"
           ")\n", depth, depth, depth, depth,
           (int)((unsigned)depth << 8) & 0xFFFF);
}

/* the stop family — Sd_SfxStopStep (sd_call.c:663-678): SdVoKeyOff by
 * the row's (vab, prog, note) — the port's binds were created from
 * exactly that row, so the stop is the bound voices' Release; the
 * slot's smf_port stat frees IMMEDIATELY (stat_16 = 0, smf_snd.c:1317)
 * while the release tail keeps sounding — the pair pass 2 steals. */
void sh1_audio_sfx_stop(int sfxId) {
    int stopped = 0;
    for (int i = 0; i < g_sfxBindN; i++) {
        if (g_sfxBind[i].sfxId != sfxId) continue;
        int vi = g_sfxBind[i].voiceIdx;
        if (vi < 0 || vi >= g_voiceCount) continue;
        Sh1AudioVoice *v = &g_voices[vi];
        if (!v->playing) continue;
        if (v->adsr.on && v->adsr.phase != SH1_ADSR_OFF) {
            sh1_adsr_key_off(&v->adsr);
            if (v->adsr.phase == SH1_ADSR_OFF) v->playing = 0;
        } else {
            v->playing = 0;
            v->counter = 0;
        }
        for (int vc = 0; vc < SH1_SPU_VOICE_COUNT; vc++)
            if (g_spu24[vc].poolIdx == vi)
                spu24_owner_clear(vc);   /* stat_16 = 0, smf_snd.c:1317 */
        stopped++;
    }
    LOG_DBG("[sfx] SFX %d stop: %d voice(s) released (Sd_SfxStopStep, "
           "sd_call.c:663-678; the ports freed, smf_snd.c:1317)\n",
           sfxId, stopped);
}

/* Sd_LastSfxStop (sd_call.c:653-656) = SdUtKeyOffV(23) — the RADIO-STATIC
 * reserved voice (Sfx_RadioStaticLoop 1322, sd_call.c:463-469), NOT the
 * last fired sfx. The old port stopped g_sfxLastId (any last sfx); the
 * engine's voice 23 is the radio-static bind's slot. */
void sh1_audio_sfx_stop_last(void) {
    sh1_audio_sfx_stop(1322);
}

/* Sd_AllSfxStop (sd_call.c:680-688): every SPU voice keyed off with the
 * tone's OWN release tail (SdUtKeyOffV per voice, smf_snd.c:1334+) —
 * the port's pool twin over every playing voice EXCEPT the serial-XA
 * dialogue lines (the engine's XA rides the CD serial input, not an SPU
 * voice — the distinction is exact). Every smf_port frees too (the
 * all-off form, smf_snd.c:1187-1199's own every-voice walk).
 * W187-B F3: this is the PLAIN form (task 16 and the 20-family). The
 * engine's OTHER all-off — Sd_AllSfxWithRRStop (sd_call.c:690-698,
 * task 17 + the 21 head) — cuts every voice DEAD via
 * SdUtKeyOffVWithRROff (smf_snd.c:1682-1705: rr_off = ADSR 0/0 +
 * a_mode 5, smf_io.c:808-816, then the key-off): the near-instant
 * kill, NOT the natural release tail. The port models both now
 * (stop_all_rr below, the steal block's own cut form — the old code
 * collapsed both tasks onto the plain form with a banner claiming the
 * collapse WAS the RR form). */
void sh1_audio_sfx_stop_all(void) {
    int stopped = 0;
    for (int i = 0; i < g_voiceCount; i++) {
        Sh1AudioVoice *v = &g_voices[i];
        if (!v->playing || v->serialXa) continue;
        if (v->adsr.on && v->adsr.phase != SH1_ADSR_OFF) {
            sh1_adsr_key_off(&v->adsr);
            if (v->adsr.phase == SH1_ADSR_OFF) v->playing = 0;
        } else {
            v->playing = 0;
            v->counter = 0;
        }
        stopped++;
    }
    for (int vc = 0; vc < SH1_SPU_VOICE_COUNT; vc++)
        spu24_owner_clear(vc);        /* every port: stat_16 = 0 */
    LOG_DBG("[sfx] stop-all: %d voice(s) released (Sd_AllSfxStop's plain "
           "form — the tone's own release tail, sd_call.c:680-688; all 24 "
           "ports freed)\n", stopped);
}

/* Sd_AllSfxWithRRStop (sd_call.c:690-698): SdUtKeyOffVWithRROff per
 * voice (smf_snd.c:1682-1705) — rr_off FIRST (ADSR1 = 0, ADSR2 = 0,
 * a_mode 5, smf_io.c:808-816 — the near-instant kill: the release-rate
 * 0 envelope collapses the voice within a couple of ticks), then the
 * key-off. The port's model: the same hard cut the dispatch's own steal
 * path uses (set_regs(0, 0) + playing = 0 — the rr_off pair + the cut).
 * Serial-XA dialogue lines are exempt (the CD serial input, not an SPU
 * voice). Every smf_port frees. */
void sh1_audio_sfx_stop_all_rr(void) {
    int stopped = 0;
    for (int i = 0; i < g_voiceCount; i++) {
        Sh1AudioVoice *v = &g_voices[i];
        if (!v->playing || v->serialXa) continue;
        sh1_adsr_set_regs(&v->adsr, 0, 0);   /* rr_off's pair */
        v->playing = 0;                      /* the hard cut */
        v->counter = 0;
        stopped++;
    }
    for (int vc = 0; vc < SH1_SPU_VOICE_COUNT; vc++)
        spu24_owner_clear(vc);        /* every port: stat_16 = 0 */
    LOG_DBG("[sfx] stop-all-rr: %d voice(s) cut dead (Sd_AllSfxWithRRStop, "
           "sd_call.c:690-698 + rr_off smf_io.c:808-816; all 24 ports "
           "freed)\n", stopped);
}

/* the W134-A9 self-test harness (the FOGPOC_ADSRDUMP/MAPEVENT preced-
 * ent): FOGPOC_SFXTEST="id,id,..." fires each id through the dispatch
 * (the boot-time surface — the prints are the test's law lines);
 * FOGPOC_SFXXA=<id> prints the dialogue XA length query. Defined AFTER
 * the XA registry (it reads g_xa) — forward-declared here, called from
 * sh1_audio_parse. */
static void sfx_dispatch_selftest(void);
static void sfx_room_events_eager(const JValue *aud);
/* W155: the filtered corpus scan (want = the chara-GLB basenames to
 * open, NULL/n<=0 = the full sweep) + the id-driven form the callers
 * use (the voice index resolves each needed sfxId to its GLB).  Both
 * are defined in the W114/W155 section below (the XA half). */
static void cs_xa_corpus_scan(const char *const *want, int nWant);
static void cs_xa_corpus_scan_ids(const int *ids, int nIds);
static int cs_xa_id_registered(int sfxId);
/* W181 (S3/BGM): the sticky song-change latch verdict (defined with the
 * cutscene-program section below — the disarm's gate reads it first) */
int sh1_audio_cutscene_sticky_active(void);
void sh1_audio_cutscene_sticky_clear(void);

/* ==================================================================== */
/* W117: the armed map-event machine's rows — the state variables live    */
/* HERE (before sh1_audio_free, which disarms the machine with the pool); */
/* the law table + the arm/tick port live in the W117 section below.      */
/* ==================================================================== */
typedef struct {
    double at;
    int sfxId;
    int voiceIdx;    /* the pool slot, -1 = data-only */
    int fired;
} Sh1MeXaRow;
static Sh1MeXaRow g_meXa[4];
static int g_meXaCount = 0;
static double g_meT = 0.0;        /* the machine clock, s */
static int g_meArmed = 0;
static char g_meName[48];

/* the W117 map-event playback port (the section below) */
static void mapevent_boot_arm(const JValue *json);
static void mapevent_law_dump(void);

/* W178: the keep-song re-parse mode — the room GLB re-parse at an
 * UpdateTrack-class cutscene's END must restore the VAB identity + the
 * bed rows but NOT destroy the still-sounding room song
 * (sh1_audio_free's sh1_bgm_free and parse's sh1_bgm_parse both tear
 * the song down — both are gated on this flag for the one restore call
 * that needs them silent; set/cleared by sh1_audio_parse_keep_song). */
static int g_keepRoomSong = 0;

/* W181 (S3/BGM): the sticky-song-change restore form — while set, the
 * room re-parse leaves the BGM armed and playing (the engine's next
 * Sd_BgmControl pass for a sticky cmd != BgmCmd_UpdateTrack runs NO
 * bgmEvent re-decision, Sd_BgmUpdate song_control.c:137-143, and the
 * already-active target is the seamless no-op, :91-103 — re-parsing
 * would restart the map track from t=0, which the engine never does).
 * Gates sh1_audio_free's sh1_bgm_free and sh1_audio_parse's
 * sh1_bgm_parse for the duration of the one call. NOTE (the W178
 * composition): the #865 keep-song law gates the SAME two sites for
 * its own UpdateTrack verdict — the merged form is the OR of the two
 * flags (both laws true at once on the NURSE1 class: it carries its
 * own crossfaded song AND latches the sticky write; sticky wins). */
static int g_keepRoomBgm = 0;

int sh1_audio_parse(const JValue *json) {
    sh1_audio_free();
    { const char *e = getenv("FOGPOC_AUDIO");
      if (e && e[0] == '0') { g_disabled = 1; return 0; } }
    const JValue *aud = json ? sh1_audio_node(json) : NULL;
    if (!aud || aud->type != JV_OBJ) { g_disabled = 1; return 0; }
    const JValue *src = jget(aud, "src");
    if (src) {
        const char *vn = jstr(src, "vab", "");
        snprintf(g_vabName, sizeof(g_vabName), "%s", vn);
        g_reverbDepth = jint(src, "reverbDepth", -1);
    }
    /* W16X-A: the ambient embed's format marker (the SH1X-AMBIENT schema,
     * the ripper's audio.format field — the ILM-chara format precedent).
     * The parse itself is NOT gated on it (the schema contract stays the
     * w95-audio-1 law; a pre-W16X GLB carries no marker and parses
     * unchanged); the marker is RETAINED and surfaced — the recognition
     * proof: the player NAMES the embed it is playing (sh1_audio_status). */
    snprintf(g_audioFormat, sizeof(g_audioFormat), "%s",
             jstr(aud, "format", ""));
    /* W136-T3/W236: the reverb laws — the once-per-process convolver
     * ARM (the boot state: SD_InitStruct's SpuSetReverbModeParam +
     * SpuClearReverbWorkArea(1) + SdUtReverbOn, sd_call.c:327-329: the
     * ROOM preset registers the block above holds, mBASE = the RAW
     * _spu_rev_startaddr[1], the work-area clear) runs BEFORE the dump
     * so the extended boot line prints the true live state. Re-arming
     * is guarded OFF: the engine never re-inits the SPU per room — the
     * work area + current address PERSIST across rooms, the tail bleeds
     * into the next room exactly like the hardware. */
    if (!g_revArmed) {
        unsigned short revRegs[32];
        spu_reverb_room_regs16(revRegs);
        sh1_reverb_arm(&g_rev, revRegs, SH1_SPU_REV_STARTADDR[1]);
        g_revArmed = 1;
    }
    /* W236: THE DEPTH-PERSIST LAW (sd_call.c:1314-1321): a row that
     * differs sets it (Sd_SetReverbDepth -> SdUtSetReverbDepth ->
     * vLOUT/vROUT, smf_snd.c:1129-1138); an ABSENT row PERSISTS the
     * previous depth (gSDVolConfig.reverbDepth) — never reverts to the
     * boot 20. Runs at every room parse. */
    {
        int d = g_reverbDepth >= 0 ? g_reverbDepth : g_revLastDepth;
        if (g_reverbDepth >= 0) g_revLastDepth = g_reverbDepth;
        sh1_reverb_set_depth(&g_rev, d);
    }
    spu_reverb_boot_dump();
    spu_reverb_room_depth(g_reverbDepth);
    /* W118: the room's SFX BANK — the GLB's own embedded vabBytes (the
     * GLB-alone law; the whole .VAB the engine loads for this overlay,
     * validated + retained for the SFX path) with the staged disk file
     * as the fallback (never a requirement). */
    vab_payload_load(aud);
    vab_payload_dump();
    /* W183-AUD1: the per-room ambient program embed (audio.ambient, the
     * w183-ambient-1 sub-block) — parsed AFTER the bank load so the
     * closure + the first-VAG byte-verification run against the RETAINED
     * bank (the same order the ripper emitted them in) */
    ambient_embed_parse(aud);
    /* W134-A9: the engine's boot slot-0 bank (BASE.VAB, task 160 —
     * game_main.c:36-41) — probed once per process, kept for the
     * session (the BaseAudio rows: the menu/door/footstep family) */
    sfx_base_bank_load();
    const JValue *bed = jarr(aud, "bed");
    /* W99-G: the KDT BGM rides the SAME parse (the w99-bgm-1 block of
     * the same audio dict — the event stream + the VAG payload table);
     * a room with no bed still carries its BGM song. W178/W181: the
     * keep-song and sticky restore forms BOTH skip this — either flag
     * set means the still-sounding song must not be re-parsed (the OR
     * of the two keep verdicts) */
    if (!g_keepRoomSong && !g_keepRoomBgm) sh1_bgm_parse(aud);
    bed_rows_parse(bed);
    adsr_selfcheck();   /* W111: FOGPOC_ADSRDUMP — the envelope proof   */
    /* W134-A9: the room-side eager speaker pass — the room's audio.
     * events[] XA rows with an unregistered payload pull the corpus
     * scan NOW (the boot), never mid-playback (the A4 root-cause-D
     * freeze family; the cutscene arm runs the same pass over the
     * walk's ids below) */
    sfx_room_events_eager(aud);
    /* W134-A9: FOGPOC_SFXTEST / FOGPOC_SFXXA — the dispatch harness */
    sfx_dispatch_selftest();
    /* W117: the map-event state-machine XA playback port — FOGPOC_MAPEVENT
     * names the machine (the '!' suffix forces; FOGPOC_MAPEVENT_DUMP
     * prints the law table).  Runs AFTER the bed parse (the machine rows
     * fire on the machine clock through the same mix). */
    mapevent_boot_arm(json);
    mapevent_law_dump();
    return g_voiceCount;
}

void sh1_audio_free(void) {
    for (int i = 0; i < g_voiceCount; i++) {
        free(g_voices[i].pcm);
        g_voices[i].pcm = NULL;
    }
    g_voiceCount = 0;
    g_dlgStreamLeft = -1.0;
    /* W153-A: the stop machine dies with the pool (the engine's
     * CD-reset family clears xaStopState to FadeOut, sd_call.c:1838-
     * 1841 — the port's pool teardown is the same reset class).
     * W197-XABOOT: the teardown now restores the drive's STANDING
     * BOOT form — SD_InitStruct's own block (sd_call.c:322-380, run
     * once per process at boot via SD_Init, game_main.c:159): the
     * task pool zeroed (:342-346), xaAudioIdx = 0 (:356), isXaStopping
     * = false (:357), xaStopState = 0/FadeOut (:372), and volumeXa =
     * 84 (:374). The old form zeroed g_xaVol — but the engine's boot
     * volume is 84, and EVERY fresh-boot dialogue fire queues its stop
     * walk from the STANDING volumeXa (Sd_XaAudioPlayTaskAdd queues
     * task 2 FIRST, from the old value, sd_call.c:838-842), so a
     * zeroed boot volume made every cutscene's FIRST line hold 3 ticks
     * SHORT of the engine (xa_stop_walk_ticks: 0 -> 4 ticks vs the
     * engine's 84 -> 7 — the port's own mapmsg law comment derives the
     * fresh window at "S=7", sh1_mapmsg.c:695-699). volumeXaToSet
     * stays 0 — SD_InitStruct never writes it (the load walk's
     * Initialize does, sd_call.c:890-901). */
    g_xaStopping = 0;
    g_xaStopVoice = -1;
    g_xaStopState = XaStopState_FadeOut;
    g_xaVol = 84;            /* SD_InitStruct, sd_call.c:374 */
    g_xaVolToSet = 0;        /* not written at boot (:890-901 writes it) */
    /* W166: the task-pool timeline dies with the pool too (the same
     * CD-reset class — xaAudioIdx/pending/the tasks all clear).
     * W207: the staged key-on dies with it (no line keyed at the boot
     * form — xaAudioIdx = 0, sd_call.c:356). */
    g_xaIdxEngine = 0;
    g_xaTaskPending = 0;
    g_xaStopTicks = 0;
    g_xaLoadTicks = 0;
    g_xaIdxQueued = 0;
    g_xaKeyonVoice = -1;
    g_bedCount = 0;
    g_active = 0;
    g_vabName[0] = 0;
    g_reverbDepth = -1;
    g_audioFormat[0] = 0;   /* W16X-A: the embed marker dies with the bed */
    ambient_embed_reset();  /* W183-AUD1: the ambient embed dies with the bed */
    vab_payload_free();   /* W118: the retained SFX bank dies with the bed */
    g_meArmed = 0;          /* W117: the machine dies with the pool */
    g_meXaCount = 0;
    /* W134-A9: the SFX binds + the suppression flags die with the pool
     * (the BASE.VAB slot-0 bank PERSISTS — the engine's own boot law,
     * game_main.c:36-41: the slot is loaded once and never reloaded).
     * W187-C F1: the dialogue bind cache dies with the pool too (the
     * cs_pool_reset twin — a stale entry would alias the re-parsed
     * pool) */
    sfx_bind_reset();
    g_dlgBindCount = 0;
    /* W136-T3: the 24-voice table dies with the pool (a fresh room = a
     * fresh SPU voice state; the reverb BOOT state persists — the
     * engine's own once-per-process SD_InitStruct law, sd_call.c:322) */
    spu24_reset();
    memset(g_csSup, 0, sizeof(g_csSup));
    /* W178: the BGM block frees with the bed — EXCEPT in the keep-song
     * restore mode (the UpdateTrack class's room re-parse): the room
     * song is still sounding (the cutscene never owned it), and
     * sh1_bgm_free's bgm_all_off + g_bgmPlaying=0 (sh1_bgm.c:1762-1800)
     * would kill it mid-note. W181: the sticky restore form keeps the
     * armed song too (the free is the parse's own first call — the same
     * OR-of-flags gate covers both routes and both laws) */
    if (!g_keepRoomSong && !g_keepRoomBgm)
        sh1_bgm_free();   /* W99-G: the BGM block frees with the bed */
}

/* W197-XABOOT: the dialogue XA drive's STANDING BOOT FORM — SD_Init's
 * own XA block (sd_call.c:306-380, run ONCE per process at boot,
 * game_main.c:159), the state every fresh-boot dialogue fire queues its
 * stop walk from:
 *   - the task pool zeroed               (SD_InitStruct :342-346)
 *   - xaAudioIdx = 0                     (:356 — no line keyed)
 *   - isXaStopping = false               (:357 — no stop task armed)
 *   - xaStopState = 0/XaStopState_FadeOut (:372)
 *   - volumeXa = 84                      (:374 — the STANDING serial
 *     volume; Sd_XaAudioPlayTaskAdd queues its stop task FIRST from
 *     this value, sd_call.c:838-842, so the FIRST line's stop walk is
 *     xa_stop_walk_ticks(84) = 7 ticks — the port's own mapmsg law
 *     derives the fresh window at "S=7", sh1_mapmsg.c:695-699)
 *   - volumeXaToSet NOT written (the load walk's Initialize writes it,
 *     sd_call.c:890-901 — the bss 0 stands at boot)
 *   - the stream clock empty (no line — the port's g_dlgStreamLeft = -1;
 *     the engine has no line keyed at boot, xaAudioIdx = 0)
 * THE CONTRACT this serves: the W137 restart == fresh-session law (a
 * booted --cutscene replays from its frame 0 — cutscene_restart_test)
 * and the V47 per-shot fresh state ("shot i must match a fresh --shot
 * run"). The K_R restart and the multi-shot loop re-enter the armed
 * state through cutscene_rewind(); the walk's own XA hold (the mapmsg
 * loadAudio lead + the drivers' exit gates) rides the drive state, so
 * a replay that CARRIES the previous run's last-line volume (e.g.
 * HSPTL2's 84 — set by the load walk at the fire, sd_call.c:900-901)
 * or its still-streaming clock diverges from the fresh boot's walk:
 * measured on main, HSPTL2's replay held step 4's msg-15 page 4 ticks
 * longer than the fresh run (the carried-volume stop walk 7 vs the
 * zeroed-boot 4 — the replay was accidentally ENGINE-correct while the
 * fresh boot ran 3 ticks short; the fresh boot is the side the SD_Init
 * law corrects, and this reset makes every re-entry agree with it).
 * The generation latches (g_dlgStreamGen/g_xaStopGen) are monotonic
 * and NOT reset (the same form sh1_audio_free leaves them). */
void sh1_audio_dialogue_xa_boot_form(void) {
    g_dlgStreamLeft = -1.0;
    g_xaStopping = 0;
    g_xaStopVoice = -1;
    g_xaStopState = XaStopState_FadeOut;
    g_xaVol = 84;
    g_xaVolToSet = 0;
    g_xaIdxEngine = 0;
    g_xaTaskPending = 0;
    g_xaStopTicks = 0;
    g_xaLoadTicks = 0;
    g_xaIdxQueued = 0;
    g_xaKeyonVoice = -1;   /* W207: no staged key-on at the boot form */
}

/* W181 (S3/BGM): the sticky-song-change room re-parse — the cutscene
 * END restores the room program's VAB identity + bed rows WITHOUT the
 * BGM teardown (the latched sticky cmd != BgmCmd_UpdateTrack: the
 * engine's next Sd_BgmControl pass runs NO bgmEvent re-decision, so
 * the map's per-room default must NOT start — the sticky target keeps
 * sounding through the cutscene end, Sd_ActiveBgmCheck's already-
 * active seamless no-op, song_control.c:46-103). */
int sh1_audio_parse_keep_room_bgm(const JValue *json) {
    int r;
    g_keepRoomBgm = 1;
    r = sh1_audio_parse(json);
    g_keepRoomBgm = 0;
    return r;
}

/* ------------------------------------------------------------------ */
/* the bed start/stop + the weather gate                               */
/* ------------------------------------------------------------------ */
void sh1_audio_bed_start(int weatherRain) {
    if (g_disabled) return;
    g_rainNow = weatherRain;
    sh1_audio_bed_stop();
    int started = 0;
    for (int i = 0; i < g_bedCount; i++) {
        Sh1AudioBedRow *r = &g_bed[i];
        if (!r->bootPlay) continue;
        if (g_csSup[i]) continue;   /* W134-A9: the walk fires this row's
                                     * site — the W123 double-fire law */
        if (r->weatherDependent && !g_rainNow) continue;
        for (int k = 0; k < r->voiceCount; k++) {
            Sh1AudioVoice *v = &g_voices[r->voiceIdx[k]];
            v->counter = 0;      /* the SPU key-on: counter.bits = 0
                                  * (swanstation spu.cpp:975)          */
            v->playing = 1;
            /* W111: the SPU key-on — the envelope starts its Attack from
             * level 0 (Voice::KeyOn, spu.cpp:972-988; the game's key-on
             * writes the tone's own pair first — smf_io.c:1064-1073)   */
            sh1_adsr_key_on(&v->adsr);
            /* W136-T3: the bed row is an ambient Sd_SfxPlay key-on on
             * hardware — the boot key-on claims an SPU voice through the
             * SAME SdVoKeyOn allocation (first hardware-off, else the
             * first driver-free; the ambient bed rows are the type-2 SFX
             * family). The port binds the row's pool voices to the
             * 24-voice table so later SFX fires see the true occupancy;
             * a bed voice with no slot free (24 busy) stays on the pool
             * — the port's documented player-side form (the engine's own
             * boot key-on would be dropped, smf_snd.c:1287-1290). */
            {
                int vc = 0;
                while (spu24_busy(vc)) {          /* pass 1 (smf_snd.c:1259-68) */
                    if (++vc > SH1_SPU_VOICE_COUNT - 1) { vc = -1; break; }
                }
                if (vc == -1) {
                    vc = 0;
                    while (g_spu24[vc].owner != 0) {  /* pass 2 (:1271-85) */
                        if (++vc > SH1_SPU_VOICE_COUNT - 1) { vc = -1; break; }
                    }
                }
                if (vc != -1)
                    spu24_bind(vc, r->voiceIdx[k], r->sfxId);
                else
                    LOG_WARN("[sfx] bed row %s: voice %d claims no SPU voice "
                           "(all 24 busy — the engine's boot key-on would "
                           "drop it, smf_snd.c:1287-1290)\n",
                           r->sfx, k);
            }
            started++;
        }
    }
    g_active = started > 0;
    /* W134-A9: a fired SFX voice (the boot-time dispatch or the walk's
     * fires) keeps the mix gate live — g_active is "something is
     * sounding", and the engine's own SFX key-on has no bed coupling
     * (the SPU voice just plays).  Without this, the room boot's
     * bed_start collapsed the gate to 0 over the fired one-shot's
     * whole life (bed rows=0 -> started=0) and the SFX never mixed. */
    if (!g_active)
        for (int i = 0; i < g_voiceCount && !g_active; i++)
            if (g_voices[i].playing) g_active = 1;
}

void sh1_audio_bed_stop(void) {
    int releasing = 0;
    for (int i = 0; i < g_voiceCount; i++) {
        Sh1AudioVoice *v = &g_voices[i];
        /* W111: the engine's own stop law — Sd_SfxStop -> SdVoKeyOff
         * (sd_call.c:658-678 -> smf_snd.c:1297-1332): adsr_set (the
         * tone's OWN pair, re-written verbatim) + SpuSetKey(SPU_OFF) ->
         * the SPU KeyOff (spu.cpp:990-997) = the Release phase. The
         * sustain loop KEEPS LOOPING through the release (the key-off
         * never touches the loop flags — SampleVoice spu.cpp:1421-1428
         * governs them alone); the voice dies when the envelope's
         * level reaches 0 (Release -> Off, spu.cpp:1025-1030). A voice
         * with no pair keeps the flat law: the immediate stop — the
         * exact W110 behavior.                                          */
        if (v->adsr.on && v->playing &&
            v->adsr.phase != SH1_ADSR_OFF) {
            sh1_adsr_key_off(&v->adsr);
            if (v->adsr.phase != SH1_ADSR_OFF)
                releasing++;      /* the release tail runs on           */
            else
                v->playing = 0;
        } else {
            v->playing = 0;
            v->counter = 0;
        }
        /* W136-T3: the ambient bed's stop is SdVoKeyOff — stat_16 = 0
         * (smf_snd.c:1317) while the release tail keeps sounding. */
        for (int vc = 0; vc < SH1_SPU_VOICE_COUNT; vc++)
            if (g_spu24[vc].poolIdx == i)
                spu24_owner_clear(vc);
    }
    g_active = releasing > 0;
}

void sh1_audio_mute(int m) { g_muted = m ? 1 : 0; }
int  sh1_audio_muted(void) { return g_muted; }

/* W107: the HOST volume surface — the Lively cmd_volume IPC (0..100) and
 * the wallpaper's AudioTrack volume path scale the MIXED OUTPUT linearly
 * (a player-side bus gain, applied once per frame in mix_frame_at — the
 * engine's own SPU master volume is an output-stage concern of the real
 * hardware, not an accuracy surface here). A negative/absent value is a
 * no-op (the callers' clamp contract: Lively sends 0..100 only).      */
void sh1_audio_master_volume(int volume0100) {
    if (volume0100 < 0) return;
    if (volume0100 > 100) volume0100 = 100;
    g_masterVol = (double)volume0100 / 100.0;
}
int  sh1_audio_master_volume_get(void) { return (int)(g_masterVol * 100.0 + 0.5); }
int  sh1_audio_voice_count(void) { return g_voiceCount; }
int  sh1_audio_bed_playing(void) { return g_active; }

/* the JNI getter (the wallpaper's per-voice AudioTrack path): the
 * caller reads one voice's PCM + parameters, no engine internals.     */
const short *sh1_audio_voice_pcm(int i, int *frames, int *rate,
                                 int *loopStart, int *loopEnd,
                                 int *looping, float *gain) {
    if (i < 0 || i >= g_voiceCount || !g_voices[i].pcm) return NULL;
    if (frames) *frames = g_voices[i].frames;
    if (rate) *rate = g_voices[i].rate;
    if (loopStart) *loopStart = g_voices[i].loopStart;
    if (loopEnd) *loopEnd = g_voices[i].loopEnd;
    if (looping) *looping = g_voices[i].looping;
    if (gain) *gain = g_voices[i].gain;
    return g_voices[i].pcm;
}

/* the bed row's voice indices (the wallpaper maps row->AudioTracks)   */
int sh1_audio_bed_row(int i, const char **sfx, int *bootPlay,
                      int *weatherDependent, int *voiceCount) {
    if (i < 0 || i >= g_bedCount) return 0;
    if (sfx) *sfx = g_bed[i].sfx;
    if (bootPlay) *bootPlay = g_bed[i].bootPlay;
    if (weatherDependent) *weatherDependent = g_bed[i].weatherDependent;
    if (voiceCount) *voiceCount = g_bed[i].voiceCount;
    return 1;
}

/* ------------------------------------------------------------------ */
/* W105: --audio-test — the synthetic bisection beep. A 440 Hz sine   */
/* at 0.25 FS for ~2 s mixed through the SAME device path (the very */
/* mix_frame_at every backend consumes). The user-side bisection:   */
/* beep audible + no room audio = the GLB data path (old corpus /   */
/* muted / quiet level); beep inaudible = the device path (driver,  */
/* volume, FOGPOC_AUDIO=0) — one observation localizes the fault.   */
/* ------------------------------------------------------------------ */
static double g_beepLeft = -1.0;    /* remaining seconds; <0 = off */
static double g_beepPhase = 0.0;    /* the sine phase, radians      */

void sh1_audio_beep_start(double seconds) {
    if (seconds <= 0.0) return;
    g_beepLeft = seconds;
    g_beepPhase = 0.0;
}

/* ==================================================================== */
/* W106: the CUTSCENE-AUDIO program (extras.SH1X.audio.cutscenes).      */
/*                                                                      */
/* The decomp truth: a DMS cutscene plays under ONE map overlay's event */
/* state machine — the audio during it is the ACTIVE overlay's song    */
/* (.bgmCmd) + .ambienceIdx VAB + the driver's own Sd_SfxPlay/Sd_Sfx-  */
/* Stop/Bgm_* timeline (traced verbatim: download/w106evidence/         */
/* cutscene_audio_rows.json). The ripper emits per-DMS blocks         */
/* (audio.cutscenes[NAME].bed/bgm/src) for the AUTHORED room; the      */
/* players arm them at the cutscene arm and restore the room program    */
/* on disarm (the engine's SysState_Gameplay return: Sd_SfxStop of the */
/* cutscene loops + the map's own song). Rows carry `at`/`stopAt` on   */
/* the DMS playback timeline (g_Cutscene_Timer, Q12 4096 = 1.0 s).     */
/* ==================================================================== */
static double g_csAt[SH1_AUDIO_MAX_BED];      /* fire time, s (<=0 = armed)  */
static double g_csStop[SH1_AUDIO_MAX_BED];    /* stop time, s (<0 = never)   */
static double g_csRepeat[SH1_AUDIO_MAX_BED];  /* re-fire period, s (0 = off) */
static double g_csNext[SH1_AUDIO_MAX_BED];    /* the repeat cursor           */
static int    g_csArmed = 0;
static int    g_csBgm = 0;                    /* the cutscene carries a song */
/* W178 (the UpdateTrack keep-song law): the armed program's OWN song
 * verdict. The BgmCmd_UpdateTrack data-only class (the bgm block with
 * no src payload — 8 programs: DRIVR x2, HALLWAY, HIDDEN1, KITCHEN1,
 * POOL1, SIP, UFO4) issues NO Bgm command in the engine: the map's
 * current track KEEPS PLAYING through the whole cutscene (Bgm_Update
 * runs unconditionally every in-game frame, game_sys_states.c:143;
 * the UpdateTrack header cmd only drives the layer updates,
 * bgm_update.c). The room song is then neither stopped at the arm nor
 * torn down at the room restore — the flag below is the ownership
 * verdict the disarm/restore consult. */
static int    g_csOwnsBgm = 0;               /* the cutscene owns the song */
static int    g_csPersistBgm = 0;  /* W234: the persist family — the walk's
                                    * own rows carry NO end stop row (the
                                    * engine keeps the song sounding past
                                    * the cutscene end) */

/* W181 (S3/BGM): THE STICKY MAP-HEADER SONG CHANGE — the driver's own
 * Bgm_SongChange(bgmIdx) write (bgm_update.c:361-367) latched at the
 * fire; the cutscene END's room restore consults it (sh1_audio_
 * cutscene_sticky_active) and CONSUMES it. The engine's model: the
 * write changes NO playback itself; at the next load/boot BGM control
 * pass (Sd_BgmControl, song_control.c:46-89) Sd_BgmUpdate (:137-143)
 * re-runs the map bgmEvent decision ONLY for BgmCmd_UpdateTrack (any
 * other sticky value OVERRIDES the map's per-room default), then
 * Sd_ActiveBgmCheck (:91-103): the target already playing => the
 * seamless no-op (the music continues straight through the cutscene
 * end). Latch lifetime: set at the fire; consulted+cleared at the
 * restore; cleared at each arm. */
static char   g_csStickyBgm[48] = {0};

static void cs_pool_reset(void) {
    for (int i = 0; i < g_voiceCount; i++) {
        free(g_voices[i].pcm);
        g_voices[i].pcm = NULL;
        g_voices[i].playing = 0;
    }
    g_voiceCount = 0;
    g_bedCount = 0;
    g_active = 0;
    /* W153-A: the stop machine dies with the pool (a walk on a freed
     * slot would alias the re-parsed pool — the engine's CD reset
     * clears xaStopState, sd_call.c:1838-1841) */
    g_xaStopping = 0;
    g_xaStopVoice = -1;
    g_xaStopState = XaStopState_FadeOut;
    g_xaKeyonVoice = -1;   /* W207: the staged key-on dies with the pool */
    /* W134-A9: the fired-SFX binds die with the pool (a stale bind's
     * voice index would alias the re-parsed pool — the engine's own
     * cutscene switch kills the SFX program the same way) */
    sfx_bind_reset();
    /* W187-C F1: the DIALOGUE bind cache dies with the pool too — the
     * same aliasing class the W134-A9 note names (a stale g_dlgBind
     * entry that is merely < the re-parsed g_voiceCount would key the
     * fire to whatever voice now occupies that slot; the engine's every
     * Sd_XaAudioPlayTaskAdd re-targets the drive from the row itself —
     * sd_call.c:828-843 — no cached slot survives a program switch),
     * and the append-only rebind path would leave the stale entry
     * permanently shadowing the fresh one (the lookup breaks at the
     * FIRST match) */
    g_dlgBindCount = 0;
    memset(g_csSup, 0, sizeof(g_csSup));
    /* W117: the map-event machine dies with the pool (its bound voices
     * are pool slots; the cutscene arm's reset replaces the program — the
     * engine's own SysState switch kills the map-event machine too) */
    g_meArmed = 0;
    g_meXaCount = 0;
}

static void cs_fire_row(int i) {
    Sh1AudioBedRow *r = &g_bed[i];
    for (int k = 0; k < r->voiceCount; k++) {
        Sh1AudioVoice *v = &g_voices[r->voiceIdx[k]];
        v->counter = 0;      /* the SPU key-on reset (spu.cpp:975) */
        v->playing = 1;
        sh1_adsr_key_on(&v->adsr);   /* W111: Attack from 0 (spu.cpp:986) */
    }
    g_active = 1;
}

/* ==================================================================== */
/* W110: the CHARA XA VOICELINES — the chara GLBs' embedded payloads      */
/* played through the cutscene events timeline.                          */
/*                                                                       */
/* THE LAW (silent-hill-decomp, the decomp is ground truth):              */
/*   SD_Call(task), task in [4096,5887] -> Sd_XaAudioPlayTaskAdd        */
/*   (sd_call.c:828-844): xaAudioIdx = task & 0xFFF indexes             */
/*   gSDXATable (sd_dat.c:83+); the row's xaFileIdx -> g_FileXaLoc       */
/*   (file_info.c:63-74) -> the disc XA file; the drive filter           */
/*   cdlFilter.file = field_8_24 / chan = field_4_24 (sd_call.c:918-     */
/*   919); the XA-ADPCM decode (SwanStation cd_xa.cpp:10-106, ported     */
/*   verbatim in tools/xa_adpcm.py) + the 37800->44100 zigzag resample   */
/*   (cdrom.cpp:2192-2237) produce the byte stream the drive hands the    */
/*   SPU serial input; the volume = the engine's FULL Q7 chain (the       */
/*   W117 P2(a) fix): Sd_XaAudioPlay's default volumeXaToSet 84           */
/*   (sd_call.c:896) -> Sd_XaVolumeSet(84,84) (:900-901) -> SdSetSerial-  */
/*   Vol(0, Q7_MULT(84, globalVolumeXa), ...) (:1170-1172) with the boot  */
/*   default globalVolumeXa = 127 (sd_call.c:317) = 83 -> the register    */
/*   at 83<<8 (smf_snd.c:473-486) -> swanstation ApplyVolume (cd*vol)>>15  */
/*   (spu.h:309) = 83/128 = 0.6484; the 53-family lands at 82/128 (TWO    */
/*   mults: Sd_SeVolumeGet(84)=83 first, sd_call.c:883/:1175-1178).        */
/* The chara GLB extras carry the dual raw+decoded payloads              */
/* (payload.wav = the 37800 Hz stereo native decode; payload.wav44 = the  */
/* 44100 Hz zigzag output-stage form the PLAYER consumes; payload.       */
/* xaBytes = the raw sound-group bytes — the vagBytes twin law).         */
/* The PoC's mono output bus: the XA voice rides the SAME wide-          */
/* accumulator + Clamp16 DAC law as every bed voice, at the (L+R)/2     */
/* mono collapse (W187-C F3: the IDENTITY-matrix stand-in — the game's
 * boot default is STEREO with the hard-panned CdMix {127,0,127,0}
 * (sd_call.c:288-302), whose matrix output is ((L*127>>7)+(R*127>>7))
 * CLAMP16 per channel; the port's (L+R)/2 is 128/256 vs 127/256 hot
 * (0.79%) and omits the mid-chain clamp — the documented mono-bus
 * stand-in, not the SPU's own boot-matrix law)                          */
/* mono downmix of the stereo stream (the player-side mono collapse of  */
/* the SPU's own left/right output sums).                                */
/* ==================================================================== */
/* W114 (TASK-1): the registry cap. The corpus's own voiceline set is
 * 38 unique sfxIds after the W115-audit dialog additions (the original 18
 * = HERO 6, BLISA 2, LISA 1, SIBYL 1, BAR 2, TAR 2, EndingCybil 2,
 * Incubator 2; + the 20 map2_s01 dialog lines — tools/chara_voice_table.
 * json's DARIA 14 + HERO 6 (the W115-audit re-verification moved msg 24
 * "Stay back!" to Dahlia: the JPN 近づかないで！ feminine request form +
 * the PLAYER anim-113 approach staging + the audio MFCC/F0 profile),
 * g_Cutscene_MapMsgAudioCmds, map2_s01_2.c:171);
 * the W110 cap of 16 predated the speaker-staging corpus scan below, the
 * W115 cap of 32 predates the dialog corpus — 37 payloads register in
 * one session (the pool voice is created per arm; the REGISTRY is
 * session-scoped and idempotent by sfxId; the cap counts unique sfxIds,
 * 38 rows / 37 payloads).
 * ==================================================================== */
/* W124-B4: the full-corpus cap — the 595-line demand set + the 9
 * curated extras register in one session (the W114 cap of 64 predated
 * the dialog corpus; the b4 corpus is the owner's "most voicelines are
 * missing" closure — every demanded line registered). */
#define SH1_AUDIO_MAX_XA 640

typedef struct {
    int    sfxId;          /* the SD_Call task id (row & 0xFFF) */
    short *pcm;           /* PCM16 MONO frames ((L+R)/2) — owned here */
    int    frames;
    int    rate;           /* the WAV rate (44100 = the zigzag form) */
    char   speaker[24];    /* the voice table's speaker (diagnostics) */
    int   audioLength;   /* W137: gSDXATable[].audioLength, VBlanks (the
                          * voice row's engineTicks); 0 = not carried */
} Sh1AudioXaVoice;

static Sh1AudioXaVoice g_xa[SH1_AUDIO_MAX_XA];
static int g_xaCount = 0;

typedef struct {
    double at;             /* the DMS timeline fire time (the events row) */
    int    sfxId;
    int    voiceIdx;       /* the pool slot, -1 = data-only (no payload) */
    int    fired;
} Sh1CsXaRow;
static Sh1CsXaRow g_csXa[SH1_AUDIO_MAX_XA];
static int g_csXaCount = 0;

/* the XA WAV payload parse: RIFF PCM16 stereo OR mono (the bed's wav_parse
 * is mono-only; the XA payload is the stereo decode) -> the mono (L+R)/2
 * downmix. C division truncates toward zero, matching the int16 domain. */
static int xa_wav_parse(const unsigned char *d, int n,
                        short **pcmOut, int *framesOut, int *rateOut) {
    if (n < 44 || d[0] != 'R' || d[1] != 'I' || d[2] != 'F' || d[3] != 'F')
        return 0;
    int fmtRate = 0, bits = 0, ch = 0;
    const unsigned char *data = NULL;
    int dataLen = 0;
    int off = 12;
    while (off + 8 <= n) {
        unsigned cid = d[off] | (d[off + 1] << 8) | (d[off + 2] << 16) |
                      ((unsigned)d[off + 3] << 24);
        int sz = (int)(d[off + 4] | (d[off + 5] << 8) |
                       (d[off + 6] << 16) | ((unsigned)d[off + 7] << 24));
        const unsigned char *body = d + off + 8;
        if (cid == 0x20746D66 && sz >= 16) {           /* "fmt " */
            ch = body[2] | (body[3] << 8);
            fmtRate = (int)(body[4] | (body[5] << 8) | (body[6] << 16) |
                            ((unsigned)body[7] << 24));
            bits = body[14] | (body[15] << 8);
        } else if (cid == 0x61746164) {                 /* "data" */
            data = body;
            dataLen = sz;
        }
        off += 8 + sz + (sz & 1);
    }
    if (!data || !fmtRate || bits != 16 || (ch != 1 && ch != 2) || dataLen <= 0)
        return 0;
    int frames = dataLen / 2 / ch;
    if (frames <= 0) return 0;
    short *pcm = (short *)malloc((size_t)frames * sizeof(short));
    if (!pcm) return 0;
    if (ch == 2) {
        const short *st = (const short *)data;
        for (int i = 0; i < frames; i++)
            pcm[i] = (short)((st[i * 2] + st[i * 2 + 1]) / 2);
    } else {
        memcpy(pcm, data, (size_t)frames * 2);
    }
    *pcmOut = pcm;
    *framesOut = frames;
    *rateOut = fmtRate;
    return 1;
}

/* ==================================================================== */
/* W124-B4: the RAW XA-ADPCM payload decode — the b4-corpus rows'        */
/* "raw-xa-only" form (payload.xaBytes: the byte-exact 18x128B sound-   */
/* group payloads per sector, 2304 B/sector, concatenated).  The law is  */
/* the SwanStation port the ripper's tools/xa_adpcm.py carries           */
/* (cd_xa.cpp:10-106 DecodeXA_ADPCMChunk/DecodeADPCMSector +            */
/* cdrom.cpp:2192-2237 ResampleXAADPCM + the s_zigzag_table             */
/* :2160-2181) — the identical filter tables, the trunc-/64 predictor,  */
/* the 6->7 frame zigzag resample to 44100, then the SAME (L+R)/2 mono  */
/* downmix xa_wav_parse applies to the wav44 rows (the one form the     */
/* pool consumes).  The codinginfo law: the b4-corpus streams are all   */
/* stereo 37800 Hz 4-bit (xa_adpcm.py's own stream law: a mixed stream  */
/* cannot exist on a real disc — the raw payload carries no subheader   */
/* by design; the byte-exact game payload IS the 2304 B/sector form).   */
/* ==================================================================== */
static const int kXaFilterPos[4] = {0, 60, 115, 98};   /* cd_xa.cpp:7   */
static const int kXaFilterNeg[4] = {0, 0, -52, -55};   /* cd_xa.cpp:8   */
#define XA_WORDS_PER_BLOCK 28                           /* cd_xa.cpp:16 */
#define XA_NUM_CHUNKS     18                            /* cd_xa.cpp:70 */
#define XA_CHUNK_BYTES    128                           /* cd_xa.cpp:71 */
#define XA_SECTOR_PAYLOAD (XA_NUM_CHUNKS * XA_CHUNK_BYTES)  /* 2304      */

static const short kZigzag[7][29] = {   /* s_zigzag_table, cdrom.cpp:2160 */
    {0, 0, 0, 0, 0, -2, 0xA, -0x22, 0x41, -0x54, 0x34, 0x9, -0x10A,
     0x400, -0xA78, 0x234C, 0x6794, -0x1780, 0xBCD, -0x623, 0x350,
     -0x16D, 0x6B, 0xA, -0x10, 0x11, -0x8, 0x3, -0x1},
    {0, 0, 0, -2, 0, 3, -0x13, 0x3C, -0x4B, 0xA2, -0xE3, 0x132, -0x43,
     -0x267, 0xC9D, 0x74BB, -0x11B4, 0x9B8, -0x5BF, 0x372, -0x1A8,
     0xA6, -0x1B, 0x5, 0x6, -0x8, 0x3, -0x1, 0},
    {0, 0, -1, 3, -2, -5, 0x1F, -0x4A, 0xB3, -0x192, 0x2B1, -0x39E,
     0x4F8, -0x5A6, 0x7939, -0x5A6, 0x4F8, -0x39E, 0x2B1, -0x192, 0xB3,
     -0x4A, 0x1F, -5, -2, 3, -1, 0, 0},
    {0, -1, 3, -8, 6, 5, -0x1B, 0xA6, -0x1A8, 0x372, -0x5BF, 0x9B8,
     -0x11B4, 0x74BB, 0xC9D, -0x267, -0x43, 0x132, -0xE3, 0xA2, -0x4B,
     0x3C, -0x13, 3, 0, -2, 0, 0, 0},
    {-1, 3, -8, 0x11, -0x10, 0xA, 0x6B, -0x16D, 0x350, -0x623, 0xBCD,
     -0x1780, 0x6794, 0x234C, -0xA78, 0x400, -0x10A, 0x9, 0x34, -0x54,
     0x41, -0x22, 0xA, -1, 0, 1, 0, 0, 0},
    {2, -8, 0x10, -0x23, 0x2B, 0x1A, -0xEB, 0x27B, -0x548, 0xAFA,
     -0x16FA, 0x53E0, 0x3C07, -0x1249, 0x80E, -0x347, 0x15B, -0x44,
     -0x17, 0x46, -0x23, 0x11, -5, 0, 0, 0, 0, 0, 0},
    {-5, 0x11, -0x23, 0x46, -0x17, -0x44, 0x15B, -0x347, 0x80E, -0x1249,
     0x3C07, 0x53E0, -0x16FA, 0xAFA, -0x548, 0x27B, -0xEB, 0x1A, 0x2B,
     -0x23, 0x10, -8, 2, 0, 0, 0, 0, 0, 0},
};

static short xa_clamp16_(long v) {
    if (v < -0x8000L) return (short)-0x8000;
    if (v > 0x7FFFL) return (short)0x7FFF;
    return (short)v;
}

/* ZigZagInterpolate (cdrom.cpp:2183-2190) — 29 taps, each the C
 * truncated division (term * coeff) / 0x8000, summed then clamped. */
static short xa_zigzag_interp(const short *ring, const short *table, int p) {
    long total = 0;
    for (int i = 0; i < 29; i++) {
        long t = (long)ring[(p - i) & 0x1F] * (long)table[i];
        total += t / 0x8000L;              /* trunc toward zero (C law) */
    }
    return xa_clamp16_(total);
}

/* the raw sound-group stream -> mono 44100 PCM.  Returns a malloc'd
 * buffer the caller owns, or NULL.  The predictor state persists across
 * the whole stream (ResetAudioDecoder runs once per stream,
 * cdrom.cpp:2246-2258). */
static short *xa_raw_decode(const unsigned char *payload, size_t n,
                             int *framesOut) {
    if (n == 0 || (n % XA_SECTOR_PAYLOAD) != 0) return NULL;
    size_t nsec = n / XA_SECTOR_PAYLOAD;
    if (nsec > (size_t)0x7FFFFFFF / (XA_NUM_CHUNKS * 224)) return NULL;
    /* the input frame budget: 2016 stereo frames per sector; the output:
     * 7 per 6 input frames (the 44100/37800 = 7/6 law) */
    size_t inFrames = nsec * 2016;
    size_t outFrames = (inFrames / 6) * 7 + 32;
    short *out = (short *)malloc(outFrames * sizeof(short));
    if (!out) return NULL;
    int last[4] = {0, 0, 0, 0};            /* m_xa_last_samples, cdrom.h:357 */
    short lring[32], rring[32];
    memset(lring, 0, sizeof(lring));
    memset(rring, 0, sizeof(rring));
    int p = 0, sixstep = 6;
    size_t emitted = 0;
    short secsamples[XA_NUM_CHUNKS * 224]; /* 4032 interleaved samples */
    for (size_t s = 0; s < nsec; s++) {
        const unsigned char *sec = payload + s * XA_SECTOR_PAYLOAD;
        /* DecodeADPCMSector, stereo 4-bit path: 18 chunks x 8 blocks */
        for (int c = 0; c < XA_NUM_CHUNKS; c++) {
            const unsigned char *chunk = sec + c * XA_CHUNK_BYTES;
            const unsigned char *headers = chunk + 4;   /* cd_xa.cpp:18 */
            const unsigned char *words = chunk + 16;    /* cd_xa.cpp:19 */
            for (int block = 0; block < 8; block++) {
                unsigned bh = headers[block];            /* cd_xa.cpp:23 */
                int shift = bh & 0xF;
                if (shift > 12) shift = 9;              /* cd_xa.h:55-59 */
                int filt = (int)((bh >> 4) & 0x3);
                int fpos = kXaFilterPos[filt];
                int fneg = kXaFilterNeg[filt];
                int base = c * 224 + (block >> 1) * 56 + (block & 1);
                int incr = 2;                            /* stereo       */
                int pi = (block & 1) * 2;                /* cd_xa.cpp:54 */
                for (int w = 0; w < XA_WORDS_PER_BLOCK; w++) {
                    const unsigned char *o = words + w * 4;
                    unsigned long word_data = (unsigned long)o[0] |
                        ((unsigned long)o[1] << 8) |
                        ((unsigned long)o[2] << 16) |
                        ((unsigned long)o[3] << 24);
                    unsigned nib = (word_data >> (block * 4)) & 0xF;
                    /* (int16_t)(uint16_t)(nibble << 12) >> shift */
                    int sv = (int)((short)(unsigned short)(unsigned short)
                                   (nib << 12));
                    long sample = (long)(sv >> shift);
                    long interp = sample +
                        (last[pi] * fpos + last[pi + 1] * fneg + 32) / 64;
                    last[pi + 1] = last[pi];
                    last[pi] = (int)interp;
                    secsamples[base] = xa_clamp16_(interp);
                    base += incr;
                }
            }
        }
        /* ResampleXAADPCM stereo 37800: 6 input frames -> 7 outputs */
        for (int f = 0; f < 2016; f++) {
            short left = secsamples[f * 2];
            short right = secsamples[f * 2 + 1];
            lring[p] = left;
            rring[p] = right;
            p = (p + 1) & 0x1F;
            if (--sixstep == 0) {                        /* cdrom.cpp:2222 */
                sixstep = 6;
                for (int j = 0; j < 7; j++) {
                    short li = xa_zigzag_interp(lring, kZigzag[j], p);
                    short ri = xa_zigzag_interp(rring, kZigzag[j], p);
                    if (emitted < outFrames)
                        out[emitted++] = (short)((li + ri) / 2);
                }
            }
        }
    }
    *framesOut = (int)emitted;
    return out;
}

/* W124-B4: register a RAW XA-ADPCM payload (the b4-corpus rows' "raw-
 * xa-only" form — payload.xaBytes): the C-side decode of the SAME law
 * the ripper's tools/xa_adpcm.py carries (the SwanStation cd_xa.cpp port
 * above), yielding the mono 44100 PCM the pool consumes.  The registry
 * is idempotent by sfxId (the wav44 rows win first-come). */
int sh1_audio_xa_register_raw(int sfxId, const char *xaB64) {
    if (g_disabled || !xaB64 || !xaB64[0]) return 0;
    for (int i = 0; i < g_xaCount; i++)
        if (g_xa[i].sfxId == sfxId) return 1;    /* idempotent */
    if (g_xaCount >= SH1_AUDIO_MAX_XA) {
        LOG_ERR("sh1_audio: XA registry full (%d) — line %d "
                "dropped\n", SH1_AUDIO_MAX_XA, sfxId);
        return 0;
    }
    int need = (int)(strlen(xaB64) * 3 / 4) + 4;
    unsigned char *raw = (unsigned char *)malloc((size_t)need);
    if (!raw) return 0;
    int nb = sh_b64_decode(xaB64, raw, need);
    short *pcm = NULL;
    int frames = 0;
    if (nb > 0)
        pcm = xa_raw_decode(raw, (size_t)nb, &frames);
    free(raw);
    if (!pcm || frames <= 0) {
        LOG_ERR("sh1_audio: XA sfxId %d: raw payload undecodable"
                " (%s)\n", sfxId,
                (nb % XA_SECTOR_PAYLOAD) ? "not sector-aligned" : "decode");
        free(pcm);
        return 0;
    }
    Sh1AudioXaVoice *x = &g_xa[g_xaCount++];
    x->sfxId = sfxId;
    x->pcm = pcm;
    x->frames = frames;
    x->rate = 44100;              /* the zigzag output-stage form */
    x->audioLength = 0;
    x->speaker[0] = 0;
    return 1;
}

/* register one chara-GLB voiceline payload (the b64 WAV string from the
 * GLB extras; wav44 preferred — the exact CD-ROM output-stage stream —
 * the native wav form rides the SPU-voice resample as the fallback). */
int sh1_audio_xa_register(int sfxId, const char *wavB64) {
    if (g_disabled || !wavB64 || !wavB64[0]) return 0;
    for (int i = 0; i < g_xaCount; i++)
        if (g_xa[i].sfxId == sfxId) return 1;    /* idempotent */
    if (g_xaCount >= SH1_AUDIO_MAX_XA) {
        LOG_ERR("sh1_audio: XA registry full (%d) — line %d "
                "dropped\n", SH1_AUDIO_MAX_XA, sfxId);
        return 0;
    }
    int need = (int)(strlen(wavB64) * 3 / 4) + 4;
    unsigned char *raw = (unsigned char *)malloc((size_t)need);
    if (!raw) return 0;
    int nb = sh_b64_decode(wavB64, raw, need);
    short *pcm = NULL;
    int frames = 0, rate = 0;
    int ok = nb > 0 && xa_wav_parse(raw, nb, &pcm, &frames, &rate);
    free(raw);
    if (!ok) {
        LOG_ERR("sh1_audio: XA sfxId %d: WAV payload unparseable\n",
                sfxId);
        return 0;
    }
    Sh1AudioXaVoice *x = &g_xa[g_xaCount++];
    x->sfxId = sfxId;
    x->pcm = pcm;
    x->frames = frames;
    x->rate = rate;
    x->audioLength = 0;
    x->speaker[0] = 0;
    return 1;
}

/* W137: the line's own gSDXATable[].audioLength, off the same voice row */
void sh1_audio_xa_set_length(int sfxId, int audioLength) {
    for (int i = 0; i < g_xaCount; i++)
        if (g_xa[i].sfxId == sfxId) g_xa[i].audioLength = audioLength;
}

/* the registry census (the caller's diagnostics + the test surface) */
int sh1_audio_xa_count(void) { return g_xaCount; }
int sh1_audio_xa_info(int i, int *sfxId, int *frames, int *rate) {
    if (i < 0 || i >= g_xaCount) return 0;
    if (sfxId) *sfxId = g_xa[i].sfxId;
    if (frames) *frames = g_xa[i].frames;
    if (rate) *rate = g_xa[i].rate;
    return 1;
}

/* ==================================================================== */
/* W134-A9: THE DIALOGUE XA LENGTH QUERY — the message-page gate's own    */
/* law.  The engine gates a page on the XA row's own audioLength field  */
/* (gSDXATable, sd_call.h:262-270 — the VBlank stopwatch auto-stops at   */
/* audioLength + 32 VBlanks, sd_call.c:935 + the expiry :1785-1797);     */
/* twin is the PAYLOAD's own decoded duration — frames/rate are         */
/* populated at REGISTRATION time (xa_wav_parse / xa_raw_decode fill     */
/* both before the row ever enters the registry — never lazily           */
/* mid-cutscene).  Returns the duration in seconds, 0.0 when the line    */
/* is data-only / absent (the caller's own gate treats 0 as             */
/* "no length evidence — keep the extracted ~J seconds").                */
/* ==================================================================== */
static int xa_payload_frames(int sfxId, int *framesOut, int *rateOut) {
    for (int i = 0; i < g_xaCount; i++) {
        if (g_xa[i].sfxId != sfxId) continue;
        if (g_xa[i].frames <= 0 || g_xa[i].rate <= 0) return 0;
        if (framesOut) *framesOut = g_xa[i].frames;
        if (rateOut) *rateOut = g_xa[i].rate;
        return 1;
    }
    return 0;
}

double sh1_audio_dialogue_xa_length(int sfxId) {
    int frames = 0, rate = 0;
    if (g_disabled || sfxId <= 0) return 0.0;
    if (!xa_payload_frames(sfxId, &frames, &rate)) return 0.0;
    return (double)frames / (double)rate;
}

/* the room-side EAGER speaker pass: the room's audio.events[] XA rows
 * with an unregistered payload pull the corpus scan at the room BOOT
 * (the A4 root-cause-D family — the same law the cutscene arm runs
 * over the walk's ids; the shipped corpus carries empty room events
 * so this pass is the future-proofing no-op).  W155: the pull is
 * TARGETED — only the chara GLBs the room's own events[] ids live in
 * open (the voice index maps them); a room with no XA events scans
 * NOTHING at all. */
static void sfx_room_events_eager(const JValue *aud) {
    if (!aud || aud->type != JV_OBJ) return;
    const JValue *evs = jarr(aud, "events");
    int nEv = jcount(evs);
    int ids[128], nIds = 0;
    for (int i = 0; i < nEv; i++) {
        const JValue *ev = jat(evs, i);
        if (!ev || ev->type != JV_OBJ) continue;
        const char *kind = jstr(ev, "kind", "");
        if (!kind || strcmp(kind, "xa")) continue;
        int id = jint(ev, "sfxId", 0);
        if (id < 4096) continue;             /* the SFX family (not XA) */
        if (nIds < 128) ids[nIds++] = id;
    }
    if (nIds <= 0) return;
    int missing = 0;
    for (int i = 0; i < nIds && !missing; i++)
        if (!cs_xa_id_registered(ids[i])) missing = 1;
    if (missing) {
        LOG_DBG("[audio] the eager speaker pass: the ROOM's events[] XA "
               "row carries no staged payload — the corpus scan runs NOW "
               "(the room BOOT, never mid-playback; the A4 root-cause-D "
               "freeze family)\n");
        cs_xa_corpus_scan_ids(ids, nIds);
    }
}

/* ==================================================================== */
/* W153-A: THE COMPLETE SD_Call TASK MAP (sd_call.c:105-149 +            */
/* SD_BranchCTRL :194-262 + Sd_AudioSystemSet :265-304) — the verbatim   */
/* dispatch, every arm the engine ships, nothing more.                    */
/*                                                                        */
/* THE CATEGORY SWITCH — the engine's own HIGH-BYTE form (sd_call.c:108: */
/* `switch ((task >> 8) & 0xFF)`, SD_Call's arg is u32 — the PoC's int  */
/* carries the same domain for every corpus task; a negative int is out- */
/* side the engine's own domain):                                          */
/*   case 0   [0,255]      SD_BranchCTRL (the raw tasks below)           */
/*   case 3/4 [768,1279]   Sd_SetupBgmMidiChannels (the channel-set fam- */
/*                          ily -> sh1_bgm_setup_midi_channels)          */
/*   case 5/6 [1280,1791]  Sd_SfxPlay(task, Q7(0), Q7(0))                */
/*   case 7/8 [1792,2303]  Sd_SfxStopStep(task - 0x200)                 */
/*   case 11/12 [2816,3327] Sd_LastSfxStop                               */
/*   case 16..22 [4096,5887] ONLY  Sd_XaAudioPlayTaskAdd (the XA play   */
/*                          family — the OLD port's `>= 4096` caught     */
/*                          every task above; the engine's last arm      */
/*                          ends at 5887 and there is NO default: > 5887 */
/*                          is the SILENT NO-OP, sd_call.c:148)          */
/* The load families ([32,72) KDT and [160,245) VAB, SD_BranchCTRL :252- */
/* 262) stay outside the port's dispatch: the PoC's staged-payload arm   */
/* IS the corpus's own load surface (the room GLB embeds the VAB/KDT    */
/* payload — the W118 bank law, the W99-G song parse); a load task at    */
/* the PoC's surface is the documented no-op.                            */
/* ==================================================================== */

/* ---- the Sd_AudioSystemSet twin (sd_call.c:265-304) — BranchCTRL 1/2 -- */
/* The engine's mono/stereo rows (the corpus fires: options.c:675 — the
 * OPTIONS screen's audio-type toggle; settings_reset.c:12 — the boot
 * default from the saved config):
 *   task 1 (mono):   SdSetMono();  the CdMix matrix {79, 79, 79, 79}
 *                    (the CD's output-to-SPU routing: SPU-L 79, SPU-R 79);
 *                    volumeSe = Q7_CLAMPED(1.0) = 127; enableStereo = false
 *                    (sd_call.c:271-286);
 *   task 2 (stereo): SdSetStereo(); the CdMix matrix {Q7(1)=127, 0, 127, 0}
 *                    (the CD's L output at full, R at 0 — the engine's own
 *                    hard-panned matrix); volumeSe = 127; enableStereo =
 *                    true (sd_call.c:288-302).
 * THE PORT'S HONEST SURFACE: the mixer is MONO-SUMMED (the W110 single-bus
 * accumulator — every voice sums into ONE mono channel), so the serial
 * channel mode (SdSetMono/SdSetStereo — the libsd CD-serial channel
 * configuration) and the CdMix routing matrix are NON-AUDIBLE in the port:
 * the state is RECORDED verbatim (the enableStereo flag, the volumeSe
 * reset, the CdMix matrix constants — the engine's own values, preserved
 * for the record) and the port does NOT fake stereo. volumeSe (gSDVol-
 * Config.volumeSe — the SE channel's base volume) is a CONSUMED field:
 * the PoC's per-SFX volume rides the VAB row's own chain (the W134-A9
 * SdUtKeyOnV volume law), never a global SE register. The boot state is
 * STEREO (SD_Init -> Sd_AudioSystemSet(true), sd_call.c:310).          */
static int g_sdEnableStereo = 1;      /* g_Sd_AudioWork.enableStereo    */
static int g_sdVolumeSe = 127;        /* gSDVolConfig.volumeSe, Q7_CLAMPED */
static int g_sdCdMix[4] = {127, 0, 127, 0};  /* the boot STEREO matrix   */
static void sh1_audio_system_set(int isStereo) {
    if (!isStereo) {
        /* task 1 (sd_call.c:271-286): SdSetMono + the 79/79/79/79 matrix */
        g_sdCdMix[0] = g_sdCdMix[2] = 79;    /* SPU (L), :275-276 */
        g_sdCdMix[1] = g_sdCdMix[3] = 79;    /* SPU (R), :279-280 */
        g_sdVolumeSe = 127;                  /* volumeSe = Q7_CLAMPED(1)  */
        g_sdEnableStereo = 0;
    } else {
        /* task 2 (sd_call.c:288-302): SdSetStereo + [127,0,127,0] */
        g_sdCdMix[0] = g_sdCdMix[2] = 127;   /* SPU (L), Q7_CLAMPED(1)   */
        g_sdCdMix[1] = g_sdCdMix[3] = 0;     /* SPU (R), :296-297 */
        g_sdVolumeSe = 127;                  /* :300                      */
        g_sdEnableStereo = 1;
    }
    /* CdMix(&vol) (:282/:298) — the CD-to-SPU routing write: the port's
     * record-only surface (one mono-summed bus — the matrix never feeds
     * it; documented, never faked). */
    LOG_DBG("[audio] SD_Call(%d): the audio system set to %s "
           "(Sd_AudioSystemSet, sd_call.c:265-304 — CdMix [%d,%d,%d,%d], "
           "volumeSe %d — the mono-summed port records the state; the "
           "serial channel mode is the mixer's own standing form)\n",
           isStereo ? 2 : 1, isStereo ? "stereo" : "mono",
           g_sdCdMix[0], g_sdCdMix[1], g_sdCdMix[2], g_sdCdMix[3],
           g_sdVolumeSe);
}

/* ---- the muteGame rows (BranchCTRL 3/4, sd_call.c:242-248) ------------ */
/* g_Sd_AudioWork.muteGame (true/false). The engine's own consumer is the
 * PROGRESSIVE globalVolumeGame ramp in Sd_TaskPoolExecute's tail
 * (sd_call.c:1799-1825): while muted, -Q7(1/16) = 8 per task update down
 * from Q7_CLAMPED(1)=127 (16 updates to silence) through SdSetMVol; on
 * unmute, +Q7(1/32) = 4 per update back to 127 (32 updates). The port's
 * EXISTING mute surface is the hard form (sh1_audio_mute — g_muted skips
 * the whole mix walk, mix_frame_at:4825; the W107 host-volume bus era):
 * the rows wire to it and the progressive-ramp divergence is DOCUMENTED
 * (the ramp's own master-domain fade is not modelled on the hard-skip
 * surface). CORPUS: game_sys_states.c:297 (the PAUSE menu's entry) fires
 * task 3; :313/:323 (the unpause + the debug save-combo) fire task 4. */
static void sh1_audio_mute_game(int on) {
    sh1_audio_mute(on);
    LOG_DBG("[audio] SD_Call(%d): muteGame = %s (sd_call.c:242-248 — the "
           "port's existing mute surface, the hard skip; the engine's own "
           "consumer is the progressive globalVolumeGame ramp, "
           "sd_call.c:1799-1825 — documented divergence)\n",
           on ? 3 : 4, on ? "true" : "false");
}

/* ---- the SD_BranchCTRL twin (sd_call.c:194-262) — the raw tasks ------ */
/* The case-0 family, the fall-throughs verbatim. The corpus census
 * (rg over the decomp): 46 sites (the 38 map stop rows + map_msg x2 +
 * game_sys_states x2 + credits x2 + warm_boot x1 + game_boot x1); 16 x2 (map6_s04_2.c:
 * 2338, credits.c:180); 17 x1 (song_control.c:172); 18 x4 (bgm_utils.c:83,
 * bgm_update.c:327, song_control.c:68, credits.c:179); 20 x1 (warm_boot.c:
 * 108 — the warm-reset teardown); 21 x0 (LATENT — the chain ported
 * verbatim anyway); 22 x2 (map0_s00_2.c:1179 — the OPEN cutscene's end,
 * bgm_utils.c:113 — defined, unreferenced); 23 x4 (map0_s01_events.c:459
 * the CAFE END, bgm_utils.c:46/:117, saveload.c:2312); 1/2 (options.c:
 * 675 + settings_reset.c:12); 3/4 (game_sys_states.c:297/:313/:323). */
static void sh1_audio_sd_branch_ctrl(int task) {
    switch (task) {
    case 1:                       /* Set audio to mono (:198-200) */
        sh1_audio_system_set(0);
        break;
    case 2:                       /* Set audio to stereo (:201-204) */
        sh1_audio_system_set(1);
        break;
    case 16:                      /* (:206-209) AllSfxStop + LastSfxStop */
        sh1_audio_sfx_stop_all();  /* the PLAIN form (sd_call.c:680-688) */
        sh1_audio_sfx_stop_last();
        break;
    case 17:                      /* (:211-214) WithRR + LastSfxStop */
        sh1_audio_sfx_stop_all_rr();  /* Sd_AllSfxWithRRStop (:690-698) */
        sh1_audio_sfx_stop_last();
        break;
    case 18:                      /* (:216-218) Sd_BgmStopTaskAdd */
        sh1_bgm_stop_task_add();
        break;
    case 21:                      /* (:220-221) WithRR — FALLS THROUGH     */
        sh1_audio_sfx_stop_all_rr();  /* Sd_AllSfxWithRRStop (:690-698) */
        /* fall through */
    case 20:                      /* (:223-226) AllSfxStop + LastSfxStop */
        sh1_audio_sfx_stop_all(); /* + BgmStopTaskAdd — FALLS THROUGH    */
        sh1_audio_sfx_stop_last();
        sh1_bgm_stop_task_add();
        /* fall through */
    case 19:                      /* (:228-230) Sd_XaAudioStopTaskAdd   */
        sh1_audio_dialogue_xa_stop();
        break;
    case 22:
        /* (:232-236) bgmFadeSpeed = 1 — the engine's own arm falls
         * through to `default: break` (a no-op tail, :235-236 — the
         * switch's own quirk, case 23 sits AFTER the default); the port
         * spells the same net behavior as its own break. */
        sh1_bgm_fade_to_silence_speed1();
        break;
    case 23:                      /* (:238-240) bgmFadeSpeed = 2 — the */
        /* W135-A7 law: the 1.5/s master ramp to Sd_BgmStopStep
         * (sd_call.c:1739-1763 + :760-766; the corpus fire: the CAFE
         * default-clause row, map0_s01_events.c:459). */
        sh1_bgm_fade_to_silence();
        break;
    case 3:                       /* (:242-244) muteGame = true */
        sh1_audio_mute_game(1);
        break;
    case 4:                       /* (:246-248) muteGame = false */
        sh1_audio_mute_game(0);
        break;
    default:
        break;                     /* the engine's own default arm — the
                                  * raw tasks outside the rows above are
                                  * the load families' pool adds (:251-
                                  * 262, documented no-ops at this
                                  * surface) */
    }
}

int  sh1_audio_dialogue_xa_fire(int sfxId);   /* defined below (W122) */
void sh1_audio_dialogue_xa_stop(void);         /* defined below (W122) */
void sh1_audio_sd_call(int task) {
    /* the engine's own category switch — the HIGH byte (sd_call.c:108) */
    switch ((task >> 8) & 0xFF) {
    case 0:            /* [0,255]: BranchCTRL (sd_call.c:111-113) */
        sh1_audio_sd_branch_ctrl(task);
        return;
    case 3: case 4:    /* [768,1279]: SetupBgmMidiChannels (:115-119) */
        sh1_bgm_setup_midi_channels(task);
        return;
    case 5: case 6:    /* [1280,1791]: Sd_SfxPlay(task,Q7(0),Q7(0)) */
        sh1_audio_sfx_play(task, 0, 0);      /* sd_call.c:121-125 */
        return;
    case 7: case 8:    /* [1792,2303]: Sd_SfxStopStep(task-0x200) */
        sh1_audio_sfx_stop(task - 0x200);    /* sd_call.c:127-131 */
        return;
    case 11: case 12:  /* [2816,3327]: Sd_LastSfxStop (:133-137) */
        sh1_audio_sfx_stop_last();
        return;
    case 16: case 17: case 18: case 19: case 20: case 21: case 22:
        /* [4096,5887] ONLY — Sd_XaAudioPlayTaskAdd (sd_call.c:139-148;
         * the last arm carries no break in the engine — the switch ends,
         * and there is NO default: a task > 5887 falls out SILENT) */
        sh1_audio_dialogue_xa_fire(task);
        return;
    }
    /* > 5887 (or the unlisted high bytes 1/2/9/10/13-15/23..): the
     * engine's own silent no-op (no default arm, sd_call.c:148) */
}

/* W135-A6: THE BGM CROSSFADE / NEW-SONG ROW FIRE (the walk's
 * sem_enter_step site routes here). The engine's verbatim laws:
 *   Bgm_CrossfadeToTrack (bgm_utils.c:24-65) — case 0: Sd_ActiveBgmCheck
 *     (song_control.c:0x800358A8 — `bgmIdx != g_GameWork.bgmIdx`) is
 *     FALSE when the target IS the active song -> the sub-machine jumps
 *     straight to case 3: NOTHING fires; otherwise the mute request +
 *     SD_Call(23) fade, then Sd_BgmSet at the pool drain;
 *   Bgm_NewSongPlay (bgm_utils.c:14-22) — the same already-active
 *     reject, else the IMMEDIATE Sd_BgmSet.
 * W181 (S3, sub-bug 3): law 2 = the CHAIN-MASTER class — the master's
 * own Bgm_CrossfadeToTrack past the finale (func_800E3390 case 6,
 * map7_s03_3.c:5365), fired at the walk END: the CROSSFADE form (not
 * the new-song form), and Track40 is already active from LAST3's own
 * case-21 Bgm_NewSongPlay (:6262) -> the engine's no-op branch below.
 * The port: the armed bed's identity (sh1_bgm_track) is the compare;
 * the target's payload is sh1_bgm's pending slot (staged at the arm);
 * a row without a payload fires as the trace-only event. */
void sh1_audio_bgm_track_switch(const char *track, int law) {
    if (!track || !track[0]) return;
    const char *fn = law == 1 ? "Bgm_NewSongPlay" : "Bgm_CrossfadeToTrack";
    const char *cur = sh1_bgm_track();
    if (cur && cur[0] && strcmp(cur, track) == 0) {
        LOG_DBG("[bgm] %s(%s) — the ALREADY-ACTIVE branch (Sd_ActiveBgm"
               "Check false, %s): the target IS this segment's armed "
               "song — no switch\n", fn, track,
               law == 1 ? "bgm_utils.c:16-19" : "bgm_utils.c:34-38");
        return;
    }
    if (!sh1_bgm_pending_is(track)) {
        LOG_DBG("[bgm] %s(%s) — the target's payload is not staged (the "
               "data-only row: no crossfades[].bgm embed for this boot) "
               "— the trace-only fire\n", fn, track);
        return;
    }
    /* W181: the fire's own slot splice (the Sd_BgmSet argument is the
     * FIRED target, bgm_utils.c:56 — the queue's front becomes it) */
    sh1_bgm_pending_select(track);
    if (law == 1)
        sh1_bgm_new_song_now();
    else
        sh1_bgm_crossfade_begin();
}

/* the W134-A9 dispatch harness (the FOGPOC_ADSRDUMP/FOGPOC_MAPEVENT
 * precedent): FOGPOC_SFXTEST="id,id,.." dispatches each task through
 * sh1_audio_sd_call at the room boot (the prints are the law lines the
 * gate asserts); FOGPOC_SFXXA=<id> prints the dialogue XA length query
 * (the page-gate API surface). */
static void sfx_dispatch_selftest(void) {
    const char *e = getenv("FOGPOC_SFXTEST");
    if (e && e[0]) {
        char list[256];
        snprintf(list, sizeof(list), "%s", e);
        char *cur = list;
        while (*cur) {
            char *end = NULL;
            long id = strtol(cur, &end, 10);
            if (end == cur) break;
            cur = end;
            while (*cur == ',' || *cur == ' ') cur++;
            if (id <= 0) continue;
            sh1_audio_sd_call((int)id);
        }
    }
    /* W136-T3: the pan law's listener basis — FOGPOC_SFXVIEW="rx,ry,rz"
     * stages the view matrix's FIRST COLUMN (the camera right axis,
     * Vc_StereoBalanceGet's own input, vc_util.c:384-385) for the
     * positional fires below; the default (absent) is the mono form. */
    const char *vw = getenv("FOGPOC_SFXVIEW");
    if (vw && vw[0]) {
        char vbuf[128];
        snprintf(vbuf, sizeof(vbuf), "%s", vw);
        double rx = 0, ry = 0, rz = 0;
        char *p = strtok(vbuf, ",");
        if (p) { rx = atof(p); p = strtok(NULL, ","); }
        if (p) { ry = atof(p); p = strtok(NULL, ","); }
        if (p) { rz = atof(p); }
        sh1_audio_sfx_listener_view(rx, ry, rz);
        printf("[sfx] listener view column staged (%.1f, %.1f, %.1f) — "
               "the pan law armed (Vc_StereoBalanceGet, vc_util.c:361-388)"
               "\n", rx, ry, rz);
    }
    /* the positional form's own proof arm (Sfx_WithFlagsPlay — the 2^-x
     * distance attenuation, sfx.c:151-204): FOGPOC_SFXAT="id,x,y,z"
     * fires at full source volume from the position */
    const char *at = getenv("FOGPOC_SFXAT");
    if (at && at[0]) {
        char buf[128];
        snprintf(buf, sizeof(buf), "%s", at);
        int id = 0;
        double x = 0, y = 0, z = 0;
        char *p = strtok(buf, ",");
        if (p) { id = atoi(p); p = strtok(NULL, ","); }
        if (p) { x = atof(p); p = strtok(NULL, ","); }
        if (p) { y = atof(p); p = strtok(NULL, ","); }
        if (p) { z = atof(p); }
        if (id > 0)
            sh1_audio_sfx_play_at(id, 255, x, y, z);
    }
    const char *x = getenv("FOGPOC_SFXXA");
    if (x && x[0]) {
        long id = strtol(x, NULL, 10);
        int frames = 0, rate = 0;
        double len = sh1_audio_dialogue_xa_length((int)id);
        (void)xa_payload_frames((int)id, &frames, &rate);
        printf("[xa] length query sfxId %ld: %.6f s (%d frames @ %d Hz)%s\n",
               id, len, frames, rate,
               len > 0.0 ? "" : " — data-only / not staged");
    }
}

/* ==================================================================== */
/* W114 (TASK-1): the SPEAKER-STAGING corpus scan — the payload-gap fix.  */
/*                                                                        */
/* THE ENGINE'S OWN LAW: a cutscene driver stages the SPEAKER chara by   */
/* its own hard-coded call, NOT through the DMS's chara roster —         */
/* func_800E9260(Chara_Incubator, 1) in func_800E4714's block           */
/* (map7_s03_3.c:5968's 4696 site), func_800E9260(Chara_EndingCybil, 5)  */
/* (the ENDC driver's 4698 site, map7_s03_3.c:7104), func_800E9260(      */
/* Chara_BloodyIncubator, 5) at the ENDAB scene head (the 4708 site,     */
/* map7_s03_3.c:7330), Chara_Spawn(Chara_Cybil...) (the CAFE 4108 site, */
/* map0_s01_events.c:40). The PoC's auto-actor law loads ONLY the DMS   */
/* roster's own entries (LAST5 = HERO/MAR/DARI/LIGH/L_IN — no SIBYL for  */
/* the EndingCybil speaker; LAST12/LAST3 stage MAR.glb, which carries    */
/* NO voices; ENDAA's roster has no BAR), so five sites' payloads never  */
/* registered and the rows sat data-only — the "most voicelines are      */
/* missing" family. The AUDIO side now stages the payload itself: a      */
/* one-time scan of the staged chara corpus (every .glb under            */
/* glbs_chara — the owner's embed law: every line's WAV payload lives    */
/* in the chara's own GLB extras) registers EVERY corpus voiceline; the  */
/* resolve then binds by sfxId exactly as the staged path does. A user's */
/* explicit --chara staging still wins (the register is idempotent,      */
/* first-come).                                                          */
/*                                                                        */
/* W155 (the lazy-voice law): the scan is now FILTERED — the callers pass */
/* the ids they actually need (the cutscene arm's walk ids, the room     */
/* events[] rows, the map-event machine's rows, the resolve/fire gap     */
/* laws) and a tiny ripper-side VOICE INDEX (voice_index.json beside the */
/* chara corpus) resolves each id to its chara GLB, so ONLY the required */
/* GLBs open at boot (the full 38-GLB / ~376 MB sweep was the owner's    */
/* "slow loading time" report).  The full sweep stays the fallback —     */
/* no index, an unmapped id, an id still missing after the targeted      */
/* pass, or the explicit --scan-all flag — so nothing that resolved      */
/* under the sweep can resolve differently under the filter.              */
/* ==================================================================== */
static int s_xaCorpusScanned = 0;
/* W155 (the canonical log law): the corpus scan's completion counters —
 * ONE aggregate INFO line at the scan's end replaces the per-GLB lines
 * at the default tier (the per-GLB form rides --verbose).  Log-only
 * bookkeeping: the scan/registration logic itself is untouched (the
 * W155 lazy-scan twin owns that side). */
static int s_xaCorpusGlbs = 0, s_xaCorpusRows = 0, s_xaCorpusReg = 0;
static int s_xaCorpusRawXa = 0, s_xaCorpusWav44 = 0;
static int s_xaCorpusDataOnly = 0, s_xaCorpusFailed = 0;

/* W155: returns the rows registered from this GLB (the ok count — the
 * idempotent re-registers count too, exactly the old aggregate line's
 * "reg"); the scan's ONE always-on summary names the GLBs + these. */
static int cs_xa_corpus_register(const char *path) {
    Glb g;
    if (!glb_open(&g, path)) return 0;
    const JValue *scenes = jarr(g.json, "scenes");
    const JValue *sceneDef = jat(scenes, jint(g.json, "scene", 0));
    const JValue *chInfo = jget(jget(sceneDef, "extras"), "chara");
    const JValue *voices = jarr(chInfo, "voices");
    int n = jcount(voices);
    /* W143 (the owner's log prune): ONE aggregate line per chara GLB —
     * the per-row form was the corpus-scan half of the 617-line boot
     * spam.  Per-row detail rides --verbose (FOGPOC_VERBOSE); failed
     * registrations stay loud.  W155: the aggregate line itself joins
     * the per-row detail under --verbose — the always-on surface is
     * now ONE summary per scan (see cs_xa_corpus_scan below). */
    int reg = 0, rawXa = 0, wav44 = 0, failed = 0, dataOnly = 0;
    for (int i = 0; i < n; i++) {
        const JValue *v = jat(voices, i);
        if (!v || v->type != JV_OBJ) continue;
        const JValue *p = jget(v, "payload");
        if (!p || p->type != JV_OBJ) { dataOnly++; continue; }  /* the data-only line */
        const char *b64 = jstr(p, "wav44", NULL);
        if (!b64) b64 = jstr(p, "wav", NULL);
        /* W124-B4: the raw-xa-only form — the b4-corpus rows carry the
         * byte-exact XA sound-group payload (the PS1-faithful form; the
         * C-side SwanStation decode registers it exactly like the wav44
         * rows). */
        const char *xab64 = NULL;
        if (!b64 || !b64[0]) {
            xab64 = jstr(p, "xaBytes", NULL);
            if (!xab64 || !xab64[0]) { dataOnly++; continue; }
        }
        int sfxId = jint(v, "sfxId", 0);
        if (sfxId <= 0) continue;
        int ok = 0;
        sh1_perf_enter(SH1_PERF_XA_REG);   /* W128-F: b64 + ADPCM decode */
        if (xab64)
            ok = sh1_audio_xa_register_raw(sfxId, xab64);
        else
            ok = sh1_audio_xa_register(sfxId, b64);
        sh1_perf_exit();
        if (ok) {
            sh1_audio_xa_set_length(sfxId, jint(v, "engineTicks", 0));
            reg++;
            if (xab64) rawXa++; else wav44++;
            if (sh1_log_verbose())
                printf("[audio] chara voiceline registered from %s: sfxId %d "
                       "(%s, %s, %.1f s) [the corpus scan]%s\n", path, sfxId,
                       jstr(v, "sfxEnum", "?"), jstr(v, "speaker", "?"),
                       jnum(v, "durationSec", 0.0),
                       xab64 ? " [the raw-xa form]" : "");
        } else {
            failed++;
            LOG_ERR("[audio] voiceline REGISTER FAILED from %s: sfxId %d "
                   "(%s, %s)\n", path, sfxId,
                   jstr(v, "sfxEnum", "?"), jstr(v, "speaker", "?"));
        }
    }
    if (n > 0)
        LOG_DBG("[audio] chara voices (corpus scan): %s — %d/%d rows "
               "(%d raw-xa, %d wav44, %d data-only)%s\n",
               path, reg, n, rawXa, wav44, dataOnly,
               failed ? " — FAILED REGISTRATIONS ABOVE" : "");
    s_xaCorpusGlbs++;   /* W155: the scan-completion aggregate's input */
    s_xaCorpusRows += n; s_xaCorpusReg += reg; s_xaCorpusRawXa += rawXa;
    s_xaCorpusWav44 += wav44; s_xaCorpusDataOnly += dataOnly;
    s_xaCorpusFailed += failed;
    glb_close(&g);
    return reg;
}

/* W155: the lazy-voice scan state.  Idempotency is PER FILE now (the old
 * once-per-process s_xaCorpusScanned flag made every later trigger a dir
 * re-listing for nothing): a scanned-basename set carries what already
 * opened, the registry itself was always idempotent (sh1_audio_xa_
 * register's first-come early return), and the voice index caches for
 * the process.  s_xaCorpusScanned itself stays as the marker the FIRST
 * full sweep sets (the diagnostics surface: "the sweep already ran"). */
#define CS_XA_SCANNED_MAX 96
static char s_xaScanned[CS_XA_SCANNED_MAX][32];   /* the opened GLB names */
static int  s_nXaScanned = 0;
static JValue *s_voiceIndexRoot = NULL;          /* the id -> GLB map tree */
static const JValue *s_voiceIndex = NULL;         /* its "voices" object   */
static int  s_voiceIndexTried = 0;
static int  g_scanAll = 0;             /* --scan-all: the explicit sweep   */

void sh1_audio_scan_all_set(int on) { g_scanAll = on ? 1 : 0; }

static int cs_xa_scanned_has(const char *name) {
    for (int i = 0; i < s_nXaScanned; i++)
        if (!strcmp(s_xaScanned[i], name)) return 1;
    return 0;
}
static void cs_xa_scanned_add(const char *name) {
    if (cs_xa_scanned_has(name)) return;
    if (s_nXaScanned >= CS_XA_SCANNED_MAX) return;   /* the cap: no dedupe */
    snprintf(s_xaScanned[s_nXaScanned++], 32, "%s", name);
}

/* the scan's two probe dirs — the SAME law the W114 sweep always had
 * (W115: + the BOOTED GLB's own dir — sh1_main_glb_dir().  On the
 * ANDROID twin the chara GLBs sit BESIDE the booted room GLB (the flat
 * assets staging; the JNI passes --input <filesDir>/sh1 but never
 * chdir's, so a CWD-relative "glbs_chara" can never resolve on-device)
 * — without this dir the speaker corpus scan finds nothing on-device
 * and EVERY voiceline sits data-only (the "most voicelines missing"
 * family).  Desktop boots: the booted GLB's dir is the repo/zip root —
 * the same place glbs_chara already lives, a harmless duplicate probe). */
static void cs_xa_scan_dirs(const char *dirs[3], int *nd) {
    int n = 0;
    dirs[n++] = "glbs_chara";
    {
        const char *boot = sh1_main_glb_dir();
        if (boot) dirs[n++] = boot;
    }
    *nd = n;
}

/* the W155 VOICE INDEX — the tiny ripper-side sidecar beside the chara
 * corpus (glbs_chara/voice_index.json, {"schema":"SH1X-VOICEINDEX",
 * "voices":{"<sfxId>":"<GLB basename>"}} — a few KB).  Emitted by
 * tools/ilm2gltf.py --all-chara (the chara factory's own emission data,
 * no GLB re-writing) or regenerated for any staged vintage by
 * tools/gen_voice_index.py (reads the GLBs' extras.chara.voices[] rows
 * and writes the sidecar alone).  Probed from the SAME two dirs the
 * sweep lists (the Android twin's flat staging carries it beside the
 * room GLB); absent or unparsable => no index, and every caller falls
 * back to the full sweep — the pre-W155 law verbatim.  The parsed tree
 * is kept for the process (a boot-time table, freed never — the same
 * lifetime class as the staged VAB bank). */
static void cs_xa_voice_index_load(void) {
    if (s_voiceIndexTried) return;
    s_voiceIndexTried = 1;
    const char *dirs[3];
    int nd = 0;
    cs_xa_scan_dirs(dirs, &nd);
    for (int d = 0; d < nd && !s_voiceIndex; d++) {
        char cand[600];
        snprintf(cand, sizeof(cand), "%s/voice_index.json", dirs[d]);
        long len = 0;
        unsigned char *buf = read_whole_file(cand, &len);
        if (!buf) continue;
        JValue *root = json_parse((const char *)buf, (size_t)len);
        free(buf);
        if (!root) continue;
        const JValue *v = jget(root, "voices");
        if (v && v->type == JV_OBJ) {
            s_voiceIndexRoot = root;      /* owns the tree (never freed) */
            s_voiceIndex = v;
            if (sh1_log_verbose())
                printf("[audio] voices: the voice index %s — %d mapped id(s)"
                       " (the W155 lazy-scan map)\n", cand, v->count);
        } else {
            jfree(root);
        }
    }
}

static const char *cs_xa_voice_index_name(int sfxId) {
    cs_xa_voice_index_load();
    if (!s_voiceIndexRoot || !s_voiceIndex) return NULL;
    char key[16];
    snprintf(key, sizeof(key), "%d", sfxId);
    const JValue *v = jget(s_voiceIndex, key);
    if (!v || v->type != JV_STR || !v->str || !v->str[0]) return NULL;
    return v->str;
}

static int cs_xa_id_registered(int sfxId) {
    for (int k = 0; k < g_xaCount; k++)
        if (g_xa[k].sfxId == sfxId) return 1;
    return 0;
}

/* a monotonic read for the scan's own summary line (the sh1_perf.c zone
 * table is the profiler's; the summary wants its own elapsed ms even
 * when FOGPOC_STALLTAB is unset).  Same form as perf_now() (QPC on
 * Windows, CLOCK_MONOTONIC elsewhere). */
static double cs_xa_scan_now(void) {
#ifdef _WIN32
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + 1.0e-9 * (double)ts.tv_nsec;
#endif
}
static double cs_xa_scan_now_s(void) {
#ifdef _WIN32
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return (double)f.QuadPart;
#else
    return 1.0;
#endif
}

/* ==================================================================== */
/* W155: THE FILTERED CORPUS SCAN.  want = the chara-GLB basenames to     */
/* open (NULL / nWant <= 0 = the full sweep, the W114 law verbatim).      */
/* Only the named GLBs are opened+registered; the per-GLB aggregate line  */
/* rides --verbose (W143's prune law) and ONE always-on summary per scan  */
/* names what opened, the rows registered, and the elapsed ms (the       */
/* owner's evidence surface for the lazy-loading fix).  Idempotency:      */
/* per FILE (the scanned-name set) — a second trigger with new names     */
/* opens those, a re-trigger with old names costs a dir probe at most.   */
/* ==================================================================== */
static void cs_xa_corpus_scan(const char *const *want, int nWant) {
    sh1_perf_enter(SH1_PERF_CORPUS_SCAN);   /* W128-F: the chara-GLB sweep */
    double t0 = cs_xa_scan_now();
    const char *dirs[3];
    int nd = 0;
    cs_xa_scan_dirs(dirs, &nd);
    /* the summary's material: the GLBs opened THIS call + their rows */
    char names[CS_XA_SCANNED_MAX][32];
    int rows[CS_XA_SCANNED_MAX];
    int opened = 0, nReg = 0;
    int swept = (want == NULL || nWant <= 0);
    if (swept) {
        if (s_xaCorpusScanned) { sh1_perf_exit(); return; }
        s_xaCorpusScanned = 1;
        for (int d = 0; d < nd; d++) {
#ifndef _WIN32
            DIR *dp = opendir(dirs[d]);
            if (!dp) continue;
            struct dirent *e;
            while ((e = readdir(dp)) != NULL) {
                size_t nl = strlen(e->d_name);
                if (nl < 5 || strcmp(e->d_name + nl - 4, ".glb")) continue;
                char base[32];
                snprintf(base, sizeof(base), "%s", e->d_name);
                char *dot = strrchr(base, '.');
                if (dot) *dot = 0;      /* the basename (no .glb) */
                if (cs_xa_scanned_has(base)) continue;
                char cand[600];
                snprintf(cand, sizeof(cand), "%s/%s", dirs[d], e->d_name);
                int r = cs_xa_corpus_register(cand);
                cs_xa_scanned_add(base);
                if (opened < CS_XA_SCANNED_MAX) {
                    snprintf(names[opened], 32, "%s", base);
                    rows[opened++] = r;
                }
                nReg += r;
            }
            closedir(dp);
#else
            char pat[600];
            snprintf(pat, sizeof(pat), "%s/*.glb", dirs[d]);
            WIN32_FIND_DATAA fd;
            HANDLE h = FindFirstFileA(pat, &fd);
            if (h == INVALID_HANDLE_VALUE) continue;
            do {
                char base[32];
                snprintf(base, sizeof(base), "%s", fd.cFileName);
                char *dot = strrchr(base, '.');
                if (dot) *dot = 0;
                if (cs_xa_scanned_has(base)) continue;
                char cand[600];
                snprintf(cand, sizeof(cand), "%s/%s", dirs[d], fd.cFileName);
                int r = cs_xa_corpus_register(cand);
                cs_xa_scanned_add(base);
                if (opened < CS_XA_SCANNED_MAX) {
                    snprintf(names[opened], 32, "%s", base);
                    rows[opened++] = r;
                }
                nReg += r;
            } while (FindNextFileA(h, &fd));
            FindClose(h);
#endif
        }
    } else {
        for (int i = 0; i < nWant; i++) {
            if (!want[i] || !want[i][0]) continue;
            if (cs_xa_scanned_has(want[i])) continue;
            for (int d = 0; d < nd; d++) {
                char cand[600];
                snprintf(cand, sizeof(cand), "%s/%s.glb", dirs[d], want[i]);
                FILE *f = fopen(cand, "rb");
                if (!f) continue;
                fclose(f);
                int r = cs_xa_corpus_register(cand);
                cs_xa_scanned_add(want[i]);
                if (opened < CS_XA_SCANNED_MAX) {
                    snprintf(names[opened], 32, "%s", want[i]);
                    rows[opened++] = r;
                }
                nReg += r;
                break;
            }
        }
    }
    if (opened > 0) {
        /* W155: ONE always-on summary per scan — the per-GLB aggregate
         * lines are --verbose now; this line is the boot's own evidence
         * (which GLBs opened, how many rows registered, what it cost). */
        double ms = (cs_xa_scan_now() - t0) / cs_xa_scan_now_s() * 1000.0;
        if (ms < 0.0) ms = 0.0;
        /* W181: list starts EMPTY — a sweep whose every GLB registers 0
         * rows (a room-GLB-only corpus: no staged chara GLBs anywhere)
         * writes NOTHING into list below (every row hits the rows[i]==0
         * continue), and the old uninitialized buffer printed whatever
         * stack bytes preceded this frame — garbage bytes (non-UTF8
         * included, stable per binary/argv) hit the always-on summary
         * line and crashed text-mode consumers of the log (bgm_layer_
         * test's CAFE leg: subprocess text=True decode, UnicodeDecode
         * Error — reproduced 6/6 on the room-only corpus). The empty-
         * string summary ("— 6 GLB(s) opened, 0 rows") is the truthful
         * line for that corpus. */
        char list[1200] = "";
        int off = 0;
        for (int i = 0; i < opened && off < (int)sizeof(list) - 40; i++) {
            /* the sweep's voiceless GLBs carry no registration evidence —
             * the opened count already tells them; a TARGETED miss stays
             * named (the index pointed at it — worth seeing) */
            if (swept && rows[i] == 0) continue;
            int w = snprintf(list + off, sizeof(list) - (size_t)off,
                             "%s%s %d rows", i ? ", " : "", names[i],
                             rows[i]);
            if (w < 0) break;
            off += w;
        }
        printf("[audio] voices (corpus scan%s): %s — %d GLB(s) opened, "
               "%d rows, %.0f ms\n",
               swept ? ": full sweep" : "", list, opened, nReg, ms);
    }
    sh1_perf_exit();   /* W128-F: CORPUS_SCAN */
    /* W155 (the canonical log law): the audio-scan COMPLETION — ONE
     * aggregate INFO line (major milestone).  The per-GLB lines ride
     * --verbose (LOG_DBG above); failures stay loud (LOG_ERR above). */
    if (s_xaCorpusGlbs > 0)
        LOG_INFO("[audio] chara voices corpus scan: %d GLB(s) — %d/%d rows registered (%d raw-xa, %d wav44, %d data-only)%s\n",
                 s_xaCorpusGlbs, s_xaCorpusReg, s_xaCorpusRows,
                 s_xaCorpusRawXa, s_xaCorpusWav44, s_xaCorpusDataOnly,
                 s_xaCorpusFailed ? " — FAILED REGISTRATIONS ABOVE" : "");
}

/* W155: the id-driven targeted form the five call sites use — resolve
 * each NEEDED sfxId through the voice index and scan ONLY the chara
 * GLBs the lines live in.  The full sweep stays the explicit fallback,
 * exactly the three cases the lazy law allows:
 *   --scan-all (the old behavior on demand);
 *   no index / an id the index does not map (the sidecar is absent, or
 *     the id belongs to a GLB the sidecar never knew — a synthetic row
 *     embedded in the booted room GLB itself);
 *   an id STILL unregistered after the targeted pass (the belt-and-
 *     braces contract: nothing that ever resolved under the sweep can
 *     resolve differently under the filter).
 * Ids already registered cost nothing — a cutscene whose lines are all
 * staged (the auto-actor roster's own registration) scans NOTHING. */
static void cs_xa_corpus_scan_ids(const int *ids, int nIds) {
    if (nIds <= 0 || !ids) return;
    int needed = 0;
    for (int i = 0; i < nIds; i++)
        if (ids[i] > 0 && !cs_xa_id_registered(ids[i])) needed++;
    if (!needed) return;              /* nothing missing — no scan at all */
    if (g_scanAll) { cs_xa_corpus_scan(NULL, 0); return; }
    const char *names[24];
    int nNames = 0, mapped = 1;
    for (int i = 0; i < nIds && mapped; i++) {
        if (ids[i] <= 0 || cs_xa_id_registered(ids[i])) continue;
        const char *nm = cs_xa_voice_index_name(ids[i]);
        if (!nm) { mapped = 0; break; }       /* the mapping miss */
        int dup = 0;
        for (int k = 0; k < nNames && !dup; k++)
            if (!strcmp(names[k], nm)) dup = 1;
        if (dup) continue;
        if (nNames >= 24) { mapped = 0; break; }   /* over the cap: sweep */
        names[nNames++] = nm;
    }
    if (!mapped || nNames == 0) { cs_xa_corpus_scan(NULL, 0); return; }
    cs_xa_corpus_scan(names, nNames);
    /* the belt-and-braces re-check: an id STILL missing after the
     * targeted pass pulls the one full sweep (a genuinely data-only row
     * stays data-only after it — the ripper's data-only row contract;
     * the per-file set makes every later demand a no-open re-list at
     * most). */
    for (int i = 0; i < nIds; i++)
        if (ids[i] > 0 && !cs_xa_id_registered(ids[i])) {
            cs_xa_corpus_scan(NULL, 0);
            break;
        }
}

/* ==================================================================== */
/* W117-A: the shared XA pool binding — one law, two callers (the        */
/* cutscene events rows + the map-event state-machine rows below).        */
/* The engine's own XA volume law — the FULL chain, BOTH Q7 multi-       */
/* plications (Sd_XaAudioPlayTaskAdd's XaLoadState_Initialize step,      */
/* sd_call.c:862-904, the volume switch :868-898): the switch runs on xaAudioIdxCheck = sfx &        */
/* 0xFFF — the TABLE INDEX (sd_call.c:830; SD_Call(4664) -> 568) —       */
/* NOT the raw enum: 723/725 -> 50, 724 -> 40, the 53/56/596..606       */
/* family -> Sd_SeVolumeGet(84) = Q7_MULT(84, globalVolumeSe) with the   */
/* boot default globalVolumeSe = Q7(1.0)-1 = 127 (sd_call.c:315) -> 83,  */
/* everything else -> 84.  Then Sd_XaVolumeSet(vol,vol) (:900-901) ->    */
/* SdSetSerialVol(0, Q7_MULT(vol, globalVolumeXa), ...) with the boot    */
/* default globalVolumeXa = Q7(1.0)-1 = 127 (sd_call.c:317) — the SECOND */
/* multiplication the W117 audit's P2 found dropped (the PoC applied one */
/* gain and ran every line 1-2 LSB hot): default 84 -> (84*127)>>7 =    */
/* 83, the 53-family 83 -> (83*127)>>7 = 82 (TWO mults), 723/725 50 ->  */
/* 49, 724 40 -> 39 (Q7_MULT = (a*b)>>7, fixed_point.h:168/85).  The     */
/* Q7 serial volume lands in the SPU CD-volume register at voll<<8       */
/* (SdSetSerialVol smf_snd.c:473-486) -> swanstation's ApplyVolume      */
/* (cd*vol)>>15 (spu.h:309) = Q7/128 exactly — the gain below is the    */
/* engine's own serial-input level, all branches.                        */
/* Returns the pool voice index, or -1 (no registered payload / pool full */
/* / alloc fail — the caller keeps the row data-only).                     */
/* ==================================================================== */
/* ==================================================================== */
/* W153-A: THE PER-LINE XA SERIAL VOLUME — the engine's own switch        */
/* (Sd_XaAudioPlay's XaLoadState_Initialize, sd_call.c:868-898) plus the  */
/* register multiplication (Sd_XaVolumeSet -> SdSetSerialVol's Q7_MULT(  */
/* vol, globalVolumeXa), sd_call.c:900-901/:1170-1173, the boot default   */
/* globalVolumeXa = Q7(1.0)-1 = 127, sd_call.c:317) — the serial-input     */
/* volume the SPU actually applies (the register's voll<<8 -> swanstation */
/* ApplyVolume (cd*vol)>>15, spu.h:309 = Q7/128 exactly). ONE law, TWO     */
/* consumers: the pool bind (the gain) and the play's Initialize write    */
/* (sd_call.c:900: EVERY play resets volumeXa = volumeXaToSet = the line's */
/* value — the stop machine's fade must never bleed into a re-keyed      */
/* line).                                                                 */
/* ==================================================================== */
static int xa_line_serial_vol(int sfxId) {
    int xaIdx = sfxId & 0xFFF;   /* sd_call.c:830/:868 */
    int volXa = 84;              /* the default branch                 */
    switch (xaIdx) {
    case 723: case 725: volXa = 50; break;
    case 724:           volXa = 40; break;
    case 53: case 56: case 596: case 597: case 598: case 600:
    case 602: case 612: case 614: case 620: case 657: case 606:
        volXa = (84 * 127) >> 7;   /* Sd_SeVolumeGet(84) = 83 (one mult) */
        break;
    default: break;
    }
    return (volXa * 127) >> 7;     /* Q7_MULT(volXa, globalVolumeXa=127)  */
}

static int xa_pool_bind(int sfxId) {
    int x = -1;
    for (int k = 0; k < g_xaCount; k++)
        if (g_xa[k].sfxId == sfxId) { x = k; break; }
    if (x < 0) return -1;
    if (g_voiceCount >= SH1_AUDIO_VOICE_POOL) {
        LOG_ERR("sh1_audio: voice pool full — XA row sfxId %d "
                "dropped\n", sfxId);
        return -1;
    }
    Sh1AudioVoice *v = &g_voices[g_voiceCount];
    memset(v, 0, sizeof(*v));
    v->pcm = (short *)malloc((size_t)g_xa[x].frames * sizeof(short));
    if (!v->pcm) return -1;
    memcpy(v->pcm, g_xa[x].pcm, (size_t)g_xa[x].frames * sizeof(short));
    v->frames = g_xa[x].frames;
    v->rate = g_xa[x].rate;
    {
        /* W117 (audit P2 #5): the SECOND Q7 multiplication — Sd_XaVolume-
         * Set(vol,vol) (sd_call.c:900-901) -> SdSetSerialVol(0, Q7_MULT(vol,
         * globalVolumeXa), ...) (:1170-1172) with the boot default global-
         * VolumeXa = 127 (sd_call.c:317): default 84->83, the 53-family
         * 83->82, 723/725 50->49, 724 40->39 — the serial-input volume
         * the SPU actually applies (SdSetSerialVol's voll<<8 -> swan-
         * station ApplyVolume (cd*vol)>>15, spu.h:309 = Q7/128).  The old
         * form stopped at the first multiplication: every line ran 1-2
         * LSB hot (the W117 audit's P2). W153-A: the switch + the mult
         * live in ONE helper (xa_line_serial_vol above) — the bind AND
         * the play's Initialize write share the law. */
        int volSerial = xa_line_serial_vol(sfxId);
        v->gain = (float)volSerial / 128.0f;
    }
    /* W111: the SERIAL-INPUT law — the 44100 wav44 payload IS the CD-ROM
     * output-stage stream: it sums per output frame straight into the mix
     * (spu.cpp:1699-1707), bypassing the voice interpolator entirely. A
     * native-rate payload (no wav44) has no serial stream and rides the
     * Gaussian resample fallback. */
    v->serialXa = (v->rate == 44100) ? 1 : 0;
    int pitch = (int)(((long long)v->rate * 0x1000LL + 22050) / 44100);
    if (pitch < 0) pitch = 0;
    if (pitch > 0x3FFF) pitch = 0x3FFF;
    v->pitch = (unsigned)pitch;
    return g_voiceCount++;
}

/* ==================================================================== */
/* W117: THE MAP-EVENT STATE-MACHINE XA VOICELINES — the 7 sites' port.    */
/*                                                                        */
/* THE W116 REMAINS: the phone/UFO/ghost state machines' SD_Call XA rows  */
/* never fire — they live inside SysWork state-step machines the player    */
/* did not port.  THE LAW (all citations read in the decomp today): the    */
/* map overlay's MAP_EVENTS[] trigger row (TouchObbFacing/activation,     */
/* or a Tick trigger gated on a requiredFlag) arms SysState_EventCallback  */
/* -> the machine's case 0 runs on its first update tick; the SD_Call      */
/* rows fire at their own case's step time (the accumulated Event_WaitTimer */
/* cadence).  THE PORT: the room GLB's mapData.mapEvents[] rows carry the  */
/* trigger law (eventFunc name + triggerType + activationType +            */
/* mapPointIdx) — the arm matches the machine's eventFunc row in the       */
/* BOOTED map's own table (the honest in-map law), the corpus scan has      */
/* already registered every chara-GLB payload, and the machine's XA rows   */
/* fire on the machine clock at the engine's own case times.  The          */
/* FOGPOC_MAPEVENT gate names the machine to arm (a map-event playback     */
/* port — the PoC has no player-examine loop to trip the trigger itself);  */
/* a trailing '!' (e.g. "MapEvent_CutscenePhoneCall!") forces the arm      */
/* WITHOUT the mapEvents row — the headless proof gate when the machine's  */
/* map room GLB is not locally staged (the map membership is the overlay's  */
/* law; the row's presence is asserted separately by the data-level test). */
/*                                                                        */
/* THE 7 SITES (the XA rows; the site table below carries the full law):  */
/*   4149 + 4150 — the two school phone calls (MapEvent_CutscenePhoneCall) */
/*   4152 — the second school phone machine (func_800DBB7C)               */
/*   4661 + 4658 — the UFO ending chain (func_800D0500: Harry's line +     */
/*                 the ending-credits song)                                */
/*   4665 — the ghost-child world-object spawn (Map_WorldObjectsUpdate —   */
/*          NO mapEvents row: the ripper-side gap, see the site table)     */
/*   4699 — the Nowhere ghost event (func_800DBB34)                       */
/*   (+ 4731's player-death twin — Player_LogicUpdate's own control state, */
/*     outside the map-event law; the payload registers via the corpus    */
/*     scan and fires when the player-control port exists — the documented */
/*     REMAIN)                                                             */
/* ==================================================================== */
typedef struct {
    const char *machine;     /* the eventFunc name (the mapData row law)  */
    const char *overlay;     /* the map overlay the machine lives in       */
    const char *trigger;     /* the firing condition (verbatim law)       */
    const char *cite;       /* the SD_Call site citation                  */
    int worldObject;        /* 1 = the world-object law (no eventFunc     */
                             /* row — the ripper-side gap)                */
    int nRows;
    int sfxId[2];           /* the XA rows in fire order                  */
    double at[2];           /* the machine-local fire time, s             */
} Sh1MapEventXaSite;

static const Sh1MapEventXaSite SH1_MAPEVENT_XA_SITES[] = {
    /* the first school phone call: the machine's case 0 fires 4149 at the
     * first update tick; case 14 fires 4150 after the pure WaitTimer sum
     * 1.5+2.0+0.5+3.5 = 7.5 s (the engine's WaitPlayerStop/PathWaypoint
     * walk segments add the player-dependent walk time — the documented
     * divergence; the headless port fires the timer-law bound).  Trigger
     * row: map1_s02/map_events.c row [26] (mapPoint 91, Exclusive). */
    { "MapEvent_CutscenePhoneCall", "MAP1_S02",
      "TouchObbFacing @ mapPoint 91, activation Exclusive "
      "(map1_s02/map_events.c row [26], completeFlag EventFlag_98)",
      "map1_s02.c:706 (case 0) + :800 (case 14)",
      0, 2, { 4149, 4150 }, { 0.0, 7.5 } },
    /* the second school phone machine (the "Cheryl's voice" alarm): the
     * case-0 fire.  Trigger row: map1_s02/map_events.c row [20] (mapPoint
     * 37, Button, completeFlag EventFlag_96). */
    { "func_800DBB7C", "MAP1_S02",
      "TouchObbFacing @ mapPoint 37, activation Button "
      "(map1_s02/map_events.c row [20], completeFlag EventFlag_96)",
      "map1_s02.c:938 (case 0)",
      0, 1, { 4152, 0 }, { 0.0, 0.0 } },
    /* the UFO ending chain: EventFlag_469 (the Channeling Stone roof      */
    /* event) is the Tick trigger; case 6 fires 4661 after WaitTimer 5.0  */
    /* (case 2) + 2.5 (case 5) = 7.5 s.  Case 17 fires 4658 (the ending    */
    /* credits song) at 7.5 + 4661's own 938-tick (15.63 s) XA end — the   */
    /* case-16 Sd_AudioStreamingCheck()==None gate (the machine's own     */
    /* post-fire timers 1.0+6.5+1.8+4.2 = 13.5 s lose to the XA's own      */
    /* 15.63 s; the None gate dominates at 23.13 s).                       */
    { "func_800D0500", "MAP6_S02",
      "Tick trigger, requiredFlag EventFlag_469 "
      "(map6_s02/map_events.c row [10])",
      "map6_s02_2.c:691 (case 6) + :773 (case 17)",
      0, 2, { 4661, 4658 }, { 7.5, 23.13 } },
    /* the ghost child: the WORLD-OBJECT law — no MAP_EVENTS row exists.   */
    /* The child spawns at map7_s01_2.c:2236 (Chara_Spawn(Chara_          */
    /* GhostChildAlessa) in MAP_CHUNK_CELL(-2,-1)); the SD_Call fires      */
    /* when the player crosses x > Q12(-62.0f) toward the child at (-60).  */
    /* The room GLB's mapData carries NO world-object table (the ripper-   */
    /* side gap: initWorldObjects/updateWorldObjects are not embedded) —  */
    /* the firing condition needs the runtime world-cell/player-position   */
    /* law; REPORTED, not invented. */
    { "Map_WorldObjectsUpdate", "MAP7_S01",
      "the world-object spawn law: MAP_CHUNK_CELL(-2,-1); the SD_Call "
      "fires when PLAYER_CHARA().position.vx > Q12(-62.0f) toward the "
      "spawned child — NO mapEvents row (the mapData world-object gap)",
      "map7_s01_2.c:2244 (Map_WorldObjectsUpdate)",
      1, 1, { 4665, 0 }, { 0.0, 0.0 } },
    /* the Nowhere ghost event (the second overlay's twin of the spawn     */
    /* law as a real event callback): EventFlag_547 is the Tick trigger;  */
    /* case 6 fires 4699 after WaitTimer 0.8 (case 3) + 3.0 (case 4).     */
    { "func_800DBB34", "MAP7_S02",
      "Tick trigger, requiredFlag EventFlag_547 + completeFlag "
      "EventFlag_548 (map7_s02/map_events.c row [15])",
      "map7_s02_2.c:957 (case 6)",
      0, 1, { 4699, 0 }, { 3.8, 0.0 } },
};
#define SH1_MAPEVENT_XA_SITES_N \
    ((int)(sizeof(SH1_MAPEVENT_XA_SITES) / sizeof(SH1_MAPEVENT_XA_SITES[0])))

/* the armed machine's rows — the state block lives before
 * sh1_audio_free (see the W117-B block above) */
/* the mapData node of the booted room (the same tree the audio rides) */
static const JValue *sh1_mapdata_node(const JValue *json) {
    const JValue *scenes = jarr(json, "scenes");
    const JValue *sceneDef = jat(scenes, jint(json, "scene", 0));
    if (!sceneDef) return NULL;
    const JValue *ex = jget(sceneDef, "extras");
    if (!ex) return NULL;
    const JValue *sh = jget(ex, "SH1X");
    if (!sh || sh->type != JV_OBJ) return NULL;
    return jget(sh, "mapData");
}

/* the machine's own mapEvents row (the mapData law — the honest in-map
 * arm gate).  Returns 1 when a row's eventFunc matches the machine. */
static int mapevent_row_exists(const JValue *mapData,
                               const char *machine) {
    if (!mapData || mapData->type != JV_OBJ) return 0;
    const JValue *evs = jarr(mapData, "mapEvents");
    int n = jcount(evs);
    for (int i = 0; i < n; i++) {
        const JValue *ev = jat(evs, i);
        if (!ev || ev->type != JV_OBJ) continue;
        const char *fn = jstr(ev, "eventFunc", NULL);
        if (fn && !strcmp(fn, machine)) return 1;
    }
    return 0;
}

/* arm one machine's XA timeline (the state-machine playback port).  The
 * corpus scan registers the payloads (the chara GLBs beside the boot); the
 * rows bind pool voices and fire on the machine clock in mix_frame_at. */
static void mapevent_arm(const Sh1MapEventXaSite *s, int forced,
                         const JValue *mapData) {
    /* W155: the machine's OWN sfxIds drive a targeted scan — only the
     * chara GLBs the machine's lines live in open (the speaker payloads,
     * idempotent).  The belt-and-braces contract inside scan_ids keeps
     * the full sweep as the fallback for anything the index cannot
     * resolve, exactly the W114 speaker-staging law. */
    cs_xa_corpus_scan_ids(s->sfxId, s->nRows);
    g_meXaCount = 0;
    g_meT = 0.0;
    for (int i = 0; i < s->nRows && g_meXaCount < 4; i++) {
        Sh1MeXaRow *r = &g_meXa[g_meXaCount++];
        r->sfxId = s->sfxId[i];
        r->at = s->at[i];
        sh1_perf_enter(SH1_PERF_XA_BIND);   /* W128-F: the first-fire bind */
        r->voiceIdx = xa_pool_bind(s->sfxId[i]);
        sh1_perf_exit();
        r->fired = 0;
        LOG_DBG("[audio] map-event XA sfxId %d registered to fire at t=%.2f "
               "(machine %s, %s)%s\n", r->sfxId, r->at, s->machine, s->cite,
               r->voiceIdx < 0 ? " — no payload staged, data-only" : "");
    }
    snprintf(g_meName, sizeof g_meName, "%s", s->machine);
    g_meArmed = 1;
    g_active = 1;    /* the dump gate + the mix walk see the machine      */
    LOG_INFO("[audio] map-event machine %s armed (%s): %s%s\n",
           s->machine, s->overlay, s->trigger,
           forced ? " [FORCED arm — the mapEvents row not required; the "
                   "headless proof gate (the machine's map is not locally "
                   "staged)]" : " [the booted map's own mapEvents row]");
    (void)mapData;
}

/* the boot-side arm: FOGPOC_MAPEVENT names the machine (a trailing '!'
 * forces — see the section banner).  Runs at the room-audio parse (the
 * mapData tree is live at that point).
 * THE ONCE LAW: the engine's own trigger row is CONSUMED at its fire —
 * the completeFlag latch (e.g. EventFlag_98, map1_s02/map_events.c row
 * [26]) marks the event done and the machine never re-runs; a cutscene
 * arm kills it (cs_pool_reset — the engine's SysState switch) and the
 * disarm's room RESTORE re-parse must NOT resurrect it.  The arm is
 * therefore once per process (the headless gate's own playback surface:
 * one machine, one fire). */
static void mapevent_boot_arm(const JValue *json) {
    static int s_meArmedOnce = 0;
    if (s_meArmedOnce) return;
    const char *want = getenv("FOGPOC_MAPEVENT");
    if (!want || !want[0]) return;
    char name[64];
    snprintf(name, sizeof name, "%s", want);
    int forced = 0;
    size_t nl = strlen(name);
    if (nl && name[nl - 1] == '!') { name[nl - 1] = 0; forced = 1; }
    for (int i = 0; i < SH1_MAPEVENT_XA_SITES_N; i++) {
        const Sh1MapEventXaSite *s = &SH1_MAPEVENT_XA_SITES[i];
        if (strcmp(s->machine, name)) continue;
        s_meArmedOnce = 1;    /* the once law: one decision per process */
        if (s->worldObject) {
            /* the world-object law: no mapEvents row exists — the honest
             * refusal (the ripper-side gap REPORTED, never invented data) */
            LOG_WARN("[audio] map-event machine %s: WORLD-OBJECT law — no world-object table in the room GLB's mapData; payload registered, the fire needs the world-object port [%s]\n", s->machine, s->cite);
            if (sh1_log_verbose())
            printf("  (the firing condition needs the runtime world-cell/"
                       "player-position law — the ripper-side gap)\n");
            return;
        }
        const JValue *mapData = sh1_mapdata_node(json);
        if (!forced && !mapevent_row_exists(mapData, s->machine)) {
            LOG_WARN("[audio] map-event machine %s: the booted map's "
                   "mapEvents carries no %s row — the machine belongs to "
                   "%s (the arm refused; use the trailing-'!' force only "
                   "for the headless proof gate)\n",
                   s->machine, s->machine, s->overlay);
            return;
        }
        mapevent_arm(s, forced, mapData);
        return;
    }
    LOG_ERR("[audio] FOGPOC_MAPEVENT: unknown machine '%s' (the "
            "ported law table: %d sites)\n", name,
            SH1_MAPEVENT_XA_SITES_N);
    s_meArmedOnce = 1;    /* an unknown name reports once too */
}

/* the law-table dump — FOGPOC_MAPEVENT_DUMP=1 at the room-audio parse
 * prints every site's full law (the data-level test surface; the rows
 * never fire from this path). */
static void mapevent_law_dump(void) {
    const char *e = getenv("FOGPOC_MAPEVENT_DUMP");
    if (!e || !e[0]) return;
    for (int i = 0; i < SH1_MAPEVENT_XA_SITES_N; i++) {
        const Sh1MapEventXaSite *s = &SH1_MAPEVENT_XA_SITES[i];
        printf("[mapevent] site %d: machine %s overlay %s trigger \"%s\" "
               "cite \"%s\"%s",
               i + 1, s->machine, s->overlay, s->trigger, s->cite,
               s->worldObject ? " [WORLD-OBJECT law - no mapEvents row]" : "");
        for (int k = 0; k < s->nRows; k++)
            printf(" sfxId %d at %.2f", s->sfxId[k], s->at[k]);
        printf("\n");
    }
}


static void cs_xa_resolve(void) {
    /* W114 (TASK-1): a row with no staged payload pulls the corpus scan
     * (the speaker-staging law above) BEFORE the bind loop — the scan is
     * one-shot and idempotent, so an already-scanned corpus costs
     * nothing and a genuinely-absent payload stays data-only (the
     * ripper's data-only row contract).  W155: the pull is TARGETED —
     * the ids of THIS cutscene's still-unbound rows map to their own
     * chara GLBs (the voice index); the full sweep stays the fallback
     * for an unmapped id or one still missing after the targeted pass. */
    {
        int ids[SH1_AUDIO_MAX_XA], nIds = 0;
        for (int i = 0; i < g_csXaCount; i++)
            if (g_csXa[i].voiceIdx < 0 &&
                !cs_xa_id_registered(g_csXa[i].sfxId) &&
                nIds < SH1_AUDIO_MAX_XA)
                ids[nIds++] = g_csXa[i].sfxId;
        if (nIds > 0) cs_xa_corpus_scan_ids(ids, nIds);
    }
    for (int i = 0; i < g_csXaCount; i++) {
        if (g_csXa[i].voiceIdx >= 0) continue;
        sh1_perf_enter(SH1_PERF_XA_BIND);   /* W128-F */
        int vi = xa_pool_bind(g_csXa[i].sfxId);
        sh1_perf_exit();
        if (vi < 0) continue;
        g_csXa[i].voiceIdx = vi;
        Sh1AudioVoice *v = &g_voices[vi];
        LOG_DBG("[audio] cutscene XA sfxId %d bound (row %d): %d frames "
               "@ %d Hz, pitch 0x%X, gain %.3f (Q7 serial %d/128)\n",
               g_csXa[i].sfxId, i, v->frames, v->rate, v->pitch,
               (double)v->gain, (int)((double)v->gain * 128.0 + 0.5));
    }
}

/* the player's registration completed (after the chara GLBs loaded):
 * resolve the pending rows */
void sh1_audio_cutscene_xa_resolve(void) {
    if (!g_csArmed) return;
    cs_xa_resolve();
    for (int i = 0; i < g_csXaCount; i++)
        if (g_csXa[i].voiceIdx < 0)
            LOG_DBG("[audio] cutscene XA sfxId %d at t=%.1f: no chara-GLB "
                   "voice payload staged — data-only (the ripper's "
                   "data-only row contract)\n",
                   g_csXa[i].sfxId, g_csXa[i].at);
}

/* W123/W134-A9: the WALK-COVERED id set — the W122 driver-semantics
 * walk's own sites (msgs[].audioCmds + sfxCalls[]), collected from the
 * room GLB's cutscenes[NAME].driver block. ONE authority: a row the
 * walk covers (an events[] XA row OR — the W134-A9 extension — a BED
 * row of the same sfxId) is the same site's duplicate and is
 * suppressed; the walk is the sole firer.  The W123-b walk-armed gate
 * (semAny) is verbatim: the walk arms on its OWN data (msgs/timerSteps/
 * charaStates); rows[] is the OLD timer-row walk's separate surface and
 * may be EMPTY (the not-yet-extracted files: HIDDEN1/KITCHEN1/LAST12 —
 * sh1_dms.c's arming decoupling; their semantics load and the legacy
 * rows the walk covers suppress — the walk is the SOLE authority; an
 * uncovered row (a follow-on map-event fn site) keeps firing). */
static int cs_walk_covered_ids(const JValue *rootJson, const char *want,
                                int *semCov) {
    int semCovN = 0;
    if (!rootJson || rootJson->type != JV_OBJ) return 0;
    const JValue *scenes = jarr(rootJson, "scenes");
    const JValue *sceneDef = jat(scenes, jint(rootJson, "scene", 0));
    const JValue *ex = sceneDef ? jget(sceneDef, "extras") : NULL;
    const JValue *sh = ex ? jget(ex, "SH1X") : NULL;
    const JValue *csTree = sh ? jget(sh, "cutscenes") : NULL;
    const JValue *dnode = NULL;
    if (csTree && csTree->type == JV_OBJ) {
        dnode = jget(csTree, want);               /* the exact key */
        if (!dnode && want[0]) {                  /* the @-suffix twin */
            for (int k = 0; k < csTree->count && !dnode; k++) {
                const JValue *kv = csTree->items[k];
                if (kv && kv->type == JV_OBJ && kv->key && kv->key[0]
                    && !strncmp(kv->key, want, strlen(want))
                    && kv->key[strlen(want)] == '@')
                    dnode = kv;
            }
        }
    }
    const JValue *drv = dnode ? jget(dnode, "driver") : NULL;
    if (drv && drv->type == JV_OBJ) {
        int semAny = jcount(jarr(drv, "msgs")) > 0 ||
                     jcount(jarr(drv, "timerSteps")) > 0 ||
                     jcount(jarr(drv, "charaStates")) > 0;
        if (!semAny)
            drv = NULL;      /* the walk stands down — collect NOTHING */
    }
    if (drv && drv->type == JV_OBJ) {
        const JValue *msgsJ = jarr(drv, "msgs");
        for (int i = 0; i < jcount(msgsJ); i++) {
            const JValue *mv = jat(msgsJ, i);
            const JValue *cmds = jarr(mv, "audioCmds");
            for (int c = 0; c < jcount(cmds); c++) {
                /* the audioCmds elements are raw u16 numbers — the same
                 * accessor law sh1_dms.c's sem parse uses */
                const JValue *e = jat(cmds, c);
                int id = (e && e->type == JV_NUM) ? (int)e->num : 0;
                if (id <= 0 || semCovN >= SH1_AUDIO_MAX_XA) continue;
                int dup = 0;
                for (int t = 0; t < semCovN; t++)
                    if (semCov[t] == id) dup = 1;
                if (!dup) semCov[semCovN++] = id;
            }
        }
        const JValue *sfJ = jarr(drv, "sfxCalls");
        for (int i = 0; i < jcount(sfJ); i++) {
            const JValue *sv = jat(sfJ, i);
            if (!sv || sv->type != JV_OBJ) continue;
            int id = jint(sv, "sfxId", 0);
            if (id <= 0 || semCovN >= SH1_AUDIO_MAX_XA) continue;
            /* W164 (the #789 reimplant): ONLY count rows that PLAY —
             * sem_sfx_dispatch's own law (sh1_dms.c): form 'stop' ->
             * sh1_audio_sfx_stop (a stop never plays); form
             * 'withFlagsMonoNoDist' -> sh1_audio_sfx_play (plays);
             * no form -> sh1_audio_sd_call(task) — the SD task map
             * (sd_call.c:105-149): high byte 5/6 ([1280,1791])
             * -> Sd_SfxPlay (plays) and high byte 16-22 ([4096,5887])
             * -> Sd_XaAudioPlayTaskAdd (PLAYS — the XA voiceline arm;
             * counting these as covered is what suppresses the bed's
             * events[] XA row so the line fires ONCE, from the walk).
             * Counting a stop row un-suppresses nothing but SUPPRESSES
             * the bed's play twin — AMUSE1 1625/1624, ENDAB 1689 were
             * silent exactly this way. */
            const char *form = jstr(sv, "form", "");
            int hi = (id >> 8) & 0xFF;
            int plays =
                (form && !strcmp(form, "withFlagsMonoNoDist")) ||
                (!form[0] && ((hi == 5 || hi == 6) ||
                              (hi >= 16 && hi <= 22)));
            if (!plays) continue;
            int dup = 0;
            for (int t = 0; t < semCovN; t++)
                if (semCov[t] == id) dup = 1;
            if (!dup) semCov[semCovN++] = id;
        }
        /* W164 (the #789 reimplant, arm 2): the POSITIONAL rows fire
         * through sem_sfxpos_fire (sh1_dms.c) — every Sfx_WithFlagsPlay
         * site is a play. Their ids were never collected, so a bed row
         * with the same sfxId fired BESIDE the walk row (the W123
         * double-fire class: 19 ids corpus-wide, LOCKER 1436/1437/1446/
         * 1448/1449/1364, the door families, GARAGE1 1595, SIP 1604/
         * 1605/1609/1610, KITCHEN1 1667...). Collecting them makes the
         * walk the sole authority — the bed twin auto-suppresses. */
        const JValue *spJ = jarr(drv, "sfxPoses");
        for (int i = 0; i < jcount(spJ); i++) {
            int id = jint(jat(spJ, i), "sfxId", 0);
            if (id <= 0 || semCovN >= SH1_AUDIO_MAX_XA) continue;
            int dup = 0;
            for (int t = 0; t < semCovN; t++)
                if (semCov[t] == id) dup = 1;
            if (!dup) semCov[semCovN++] = id;
        }
    }
    return semCovN;
}

int sh1_audio_cutscene_arm(const JValue *aud, const JValue *rootJson,
                            const char *csName) {
    if (g_disabled || !aud || aud->type != JV_OBJ) return 0;
    g_csPersistBgm = 0;   /* W234: fresh verdict per arm (set below) */
    const JValue *cs = jget(aud, "cutscenes");
    if (!cs || cs->type != JV_OBJ) return 0;
    /* the name normalization: a path/OPEN.DMS/OPEN all key "OPEN" */
    char want[48] = {0};
    if (csName) {
        const char *base = strrchr(csName, '/');
        const char *bs = strrchr(csName, '\\');
        if (bs && (!base || bs > base)) base = bs;
        snprintf(want, sizeof want, "%s", base ? base + 1 : csName);
        char *dot = strrchr(want, '.');
        if (dot) *dot = 0;
        for (char *c = want; *c; c++)
            if (*c >= 'a' && *c <= 'z') *c -= 'a' - 'A';
    }
    const JValue *node = jget(cs, want);
    if (!node || node->type != JV_OBJ) {
        /* W110: the @-SUFFIXED twin rows — the ripper keys the block by
         * the cutscene table's own name, and the Nowhere twins carry the
         * overlay in theirs (NURSE2@MAP7_S01 / NURSE2@MAP7_S02: the SAME
         * DMS under two map overlays, map7_s01_2.c:412 func_800D7A60 /
         * map7_s02_2.c:585 func_800DAA4C — the drivers' audio rows are
         * the same law; the ripper emits BOTH blocks into the authored
         * room's GLB).  A --cutscene NURSE2 boot normalizes to "NURSE2"
         * and misses the exact key — fall back to the first <NAME>@*
         * block (the emitted member order: the table's own row order) */
        if (want[0] && cs->type == JV_OBJ) {
            for (int k = 0; k < cs->count; k++) {
                const JValue *kv = cs->items[k];
                if (kv && kv->type == JV_OBJ && kv->key && kv->key[0] &&
                    !strncmp(kv->key, want, strlen(want)) &&
                    kv->key[strlen(want)] == '@') {
                    node = kv;
                    LOG_DBG("[audio] cutscene program %s: the @-suffixed "
                           "twin row (the same DMS under another overlay)\n",
                           kv->key);
                    break;
                }
            }
        }
    }
    if (!node || node->type != JV_OBJ) return 0;
    /* the cutscene's own VAB identity (the ACTIVE overlay's bank —
     * e.g. OPEN under map0_s00 rides MEP000.VAB, not the authored
     * room's own overlay bank) */
    { const JValue *src = jget(node, "src");
      if (src) {
          const char *vn = jstr(src, "vab", "");
          if (vn[0]) snprintf(g_vabName, sizeof(g_vabName), "%s", vn);
          g_reverbDepth = jint(src, "reverbDepth", g_reverbDepth);
      } }
    /* W236: the cutscene row rides the SAME convolver laws as the room
     * parse — the once-per-process arm (a cutscene-direct boot parses
     * here first) + the depth-persist law (sd_call.c:1314-1321) */
    if (!g_revArmed) {
        unsigned short revRegs[32];
        spu_reverb_room_regs16(revRegs);
        sh1_reverb_arm(&g_rev, revRegs, SH1_SPU_REV_STARTADDR[1]);
        g_revArmed = 1;
    }
    {
        int d = g_reverbDepth >= 0 ? g_reverbDepth : g_revLastDepth;
        if (g_reverbDepth >= 0) g_revLastDepth = g_reverbDepth;
        sh1_reverb_set_depth(&g_rev, d);
    }
    /* W178: does THIS program carry a song? The ripper emits the bgm
     * block for every program; the UpdateTrack data-only class carries
     * track=BgmCmd_UpdateTrack with NO src payload (the same arming
     * conditions sh1_bgm_parse itself applies — schema w99-bgm-1 + a
     * resolvable src.kdt). For that class the engine issues no Bgm
     * command: the map's current track keeps playing (the W108
     * arm-refusal "the ROOM program only" law, extended to the
     * data-only programs). */
    {
        const JValue *cbgm = jget(node, "bgm");
        int csSong = 0;
        if (cbgm && cbgm->type == JV_OBJ) {
            const char *csch = jstr(cbgm, "schema", "");
            const JValue *csrc = jget(cbgm, "src");
            if ((!csch[0] || strcmp(csch, "w99-bgm-1") == 0) &&
                csrc && jstr(csrc, "kdt", "")[0] != 0)
                csSong = 1;
        }
        g_csOwnsBgm = csSong;
        /* W234 (BUG 1): THE PERSIST-FAMILY VERDICT — the walk's own END
         * stop-row census (sh1_dms_sem_bgm_stop_rows). The engine's
         * law: the cutscene driver NEVER stops its song at the end
         * unless the driver's own rows carry the stop family
         * (CAFE's SD_Call(23), map0_s01_events.c:459) or the map-event
         * fn at the Gameplay return does it (OPEN's func_800DBE00
         * SD_Call(22), map0_s00_2.c:1179 — OPEN has NO compiled walk
         * entry, the census returns 0 for it and the disarm keeps the
         * stop, modeling that map-event class). Every other driver
         * (LAST5/ENDC/LAST12/LAST3/ENDAA/ENDBA/...) PERSISTS: the
         * unconditional Bgm_Update(false), game_sys_states.c:143, keeps
         * the song sounding — the stop is the NEXT room's Sd_BgmControl
         * (song_control.c:46-89), which a single-room session never
         * reaches. */
        g_csPersistBgm = (csSong && sh1_dms_sem_bgm_stop_rows(want) == 0);
    }
    /* stop the ROOM program (bed + song) — the cutscene's own starts;
     * W178: the UpdateTrack class keeps the room SONG (never stopped,
     * never re-parsed below — it keeps sounding on its own tick, the
     * engine's unconditional Bgm_Update law) */
    sh1_audio_bed_stop();
    if (g_csOwnsBgm) sh1_bgm_stop();
    cs_pool_reset();
    /* W110: the XA voiceline rows reset per arm (the events[] data-only
     * rows re-parse; the payload registry is session-scoped) */
    g_csXaCount = 0;
    /* the cutscene's bed rows ride the SAME voice-pool law */
    const JValue *bed = jarr(node, "bed");
    bed_rows_parse(bed);
    /* W134-A9: the walk-covered id set — collected BEFORE the bed
     * arming (the SFX-family suppression must precede the first at<=0
     * row's immediate fire; the events[] XA suppression reuses it) */
    int semCov[SH1_AUDIO_MAX_XA];   /* the walk's covered sfxIds      */
    int semCovN = cs_walk_covered_ids(rootJson, want, semCov);
    /* W181 (S3/BGM): a fresh program starts from no sticky write (the
     * engine's per-map header init — a Bgm_SongChange write from a
     * PRIOR event does not leak into this one) */
    sh1_audio_cutscene_sticky_clear();
    g_csArmed = 1;
    for (int i = 0; i < g_bedCount && i < SH1_AUDIO_MAX_BED; i++) {
        const JValue *row = jat(bed, i);
        /* W134-A9 (the W123 double-fire law, SFX extension): a bed row
         * whose sfxId the walk covers is the SAME driver site the walk
         * replays — the walk's sh1_audio_sfx_play fire is the authority;
         * arming both double-fires the waveform into DAC saturation
         * (the W123 measured family).  The row's loop verdict still
         * feeds the walk's fire (sfx_loop_verdict consults g_bed). */
        {
            int coveredSfx = 0;
            if (g_bed[i].sfxId > 0)
                for (int t = 0; t < semCovN; t++)
                    if (semCov[t] == g_bed[i].sfxId) coveredSfx = 1;
            if (coveredSfx) {
                g_csSup[i] = 1;
                g_csAt[i] = 1e30;      /* never on the timeline */
                g_csStop[i] = -1.0;
                g_csRepeat[i] = 0.0;
                LOG_DBG("[audio] cutscene bed row sfxId %d (%s) suppressed "
                       "— the W122 walk fires the same site (the W123 "
                       "double-fire law's W134-A9 SFX extension)\n",
                       g_bed[i].sfxId, g_bed[i].sfx);
                continue;
            }
        }
        g_csAt[i]     = jnum(row, "at", 0.0);
        g_csStop[i]   = jnum(row, "stopAt", -1.0);
        g_csRepeat[i] = 0.0;
        g_csNext[i]   = 0.0;
        const JValue *rep = jget(row, "repeat");
        if (rep) g_csRepeat[i] = jnum(rep, "every", 0.0);
        if (g_csAt[i] <= 0.0) {
            cs_fire_row(i);
            if (g_csRepeat[i] > 0.0)
                g_csNext[i] = g_csAt[i] + g_csRepeat[i];
        } else if (g_csRepeat[i] > 0.0) {
            /* V54: anchor the repeat schedule at the row's own `at`. The
             * engine's countdown starts at Q12(at) and re-arms Q12(every)
             * on each expiry (map7_s01_2.c:1682-1704: D_800E1690.field_2
             * = Q12(0.3) at state 0; case 1 fires Sfx_WithFlagsPlay and
             * resets to Q12(1.2)) — the fires land at at, at+every,
             * at+2*every... The old 0.0 anchor advanced from zero, so the
             * repeats fired at every, 2*every... (the DRIVR rows
             * at=0.3/every=1.2: 1.2, 2.4, 3.6 instead of 1.5, 2.7, 3.9 —
             * every repeat after the first 0.3 s early, the periodic
             * car-pass cadence wrong for the whole cutscene). */
            g_csNext[i] = g_csAt[i];
        }
    }
    /* the cutscene's song: the SAME w99-bgm-1 schema (node->bgm).
     * W178: the UpdateTrack class parses NOTHING — sh1_bgm_parse's
     * leading sh1_bgm_free would kill the still-sounding room song
     * (sh1_bgm.c:1471-1476 + :1762-1800); the armed song stays the
     * room's own, and the cutscene carries no song of its own. */
    if (g_csOwnsBgm) {
        sh1_bgm_parse(node);
        sh1_bgm_start();
        g_csBgm = sh1_bgm_playing() != 0;
    } else {
        g_csBgm = 0;
    }
    /* W135-A6: the cutscene's CROSSFADE rows (the ending family's Bgm_*
     * driver calls, ipd2gltf's embed): each row whose target's payload
     * the ripper resolved (the crossfades[].bgm node — the KDT event
     * stream of the TARGET track) is staged into sh1_bgm's ONE pending
     * slot HERE, at the arm (the EAGER parse — the same W134-A9
     * never-mid-cutscene law; the GLB JSON is freed after this arm, so
     * the payload must be parsed NOW). The rows without a payload stay
     * the data-only trace (the engine's own already-active no-op branch
     * — e.g. ENDAA's crossfade TO its own armed Track35 — or a row the
     * ripper could not resolve). */
    {
        const JValue *xf = jarr(node, "crossfades");
        int nXf = jcount(xf);
        for (int i = 0; i < nXf; i++) {
            const JValue *row = jat(xf, i);
            if (!row || row->type != JV_OBJ) continue;
            const JValue *pay = jget(row, "bgm");
            if (!pay || pay->type != JV_OBJ) continue;
            /* the parse reads jget(row, "bgm") itself (the SAME
             * sh1_bgm_parse contract as the armed song one call above) */
            if (!sh1_bgm_pending_parse(row))
                continue;   /* the loud reject already printed */
        }
    }
    /* W134-A9 (A4 root cause D — THE EAGER SPEAKER REGISTRATION): the
     * walk's own XA ids (the msgs[].audioCmds fires + the sfxCalls XA
     * rows — the ids NOT carried by the events[] data-only rows) get
     * their payload check HERE, at the cutscene BOOT, so the chara-GLB
     * corpus sweep (38 GLBs / 266 MB of JSON — the W128-F measured 827
     * ms freeze, and the OOM class on memory-tight targets) NEVER runs
     * mid-cutscene at the first dialogue fire (the LAST5 skip family:
     * the EndingCybil line binds via the corpus scan because the
     * speaker is staged hard-coded, outside the DMS roster).  W155: the
     * pass is TARGETED — the walk's own ids map to their chara GLBs
     * through the voice index, and only THOSE open (the roster's own
     * auto-actor registration lands right after, idempotent first-come);
     * the full sweep stays the fallback for an unmapped id or one still
     * missing after the targeted pass. */
    {
        int missing = 0;
        int ids[SH1_AUDIO_MAX_XA], nIds = 0;
        for (int t = 0; t < semCovN; t++) {
            if (semCov[t] < 4096) continue;      /* the SFX family */
            if (nIds < SH1_AUDIO_MAX_XA) ids[nIds++] = semCov[t];
            if (!cs_xa_id_registered(semCov[t])) missing = 1;
        }
        if (missing) {
            LOG_DBG("[audio] the eager speaker pass: a walk-fired XA id "
                   "carries no staged payload — the corpus scan runs NOW "
                   "(the cutscene BOOT, never mid-playback; the A4 "
                   "root-cause-D freeze family)\n");
            cs_xa_corpus_scan_ids(ids, nIds);
        }
    }
    /* W110: the XA VOICELINE events (the ripper's data-only rows — the
     * driver's own SD_Call(Sfx_XaAudio*) sites with their DMS-timeline
     * `at` times): {kind:"xa", at, sfxId}.  The payload rides in the
     * CHARA GLBs' extras (the owner's embed law) and is registered by
     * the player's chara boot — bound at the resolve call right after
     * (a later registration re-resolves; rows without payloads stay
     * data-only, exactly the ripper's contract) */
    {
        const JValue *evs = jarr(node, "events");
        int nEv = jcount(evs);
        for (int i = 0; i < nEv && g_csXaCount < SH1_AUDIO_MAX_XA; i++) {
            const JValue *ev = jat(evs, i);
            if (!ev || ev->type != JV_OBJ) continue;
            const char *kind = jstr(ev, "kind", "");
            if (!kind || strcmp(kind, "xa")) continue;
            int id = jint(ev, "sfxId", 0);
            int covered = 0;
            for (int t = 0; t < semCovN; t++)
                if (semCov[t] == id) covered = 1;
            if (covered) {
                LOG_DBG("[audio] cutscene XA row sfxId %d suppressed (the "
                       "W122 walk fires it — the driver's own site, not "
                       "double-fired)\n", id);
                continue;
            }
            Sh1CsXaRow *r = &g_csXa[g_csXaCount++];
            r->at = jnum(ev, "at", 0.0);
            r->sfxId = id;
            r->voiceIdx = -1;
            r->fired = 0;
        }
    }
    cs_xa_resolve();
    return 1;
}

void sh1_audio_cutscene_disarm(void) {
    if (!g_csArmed) return;
    sh1_audio_bed_stop();     /* the engine's exit law: Sd_SfxStop of the */
    /* cutscene loops; W178/W181: the song stop stands down when EITHER
     * keep law holds — the cutscene never owned the song (the
     * UpdateTrack class leaves the room song sounding; the engine's
     * track continues through the cutscene end, game_sys_states.c:143)
     * OR the driver's own Bgm_SongChange write latched the sticky map
     * cmd — the cutscene HANDED the song to the map (the write's own
     * model, bgm_update.c:361-367), and the engine's cutscene end never
     * stops a song the map now owns: at the next Sd_BgmControl pass
     * the sticky target already playing IS the seamless no-op
     * (Sd_ActiveBgmCheck false, song_control.c:91-103). The sticky
     * verdict is read BEFORE the flags clear (the restore below
     * consumes the latch).
     * W234 (BUG 1): the THIRD keep law — the persist family. The
     * driver's own walk carries NO end stop row (the census verdict
     * latched at the arm, g_csPersistBgm) and the engine NEVER stops
     * this song at the cutscene end: Bgm_Update(false) runs
     * unconditionally (game_sys_states.c:143) and the only stop is the
     * NEXT room's Sd_BgmControl (song_control.c:46-89) — for the
     * ending family (LAST5/ENDC: Track35 keyed on straight through the
     * walk end into the next map event) the song must keep sounding,
     * layer/master state carried. The old unconditional stop here +
     * the room restore's restart landed the song back at t=0 with the
     * ROOM block's fresh-boot layer state (ER03FD's room bgm carries
     * layerFlags [] — the known hard-mute form) = master 0.000
     * forever, the measured bit-silent tail from t~204 s. */
    if (g_csOwnsBgm && !sh1_audio_cutscene_sticky_active() &&
        !g_csPersistBgm)
        sh1_bgm_stop();   /* the cutscene loops + the song */
    g_csArmed = 0;
    g_csBgm = 0;
    /* g_csOwnsBgm deliberately survives until the next arm — the room
     * restore (sh1_main.c) consults it AFTER this disarm to decide the
     * keep-song form */
}

int sh1_audio_cutscene_owned_bgm(void) { return g_csOwnsBgm; }
int sh1_audio_cutscene_persist_bgm(void) { return g_csPersistBgm; }

/* W178: the keep-song room re-parse — the UpdateTrack class's cutscene
 * END restores the room program's VAB identity + bed rows WITHOUT the
 * BGM teardown (the song never stopped; re-parsing it would restart it
 * from t=0, which the engine never does — the map track plays straight
 * through the cutscene). Gates sh1_audio_free's sh1_bgm_free and
 * sh1_audio_parse's sh1_bgm_parse for the duration of the one call. */
int sh1_audio_parse_keep_song(const JValue *json) {
    int r;
    g_keepRoomSong = 1;
    r = sh1_audio_parse(json);
    g_keepRoomSong = 0;
    return r;
}

int sh1_audio_cutscene_active(void) { return g_csArmed; }
int sh1_audio_cutscene_song(void)   { return g_csBgm; }

/* W181 (S3/BGM): THE STICKY SONG-CHANGE FIRE — the walk's sem_enter_step
 * site routes here (Bgm_SongChange(bgmIdx), bgm_update.c:361-367).
 * The engine's own guard: the BgmCmd_UpdateLayers target is the
 * no-write form (`if (bgmIdx != BgmCmd_UpdateLayers)`); every other
 * value overwrites the map header's sticky cmd. NO playback change at
 * the call site — the latch alone. */
void sh1_audio_cutscene_song_change(const char *track) {
    if (!track || !track[0]) return;
    if (strcmp(track, "BgmCmd_UpdateLayers") == 0) {
        LOG_DBG("[bgm] Bgm_SongChange(BgmCmd_UpdateLayers) — the engine's "
               "own no-write guard (bgm_update.c:363): nothing latched\n");
        return;
    }
    snprintf(g_csStickyBgm, sizeof(g_csStickyBgm), "%s", track);
    LOG_DBG("[bgm] Bgm_SongChange(%s) — the sticky map-header write "
           "(bgm_update.c:361-367): no playback change now; the "
           "post-cutscene room keeps %s (Sd_BgmControl, song_control.c:"
           "46-89)\n", track, track);
}

/* the latch's identity ("" = none) — the restore's consult */
const char *sh1_audio_cutscene_sticky_song(void) {
    return g_csStickyBgm;
}

/* the restore's verdict: the engine's Sd_ActiveBgmCheck already-active
 * form (song_control.c:91-103 — `g_GameWork.bgmIdx != bgmIdx` FALSE
 * when the sticky target IS the armed song) => the seamless no-op.
 * The not-active sticky form (no corpus case: both NURSE1 sites pair
 * the write with the case-1 crossfade to the SAME target) would stop
 * + Sd_BgmSet at the control pass — the port keeps the stop and the
 * trace names the divergence. */
int sh1_audio_cutscene_sticky_active(void) {
    if (!g_csStickyBgm[0]) return 0;
    const char *cur = sh1_bgm_track();
    return cur && cur[0] && strcmp(cur, g_csStickyBgm) == 0;
}

/* the latch's consume (the restore after its consult) + the per-arm
 * clear (a fresh program starts from no sticky write) */
void sh1_audio_cutscene_sticky_clear(void) {
    g_csStickyBgm[0] = 0;
}

/* ==================================================================== */
/* W122: THE DIALOGUE XA FIRING — the driver walk's Event_DisplayMapMsg- */
/* WithAudio law (events_util.c:564-580, the fire at :577-578): on     */
/* next audioCmds[idx++] fires (SD_Call -> Sd_XaAudioPlayTaskAdd,       */
/* sd_call.c:828-844) and the engine's page-advance path stops the prior */
/* line first (map_msg.c:277-280 `if (VoiceDialog) SD_Call(19)` — 19 = the  */
/* XA stop task, the W106 'SD_Call(19) exit' law). The payload lives in */
/* the SPEAKER chara GLB's extras (the owner's embed law); the corpus   */
/* scan registers them; this fire binds ONE pool voice per sfxId (the   */
/* cached re-fire: the engine re-issues the task per call, the pool      */
/* slot re-keys-on — counter=0 + playing=1, the cs_fire_row law).        */
/* ==================================================================== */
static struct { int sfxId; int voiceIdx; } g_dlgBind[SH1_AUDIO_MAX_XA];
static int  g_dlgBindCount = 0;

/* ==================================================================== */
/* W153-A: THE XA STOP STATE MACHINE (sd_call.c:1088-1142).               */
/*                                                                        */
/* The engine's SD_Call(19) does NOT cut the voice — Sd_XaAudioStopTaskAdd */
/* (sd_call.c:1081-1085) adds pool task 2, and Sd_XaAudioStop (:1088-1142)*/
/* walks ONE STATE PER TASK UPDATE (the pool runs one task per MainLoop    */
/* iteration — the 30 Hz game tick, the same dt source sh1_audio_dialogue_ */
/* xa_clock below runs on):                                              */
/*   XaStopState_FadeOut:  Sd_XaVolumeSet(volumeXa, volumeXa); volumeXa  */
/*                          -= 24; volumeXaToSet = volumeXa;            */
/*                          if (volumeXa < 2) -> XaStopState_Mute       */
/*                          (sd_call.c:1094-1103)                        */
/*   XaStopState_Mute:     volumeXa = volumeXaToSet = Q7(0);            */
/*                          Sd_XaVolumeSet(0,0); SdSetSerialAttr(0,0,0)  */
/*                          -> XaStopState_PauseDisc (:1105-1113)        */
/*   XaStopState_PauseDisc: the CdlPause attempt (the CD latency law —   */
/*                          succeeds -> Cleanup, cdErrorCount++ on fail  */
/*                          (:1115-1123). The PoC has no CD: the pause    */
/*                          succeeds on the first attempt — the          */
/*                          documented synchronous collapse (the W122     */
/*                          precedent: the port's stop collapses the      */
/*                          engine's async chain; the FAILING-retry path  */
/*                          is CD latency the port does not emulate).     */
/*   XaStopState_Cleanup:   isXaStopping = false; xaAudioIdx = 0;        */
/*                          xaStopState = FadeOut; if (bgmFadeSpeed == 0) */
/*                          volumeBgm = 40; Sd_TaskPoolUpdate();         */
/*                          cdErrorCount = 0 (:1125-1137)                */
/*                                                                        */
/* The port's domain: the machine tracks the serial-input volume in Q7    */
/* units — the volSerial the bind law computes (xa_line_serial_vol: 83    */
/* for the default line) — and projects it onto the LIVE dialogue voice's */
/* gain (the engine's ONE serial register vs the port's voice pool). The */
/* audible chain: the line's 83 -> 59 -> 35 -> 11 -> the Mute's 0 (the     */
/* -24/tick fade the W153 law ports); the engine's raw-domain steps        */
/* 84 -> 60 -> 36 -> 12 project through Q7_MULT(x,127) to the SAME chain  */
/* within 1 LSB (the W117 audit's own equivalence class — documented, not  */
/* re-derived). The Mute's SdSetSerialAttr(0,0,0) is the CD input's hard  */
/* silence: the port's gain 0 + the voice's end carries the audible law.  */
/*                                                                        */
/* THE FIRE vs THE STOP (the two surfaces stay distinct — the W122 law): */
/* the engine queues the stop walk BEFORE the play task (Sd_XaAudioPlay-   */
/* TaskAdd's Sd_TaskPoolAdd(2) + Sd_TaskPoolAdd(1), sd_call.c:838-842), so */
/* the old line fades to silence and the new line starts only AFTER the   */
/* walk — the single serial stream NEVER overlaps two lines. The port's   */
/* fire (W222) ARMS the stop machine on the old line — the engine's own   */
/* TaskPoolAdd(2) at the fire (sd_call.c:838): the old line FADES        */
/* -24/tick through the walk, its tail persisting into the new line's    */
/* load window — and STAGES the new key-on for the EnableAudio edge      */
/* (W207 — the engine's own audible start, SdSetSerialAttr(0,0,1),       */
/* sd_call.c:970): xa_stop_supersede below completes any in-flight       */
/* machine, arms the fade on the playing line and clears any staged     */
/* key-on BEFORE the new fire's own stage can run (the exclusivity law   */
/* — the DAC-saturation family stays dead: the gain fade 84->60->36->12  */
/* ->0 ends the old line at the Mute, S-2 ticks BEFORE the new key-on's   */
/* edge; the one law — the engine's fire IS a stop task add — now holds  */
/* on every caller: the fire's supersede AND the 38 map stop rows, the    */
/* message-END/skip-gate stops).                                          */
/* ==================================================================== */

/* the machine's Cleanup effects (sd_call.c:1125-1137), shared by the     */
/* walk's Cleanup state, the pool-death resets and the fire's supersede:  */
/* isXaStopping=false; xaAudioIdx=0 (the stream END — the generation      */
/* guard: a newer fire owns the clock now); xaStopState=FadeOut; the      */
/* `if (bgmFadeSpeed == 0) volumeBgm = 40` restore — routed through      */
/* sh1_bgm_xa_duck(0) (the W149 #706 law — the guard is INSIDE the       */
/* function: it checks g_bgmSdFadeSpeed, the decomp's own bgmFadeSpeed    */
/* twin, so the two laws stay coherent); Sd_TaskPoolUpdate() is the      */
/* engine's pool advance — the port's synchronous form has no pool (the   */
/* W122 collapse).                                                       */
static void xa_stop_machine_complete(void) {
    g_xaStopping = 0;
    g_xaStopVoice = -1;                 /* xaAudioIdx = 0, sd_call.c:1127  */
    g_xaStopState = XaStopState_FadeOut;/* sd_call.c:1128                  */
    if (g_xaStopGen == g_dlgStreamGen) {
        g_dlgStreamLeft = -1.0;         /* the stream the machine stopped   */
        sh1_bgm_xa_duck(0);             /* :1130-1133 via the W149 law     */
    }
    /* W222: a machine that stopped an OLDER stream than the current one
     * (a newer fire's line owns the timeline) restores NOTHING. The
     * engine's own pool ORDER runs the stop walk's volumeBgm = 40 restore
     * (:1130-1133) BEFORE the new play's Initialize re-drops it to 24
     * (sd_call.c:862-866 — the stop task pops at :1135 first), so the NET
     * window over the new line is the duck; the port's fire-time duck(1)
     * already owns it — restoring here would lift the BGM over the new
     * line's whole window (an engine-impossible state).                    */
    /* Sd_TaskPoolUpdate() — the pool advance: no pool in the port (the
     * W122 collapse); cdErrorCount = 0 (:1136) — the port's CD never
     * fails (the synchronous collapse), nothing to count. */
}

/* the immediate end — the old W122 stop's sweep body (key_off + the     */
/* hard playing=0), used by the machine's saturation guard and the fire's */
/* supersede: every playing dialogue voice EXCEPT skipVoice.             */
static void dlg_playing_end(int skipVoice) {
    for (int i = 0; i < g_dlgBindCount; i++) {
        int vi = g_dlgBind[i].voiceIdx;
        if (vi < 0 || vi >= g_voiceCount) continue;
        if (vi == skipVoice) continue;
        Sh1AudioVoice *v = &g_voices[vi];
        if (!v->playing) continue;
        if (v->adsr.on && v->adsr.phase != SH1_ADSR_OFF) {
            sh1_adsr_key_off(&v->adsr);
            if (v->adsr.phase == SH1_ADSR_OFF) v->playing = 0;
        } else {
            v->playing = 0;
        }
    }
}

/* W222: the fire's own pre-stop (the play task's old-stream end): the  */
/* engine queues the stop walk BEFORE the play task (Sd_XaAudioPlay-    */
/* TaskAdd's Sd_TaskPoolAdd(2) + Sd_TaskPoolAdd(1), sd_call.c:838-842)  */
/* — the OLD line keeps streaming and FADES -24/tick through the whole */
/* stop walk (Sd_XaVolumeSet(volumeXa, volumeXa); volumeXa -= 24,       */
/* sd_call.c:1094-1103), the Mute's SdSetSerialAttr(0,0,0) ends it      */
/* (:1105-1113), and the new line only becomes audible at the load      */
/* walk's EnableAudio (SdSetSerialAttr(0,0,1), :970) — the old line's   */
/* TAIL persists, fading, through the whole S+8-tick window after the  */
/* fire. The old W122/W153-A synchronous collapse cut that tail to      */
/* playing=0 AT the fire tick (~0.2-0.4 s of clipped silence on every   */
/* chained page — the audible half of the owner's "voices skip ahead    */
/* and bug out"). THE FIX: the supersede now ARMS the SAME four-state    */
/* machine the standalone SD_Call(19) arms — the engine's fire IS a     */
/* stop task add (one law, two callers). The in-flight-machine           */
/* completion stays (the port's documented single-walk collapse of the  */
/* engine's double-stop class: the standing walk's Cleanup, then the    */
/* fresh task-2's post-Mute walk — the AMUSE2 fire+18 emulator form).   */
/* The new line's key-on timing does NOT shift: the stage still lands at */
/* the EnableAudio edge (fire+S+8), S still computed from the OLD        */
/* standing volume (the W166 arm below reads g_xaVol BEFORE the        */
/* Initialize write).                                                    */
static void xa_stop_supersede(void) {
    if (g_xaStopping)
        xa_stop_machine_complete();
    /* the arm — the engine's TaskPoolAdd(2) at the fire (sd_call.c:838):
     * the OLD playing line becomes the machine's fade voice, from the
     * OLD standing serial volume. The fade rides g_xaStopVol (the
     * engine's volumeXa as the stop walk sees it): the port's shared
     * g_xaVol is the NEW fire's Initialize pair (the W153-A fire-time
     * collapse of sd_call.c:900-901 — in the engine that write lands
     * mid-load-walk, AFTER the whole stop walk, so the engine never lets
     * the fade step the new line's volume either).                       */
    g_xaStopping = 1;                    /* isXaStopping, sd_call.c:1090  */
    g_xaStopGen = g_dlgStreamGen;        /* the OLD stream's generation   */
    g_xaStopVoice = -1;                  /* the live old line (or none)   */
    for (int i = 0; i < g_dlgBindCount; i++) {
        int vi = g_dlgBind[i].voiceIdx;
        if (vi < 0 || vi >= g_voiceCount) continue;
        if (g_voices[vi].playing) { g_xaStopVoice = vi; break; }
    }
    g_xaStopVol = g_xaVol;               /* the OLD standing volumeXa     */
    g_xaStopState = XaStopState_FadeOut; /* the fresh walk's first state  */
    /* the XA EXCLUSIVITY law's guard (the W122 DAC-saturation family
     * stays dead): every playing dialogue voice the machine is NOT
     * fading ends NOW — the engine's single serial stream has no such
     * class, but the port's synchronous fire can leave one (a machine-
     * external leftover the walk would never re-capture).               */
    dlg_playing_end(g_xaStopVoice);
    /* W207: any STAGED key-on dies with the old stream — the new fire
     * owns the timeline (the engine's TaskPoolAdd(2) compaction removes
     * the standing play task, sd_call.c:1203-1220: the superseded line
     * never reaches EnableAudio, so it never becomes audible). The new
     * fire re-stages its OWN key-on below (the EnableAudio edge).       */
    g_xaKeyonVoice = -1;
}

int sh1_audio_dialogue_xa_fire(int sfxId) {
    if (g_disabled || sfxId <= 0) return -1;
    /* W128-F (THE CUTSCENE FREEZE FIX): sweep the chara corpus ONLY when
     * THIS line's payload is actually missing — cs_xa_resolve's own
     * payload-gap law, applied to the fire. The old unconditional scan
     * made the FIRST dialogue fire stall the cutscene for the whole
     * corpus sweep (a measured 827 ms single-frame freeze, frame 304 of
     * 450 on NURSE2 — 38 GLBs / 266 MB of JSON re-parsed mid-cutscene)
     * even when the line was ALREADY registered at the boot: the
     * NURSE2 4662 line's speaker IS the DMS roster's own auto-actor
     * (BLISA.glb — its voices registered at boot via the auto-actor's
     * cutscene_xa_voices_register), so the sweep re-registered 51
     * already-known lines for nothing and froze the frame. The scan
     * stays lazy for the GENUINE gap (the W114 speaker-staging law: a
     * fired line whose speaker's GLB is NOT among the roster's
     * auto-actors — CAFE's Cybil, the ENDC SIBYL family — the sweep
     * registers it exactly as before; the diagnostics census changes
     * only for the already-registered class). */
    {
        int have = 0;
        for (int i = 0; i < g_xaCount; i++)
            if (g_xa[i].sfxId == sfxId) { have = 1; break; }
        /* W155: the gap law is TARGETED — THIS line's id maps to its own
         * chara GLB (the voice index) and only that GLB opens; the full
         * sweep stays the fallback (no index / unmapped id / still
         * missing after the targeted pass — scan_ids' contract). */
        if (!have) cs_xa_corpus_scan_ids(&sfxId, 1);  /* the payloads */
    }
    /* THE XA EXCLUSIVITY LAW: the engine's CD-XA channel is ONE stream —
     * a new Sd_XaAudioPlayTaskAdd REPLACES the playing line (the drive
     * filter re-targets; the old task's stream ends — sd_call.c:828-860,
     * the XaLoadState_Initialize re-issue). The engine ALSO issues the
     * explicit SD_Call(19) stop at each page advance (map_msg.c:277-280).
     * Without the stop, the fire's key-on overlaps the prior line and
     * the summed voices saturate the DAC (the owner's "heavily
     * distorted" family: the clipping at full scale). W222: the fire's
     * pre-stop IS the engine's own stop task (the TaskPoolAdd(2) at
     * sd_call.c:838) — xa_stop_supersede above ARMS the four-state
     * machine on the old line (the -24/tick fade; the Mute ends it S-2
     * ticks before the new key-on's EnableAudio edge — the single serial
     * stream never overlaps two lines at full scale).                  */
    xa_stop_supersede();
    int vi = -1;
    for (int i = 0; i < g_dlgBindCount; i++)
        if (g_dlgBind[i].sfxId == sfxId) { vi = g_dlgBind[i].voiceIdx; break; }
    if (vi < 0 || vi >= g_voiceCount) {
        /* a fresh bind (or a pool reset between arms re-binds)         */
        sh1_perf_enter(SH1_PERF_XA_BIND);   /* W128-F */
        vi = xa_pool_bind(sfxId);
        sh1_perf_exit();
        if (vi < 0) {
            /* W183-F3: THE DATA-ONLY FIRE COMPLETES (the 12 XA tails —
             * ENDC 4814/4815, LAST12's AR-family ids, UFO2 9315 — the
             * rip's chara-GLB payload gap, NEVER the engine's). The
             * engine streams XA from CD: Sd_XaAudioPlayTaskAdd's own
             * xaFileIdx test (sd_call.c:832) is TRUE for every shipped
             * audioCmd id — a payload-absent fire NEVER occurs there,
             * and the engine's fire ALWAYS runs the WHOLE task add:
             * the pending flag + vSync reset (:834-836), TaskPoolAdd(2)
             * (the implicit stop from the standing volume, :838), the
             * SYNCHRONOUS xaAudioIdx write (:840 — Sd_AudioStreaming-
             * Check reads XaPlaying THIS tick), TaskPoolAdd(1) (the
             * 8-state load walk, :843), and the stream clock the
             * executor runs (audioLength + 32 VBlanks, :935/:1732-1797)
             * — the dialogue page's XA-load hold and the drivers' exit
             * gates ride exactly that arm (map_msg.c:122-139,
             * events_util.c:564-580). The port's data-only row keeps
             * the engine's fire-completion semantics minus the audible
             * voice: the TASK-POOL TIMELINE arms verbatim below, the
             * serial volume writes land (volumeXa's own state — the
             * next stop walk's fade origin), and the stream clock runs
             * the honest +32-VBlank tail (audioLength is unknowable
             * without the payload — the engine's gSDXATable row exists
             * there and its executor would run its own audioLength+32).
             * The AUDIBLE surface alone stays out — no voice (no
             * payload — the line is silent) and no duck (the W149
             * payload-bound law stands: the duck is the audible line's
             * own arm, sd_call.c:861-866). The dialogue timing, the
             * stream-generation latch and the page advance continue
             * exactly as the engine's — just silently. */
            LOG_DBG("[audio] dialogue XA sfxId %d: no payload staged — "
                   "data-only; the fire COMPLETES (the engine's own "
                   "task-pool arm, sd_call.c:828-844 — the line is "
                   "silent)\n", sfxId);
            g_xaStopTicks = xa_stop_walk_ticks(g_xaVol);  /* TaskPoolAdd(2) */
            g_xaLoadTicks = 0;        /* the compaction's task-1 removal */
            g_xaTaskPending = 0;      /* the compaction's pending clear   */
            g_xaIdxEngine = sfxId;    /* :840 — the sync xaAudioIdx write  */
            g_xaTaskPending = 1;      /* :834 — armed for the load walk    */
            g_xaIdxQueued = sfxId;   /* the xaAudioIdxCheck form          */
            g_xaLoadTicks = 8;        /* TaskPoolAdd(1): the load walk     */
            int serialVol = xa_line_serial_vol(sfxId);
            g_xaVol = serialVol;                 /* gSDVolConfig.volumeXa  */
            g_xaVolToSet = serialVol;            /* volumeXaToSet (:900-901
                                                * — the play's Initialize
                                                * write, ported to the arm) */
            g_dlgStreamLeft = 32.0;   /* audioLength 0 + the 32-VBlank tail
                                       * (sd_call.c:935) — the honest floor
                                       * for a row the port cannot read   */
            g_dlgStreamGen++;         /* the NEW stream's generation latch  */
            return -1;   /* no voice slot: the data-only marker (the callers
                        * ignore it — sh1_audio_sd_call's fire stands, the
                        * task-pool timeline above IS the fire's effect) */
        }
        if (g_dlgBindCount < SH1_AUDIO_MAX_XA) {
            g_dlgBind[g_dlgBindCount].sfxId = sfxId;
            g_dlgBind[g_dlgBindCount].voiceIdx = vi;
            g_dlgBindCount++;
        }
    }
    Sh1AudioVoice *v = &g_voices[vi];
    /* W166: THE TASK-POOL TIMELINE ARM — the engine's own fire order
     * (Sd_XaAudioPlayTaskAdd, sd_call.c:828-844): the stop task (2)
     * queues FIRST, from the OLD standing volumeXa (the play's
     * Initialize resets the vol LATER, in the load walk); the compaction
     * law (Sd_TaskPoolAdd(2), :1203-1220) removes any standing play
     * task and clears the pending flag; xaAudioIdx is set SYNCHRONOUSLY
     * (:840 — Sd_AudioStreamingCheck returns XaPlaying THIS tick); the
     * play task (1) queues behind (the 8-state load walk). */
    {
        g_xaStopTicks = xa_stop_walk_ticks(g_xaVol);   /* TaskPoolAdd(2) */
        g_xaLoadTicks = 0;              /* the compaction's task-1 removal */
        g_xaTaskPending = 0;             /* the compaction's pending clear   */
        g_xaIdxEngine = sfxId;           /* :840 — the sync xaAudioIdx set   */
        g_xaTaskPending = 1;             /* :834 — armed for the load walk   */
        g_xaIdxQueued = sfxId;           /* xaAudioIdxCheck                  */
        g_xaLoadTicks = 8;               /* TaskPoolAdd(1): the load walk    */
    }
    /* W153-A: the play's Initialize law (sd_call.c:900-901): EVERY play
     * writes volumeXa = volumeXaToSet = the line's value — a stale
     * stepped gain (the machine's partial walk on this same voice) never
     * bleeds into a (re-)keyed line. The write lands AT THE FIRE (the
     * arm) exactly as the engine's load-walk Initialize state applies it
     * mid-walk (sd_call.c:900-901): inaudible either way — the serial mix
     * only opens at EnableAudio (:970). */
    int serialVol = xa_line_serial_vol(sfxId);
    g_xaVol = serialVol;                    /* gSDVolConfig.volumeXa      */
    g_xaVolToSet = serialVol;               /* gSDVolConfig.volumeXaToSet */
    v->gain = (float)serialVol / 128.0f;
    /* W149: THE VOICE-LINE DUCK — Sd_XaAudioPlay's XaLoadState_Initialize
     * drops the BGM master target to 24 of the 0..40 scale for the life
     * of the line (sd_call.c:861-866; the gate there is `bgmFadeSpeed ==
     * 0`, honoured inside sh1_bgm_xa_duck). The engine reaches this arm
     * only for a line with a real XA row (`xaFileIdx != 0`,
     * sd_call.c:832) — i.e. exactly the payload-bound path above. W183-F3:
     * the data-only completion (the block above) keeps this payload-bound
     * law on purpose — the duck is the AUDIBLE line's own arm, and the
     * port's data-only line is silent (nothing to duck for).            */
    sh1_bgm_xa_duck(1);
    /* W207-XAANCHOR: THE AUDIBLE KEY-ON IS STAGED, NOT FIRED. The engine
     * keys the audible stream at the load walk's EnableAudio state —
     * SdSetSerialAttr(0, 0, 1), sd_call.c:970 (the serial CD-mix ON,
     * smf_snd.c:440-466) — the LAST of the 8 load-walk states, i.e. the
     * implicit-stop walk (S ticks) + 8 states after the fire; every tick
     * before that is SILENT (the mix off since the standing Mute,
     * sd_call.c:1110; the volume writes of the Initialize state land
     * inaudibly). The port's key-on now rides the SAME edge the W166
     * ladder and the #925 stream clock already anchor to (the
     * g_xaLoadTicks == 0 transition in sh1_audio_dialogue_xa_clock —
     * the tick that re-arms g_xaIdxEngine). The old form keyed the
     * voice HERE, at the fire (the W122 collapse): measured against the
     * cutscene emulator's serial taps, that started every line
     * fire+11..fire+24 ticks (~0.37-0.80 s at the 30 Hz tick) EARLY —
     * the "voices skip ahead" family's residual. The pool-voice arm
     * below stages the voice; the clock's edge applies the SPU key-on
     * form verbatim (counter reset + playing + the ADSR Attack from 0,
     * spu.cpp:975/:986 — the same three writes the fire used to make). */
    g_xaKeyonVoice = vi;    /* staged: keyed at the EnableAudio edge */
    {
        int len = 0;
        for (int i = 0; i < g_xaCount; i++)
            if (g_xa[i].sfxId == sfxId) len = g_xa[i].audioLength;
        if (len <= 0)     /* a voice row without the field: the payload */
            len = (int)(60.0 * (double)v->frames / (double)v->rate + 0.5);
        g_dlgStreamLeft = (double)(len + 32);
        g_dlgStreamGen++;   /* W153-A: the NEW stream's generation — the
                             * machine's Cleanup ends only the stream it
                             * stopped, never a newer fire's clock       */
    }
    LOG_DBG("[audio] dialogue XA fires: sfxId %d (%.2f s line, gain %.3f,"
           " key-on staged at EnableAudio — fire+S+8)\n",
           sfxId, (double)v->frames / (double)v->rate, (double)v->gain);
    return vi;
}

/* THE STOP TASK — SD_Call(19) (map_msg.c:277-280/:183-186, the 38 map stop rows,
 * the walk's skip gates/message ends): the engine's XA stop is the FOUR-
 * STATE per-tick machine (sd_call.c:1088-1142, the W153-A block above),
 * NOT an immediate stop — this call ARMS it (Sd_XaAudioStopTaskAdd,
 * sd_call.c:1081-1085) and the walk in sh1_audio_dialogue_xa_clock
 * advances ONE STATE PER GAME TICK, fading the live line -24/tick to the
 * Mute, then the Cleanup (the duck restore + the stream end). The old
 * immediate-stop form (key_off + playing=0 at the call) was the W122
 * collapse — superseded by the machine (the audible law). */
void sh1_audio_dialogue_xa_stop(void) {
    /* Sd_XaAudioStopTaskAdd (sd_call.c:1081-1085): the task add. A re-
     * issue while the machine walks is the engine's own duplicate
     * compaction (Sd_TaskPoolAdd's same-task removal, sd_call.c:1208-
     * 1220): the walk CONTINUES from its standing state — only an idle
     * machine arms fresh. */
    /* W166: the task-pool compaction twin (Sd_TaskPoolAdd(2),
     * sd_call.c:1203-1220): a standing play task is REMOVED and the
     * pending flag cleared — a STOP issued during a pending play
     * cancels it (the check's pending classes die with it); the stop
     * walk itself then clears xaAudioIdx at its Cleanup.
     * W207: the STAGED key-on dies with the cancelled play task — the
     * engine's line never reaches EnableAudio, so it never becomes
     * audible (sd_call.c:1203-1220 removes the task-1 entry; the load
     * walk's SdSetSerialAttr(0,0,1) at :970 never runs). */
    if (g_xaLoadTicks > 0) {
        g_xaLoadTicks = 0;
        g_xaTaskPending = 0;
        g_xaKeyonVoice = -1;
    }
    g_xaStopTicks = xa_stop_walk_ticks(g_xaVol);   /* the stop task queues */
    if (!g_xaStopping) {
        g_xaStopping = 1;                       /* isXaStopping, :1090     */
        g_xaStopGen = g_dlgStreamGen;            /* the stream it stops    */
        g_xaStopVoice = -1;                      /* the live line (or none) */
        for (int i = 0; i < g_dlgBindCount; i++) {
            int vi = g_dlgBind[i].voiceIdx;
            if (vi < 0 || vi >= g_voiceCount) continue;
            if (g_voices[vi].playing) { g_xaStopVoice = vi; break; }
        }
        g_xaStopVol = g_xaVol;               /* W222: the fade origin —    */
        /* the standing volumeXa at the arm (the same value the walk's
         * tick count below is computed from — the engine's single
         * variable at the task add).                                  */
        /* the arm's standing volume: g_xaVol IS gSDVolConfig.volumeXa —
         * the fired line's serial gain (the play's Initialize write,
         * sd_call.c:900) while the line plays, 0 after a completed stop
         * (the Mute's write) — the engine's own single variable, never
         * re-read here. */
        LOG_DBG("[audio] SD_Call(19): the XA stop task arms — volumeXa %d,"
               " the machine walks (FadeOut -24/tick -> Mute -> PauseDisc "
               "-> Cleanup, sd_call.c:1088-1142)\n", g_xaVol);
    }
    /* the saturation guard (the W122 exclusivity law preserved): every
     * playing dialogue voice the machine is NOT fading ends NOW — the
     * engine's single serial stream has no such class, but the port's
     * synchronous fire can leave one when a page advances faster than
     * the walk (a machine-external leftover never re-captured).        */
    dlg_playing_end(g_xaStopVoice);
}

/* W127: Sd_AudioStreamingCheck's PoC twin (the CD-XA drive state the map
 * drivers' exit steps hold on — e.g. NURSE2 case 14, map7_s01_2.c:500
 * `if (Sd_AudioStreamingCheck() != AudioStreamingState_None) break;`).
 * The engine's states: None (idle) / XaLoadPending / XaPlaying; the PoC
 * fires lines synchronously (no CD latency), so "a dialogue line is
 * streaming" == the stream clock still runs. W137: the clock, not the
 * voice — v->playing is cleared by the mixer, which does not run while
 * muted, without an audio device, or in a --shot render, and every hold on
 * the stream's end then never released. */
int sh1_audio_dialogue_xa_active(void) {
    return !g_disabled && g_dlgStreamLeft >= 0.0;
}

/* W166: Sd_AudioStreamingCheck (sd_call.c:151-186) — the exact ladder
 * on the twin timeline. W207: the AUDIBLE playback now rides the same
 * twin — the key-on lands at the load walk's EnableAudio edge (the
 * engine's SdSetSerialAttr(0,0,1), sd_call.c:970 — the ladder's own
 * XaPlaying window for the line OPENS at that tick, :968); the fire
 * tick is silent (the old fire-synchronous key-on was the W122
 * collapse, corrected by the measured emulator cadence). THIS check is
 * what the drivers' exit gates consult, and it carries the engine's
 * per-tick class exactly:
 *   xaAudioIdx != 0                          -> XaPlaying       (:156)
 *   isAudioLoading (VAB/KDT)                 -> VabPlaying       (:159;
 *     not modelled on the dialogue path — no driver gate tests it)
 *   xaPreLoadState != 0                      -> XaLoading        (:163;
 *     the preload twin is the documented follow-up)
 *   !XaTaskPending && currentTask == 0       -> None             (:171)
 *   !XaTaskPending (a task still walks)      -> AudioTaskPending (:176)
 *   else (XaTaskPending)                     -> XaLoadPending    (:182) */
int sh1_audio_dialogue_xa_check(void) {
    if (g_xaIdxEngine != 0)
        return SH1_XA_CHK_PLAYING;
    if (!g_xaTaskPending) {
        if (g_xaStopTicks == 0 && g_xaLoadTicks == 0)
            return SH1_XA_CHK_NONE;
        return SH1_XA_CHK_TASK_PENDING;
    }
    return SH1_XA_CHK_LOAD_PENDING;
}

/* one game tick of the stream clock (the walk's own dt) + the W153-A
 * stop machine's ONE STATE PER GAME TICK (the engine's one Sd_XaAudioStop
 * step per Sd_TaskPoolExecute per MainLoop iteration, sd_call.c:1686-
 * 1714 — the 30 Hz walk tick, this clock's own cadence) */
void sh1_audio_dialogue_xa_clock(double dt) {
    int wasStreaming = (g_dlgStreamLeft >= 0.0);
    /* W187-CLK: THE LENGTH WINDOW'S ORIGIN — EnableAudio, NOT the fire.
     * The engine zeroes the length tracking TWICE: once at the fire
     * (Sd_XaAudioPlayTaskAdd, sd_call.c:834-836) and once again at the
     * load walk's EnableAudio state (:967-978, the tracking reset at
     * :971-972: `vSyncTimeSinceBoot = VSync(SyncMode_Count);
     * xaAudioPlayCurrentTime = 0`), and the
     * expiry test (Sd_TaskPoolExecute's tail, :1785-1796) can only queue
     * the auto-stop when `currentTask == 0` — the pool IDLE — so the
     * fire-tick anchor is WIPED at EnableAudio: the effective window is
     * EnableAudio -> (audioLength + 32 VBlanks) -> the auto-stop walk.
     * The old form ran the countdown from the FIRE tick, concurrently
     * with the implicit-stop walk + the 8-state load walk below, so
     * every Sd_AudioStreamingCheck hold (NURSE2 case 14,
     * map7_s01_2.c:500; AMUSE2 43; ENDAA 13; LAST3 31/36; the A7
     * cls-3 guards) released (S+8) ticks — ~11 VBlanks at the 1-vb
     * rung, ~22 at 2-vb — EARLY, and a line whose window the walk
     * spans armed the auto-stop MID-WALK (cancelling g_xaLoadTicks —
     * an engine-impossible state: the expiry needs the pool idle). The
     * countdown now starts ONLY once the walk is done: the tick AFTER
     * the EnableAudio edge (g_xaLoadTicks == 0, the same edge that
     * re-arms g_xaIdxEngine below), exactly the engine's reset law. */
    if (g_xaStopTicks > 0 || g_xaLoadTicks > 0) {
        /* the task-pool walk runs: the XaPlaying/XaLoadPending classes
         * ride the ladder (g_xaIdxEngine / g_xaTaskPending), but the
         * length clock is not armed yet (sd_call.c:971-972 resets it
         * at EnableAudio — the fire's own :835-836 zero is dead state) */
    } else if (g_dlgStreamLeft >= 0.0) {
        g_dlgStreamLeft -= dt * 60.0;
    }
    /* W166: THE TIMELINE WALK — one pool task per tick, the engine's own
     * order (Sd_TaskPoolExecute, sd_call.c:1686-1714: the stop task (2)
     * runs to its Cleanup BEFORE the play task (1) starts):
     *   the stop walk's last tick = the Cleanup state (sd_call.c:1124-
     *   1136): xaAudioIdx = 0 (:1127) — the XaPlaying window CLOSES.
     *   the load walk's tick 2-from-end = StartRead (:958-963): the
     *   pending flag clears; its last tick = EnableAudio (:967-978):
     *   xaAudioIdx = the line's idx (:968) — the XaPlaying window for
     *   the line's own duration OPENS. */
    if (g_xaStopTicks > 0) {
        g_xaStopTicks--;
        if (g_xaStopTicks == 0) {
            g_xaIdxEngine = 0;            /* the Cleanup: :1127           */
        }
    } else if (g_xaLoadTicks > 0) {
        g_xaLoadTicks--;
        if (g_xaLoadTicks == 7) {
            /* W222: the load walk's INITIALIZE state (sd_call.c:862-904 —
             * the walk's FIRST state, i.e. fire+S ticks, AFTER the stop
             * walk): volumeXa = volumeXaToSet = the line's value (:900-
             * 901). The port wrote the pair at the fire (the W153-A
             * collapse); this re-asserts the value at the engine's own
             * position — the AUDIBLE gain of a same-slot re-key (the
             * bind cache's voice is BOTH the fading old line and the
             * staged new line) was zeroed by the fade's Mute; the
             * engine's mid-walk write is what restores the full serial
             * volume before the EnableAudio key-on (without it the re-
             * keyed line would inherit the faded gain — the W153-A law
             * broken by the fire-time collapse). g_xaVol holds the
             * Initialize value (the fire's write; the superseded fade
             * never steps the shared pair). */
            if (g_xaKeyonVoice >= 0 && g_xaKeyonVoice < g_voiceCount)
                g_voices[g_xaKeyonVoice].gain = (float)g_xaVol / 128.0f;
        }
        if (g_xaLoadTicks == 1)
            g_xaTaskPending = 0;          /* StartRead: :962             */
        if (g_xaLoadTicks == 0) {
            g_xaIdxEngine = g_xaIdxQueued; /* EnableAudio: :968           */
            /* W207-XAANCHOR: THE AUDIBLE KEY-ON — the same EnableAudio
             * tick the engine opens the serial CD-mix (SdSetSerialAttr
             * (0, 0, 1), sd_call.c:970 — the load walk's 8th and last
             * state; the fire was silent: the mix has been off since the
             * standing Mute, sd_call.c:1110). The staged voice keys on
             * NOW — the SPU key-on form the fire used to apply at the
             * fire tick (the W122 collapse): the counter reset, playing,
             * the ADSR Attack from 0 (spu.cpp:975/:986). The gain is NOT
             * re-written here: the engine's EnableAudio state touches
             * only the mix (xaAudioIdx :968, the attr :970, the tracking
             * reset :971-972) — the volume rode the load walk's
             * Initialize write (sd_call.c:900-901, ported to the fire's
             * arm). A stage of -1 (cancelled / superseded / data-only)
             * keys nothing — exactly the engine's silent classes. */
            if (g_xaKeyonVoice >= 0 && g_xaKeyonVoice < g_voiceCount) {
                Sh1AudioVoice *kv = &g_voices[g_xaKeyonVoice];
                kv->counter = 0;              /* the SPU key-on reset */
                kv->playing = 1;              /* (spu.cpp:975)        */
                sh1_adsr_key_on(&kv->adsr);   /* Attack from 0 (:986) */
                g_active = 1;
                LOG_DBG("[audio] dialogue XA key-on at EnableAudio:"
                       " voice %d — the serial mix opens (SdSetSerialAttr"
                       "(0,0,1), sd_call.c:970)\n", g_xaKeyonVoice);
            }
            g_xaKeyonVoice = -1;              /* the stage is consumed */
        }
    }
    /* W166: THE LINE-END AUTO-STOP — the executor's own length tail
     * (sd_call.c:1785-1797: xaAudioPlayCurrentTime > xaAudioLength ->
     * the stop task queues; its Cleanup clears xaAudioIdx) — armed the
     * tick the stream clock expires. */
    if (wasStreaming && g_dlgStreamLeft < 0.0) {
        g_xaStopTicks = xa_stop_walk_ticks(g_xaVol);
        g_xaLoadTicks = 0;
        g_xaTaskPending = 0;
    }
    if (!g_xaStopping) return;
    Sh1AudioVoice *v = (g_xaStopVoice >= 0 && g_xaStopVoice < g_voiceCount
                        && g_voices[g_xaStopVoice].pcm)
                       ? &g_voices[g_xaStopVoice] : NULL;
    switch (g_xaStopState) {
    case XaStopState_FadeOut:                 /* sd_call.c:1094-1103      */
        if (v) v->gain = (float)g_xaStopVol / 128.0f; /* Sd_XaVolumeSet   */
        g_xaStopVol -= 24;                    /* volumeXa -= 24           */
        /* W222: the fade rides the machine's own snapshot; the engine's
         * real variable pair steps only on the STANDALONE walk (the
         * machine's stream is still current — no newer fire owns the
         * pair). At a superseding fire the engine's Initialize write
         * (sd_call.c:900-901) lands mid-load-walk — AFTER the whole
         * stop walk — so the port's fire-time Initialize value (the NEW
         * line's) must NOT be stepped down by the OLD line's fade:   */
        if (g_xaStopGen == g_dlgStreamGen) {
            g_xaVol = g_xaStopVol;           /* the standalone: the real  */
            g_xaVolToSet = g_xaStopVol;      /* pair steps (:1096-1097)    */
        }
        if (g_xaStopVol < 2) g_xaStopState = XaStopState_Mute; /* :1099-1102 */
        break;

    case XaStopState_Mute:                    /* sd_call.c:1105-1113      */
        g_xaStopVol = 0;                      /* the fade pair's Q7(0)     */
        /* W222: the engine's Mute zeroes the REAL volumeXa pair — the
         * standalone walk (stream current) does exactly that (the next
         * fire then queues its stop from 0, S=4 — the W187-B F4 law);
         * a superseded walk leaves the shared pair at the new fire's
         * Initialize value (the engine's post-walk standing IS the
         * Initialize write — sd_call.c:900-901 runs after the Mute):  */
        if (g_xaStopGen == g_dlgStreamGen) {
            g_xaVol = 0;                      /* Q7(0)                     */
            g_xaVolToSet = 0;
        }
        if (v) {
            v->gain = 0.0f;                  /* Sd_XaVolumeSet(0,0)       */
            v->playing = 0;                  /* SdSetSerialAttr(0,0,0):   */
        }                                     /* the CD input's hard       */
        g_xaStopState = XaStopState_PauseDisc;/* silence — the line ENDS   */
        break;

    case XaStopState_PauseDisc:               /* sd_call.c:1115-1123      */
        /* the CD-latency law, collapsed: the PoC has no CD — the CdlPause
         * succeeds on the first attempt (cdErrorCount = 0) and the
         * machine advances to Cleanup — the W122 synchronous-collapse
         * pattern. The engine's FAILING-retry path (cdErrorCount++ until
         * CD_ERROR_LIMIT resets the drive, :1858-1874) is CD latency the
         * port does not emulate (documented). */
        g_xaStopState = XaStopState_Cleanup;
        break;

    case XaStopState_Cleanup:                  /* sd_call.c:1125-1137      */
        xa_stop_machine_complete();
        LOG_DBG("[audio] the XA stop completes (Cleanup: isXaStopping false,"
               " xaAudioIdx 0, volumeBgm restore gated on bgmFadeSpeed —"
               " sd_call.c:1125-1137)\n");
        break;

    default:                                  /* the engine's default:    */
        g_xaStopState = XaStopState_FadeOut;   /* nothing (sd_call.c:1139- */
        break;                                /* 1141) — reset + walk on   */
    }
}

void sh1_audio_cutscene_tick(double t) {
    if (!g_csArmed) return;
    for (int i = 0; i < g_bedCount && i < SH1_AUDIO_MAX_BED; i++) {
        if (g_csStop[i] >= 0.0 && t >= g_csStop[i]) {
            Sh1AudioBedRow *r = &g_bed[i];
            for (int k = 0; k < r->voiceCount; k++) {
                /* W111: the row's stopAt is the driver's own Sd_SfxStop
                 * (the cutscene timeline stop) — the Release law, not the
                 * flat cut (see sh1_audio_bed_stop's cite)               */
                Sh1AudioVoice *v = &g_voices[r->voiceIdx[k]];
                if (v->adsr.on && v->playing &&
                    v->adsr.phase != SH1_ADSR_OFF) {
                    sh1_adsr_key_off(&v->adsr);
                    if (v->adsr.phase == SH1_ADSR_OFF)
                        v->playing = 0;
                } else {
                    v->playing = 0;
                }
            }
            continue;
        }
        if (t >= g_csAt[i] && (g_csAt[i] > 0.0 || g_csRepeat[i] > 0.0)) {
            /* a one-shot fires ONCE when the timer crosses its `at`
             * (the driver's own timer-gated Sd_SfxPlay); a repeat row
             * re-fires every `every` seconds (DRIVR's periodic scrape,
             * map7_s01_2.c:1691-1704's 1.2 s countdown). */
            if (g_csRepeat[i] <= 0.0) {
                if (t >= g_csAt[i] && g_csNext[i] <= g_csAt[i]) {
                    cs_fire_row(i);
                    g_csNext[i] = 1e30;     /* one-shot latch */
                }
            } else if (t >= g_csNext[i]) {
                while (g_csNext[i] <= t)
                    g_csNext[i] += g_csRepeat[i];
                cs_fire_row(i);
            }
        }
    }
    /* W110: the XA VOICELINE rows ride the SAME DMS timeline (the driver's
     * own SD_Call(Sfx_XaAudio*) sites — the room GLB's audio.cutscenes
     * [NAME].events[] data-only rows {kind:"xa", at, sfxId}, emitted by
     * the ripper from the decomp call sites; the PAYLOAD lives in the
     * chara GLBs' extras — the owner's "embed them in the EXTRAs field of
     * the character's GLB" law — registered here by the player's chara
     * boot and fired at exactly the engine's own cutscene time) */
    for (int i = 0; i < g_csXaCount; i++) {
        if (g_csXa[i].voiceIdx < 0 || g_csXa[i].fired) continue;
        if (t >= g_csXa[i].at) {
            Sh1AudioVoice *v = &g_voices[g_csXa[i].voiceIdx];
            v->counter = 0;      /* the SPU key-on reset (spu.cpp:975) */
            v->playing = 1;
            g_csXa[i].fired = 1;
            g_active = 1;
            LOG_DBG("[audio] cutscene XA sfxId %d fires at t=%.1f "
                   "(%.2f s line, gain %.3f)\n",
                   g_csXa[i].sfxId, g_csXa[i].at,
                   (double)v->frames / (double)v->rate,
                   (double)v->gain);
        }
    }
}


/* ==================================================================== */
/* W110: the SPU output stage — the verbatim SwanStation port              */
/*                                                                        */
/* The SPU::Voice::Interpolate() Gaussian kernel (swanstation src/core/  */
/* spu.cpp:1252-1329 — the table verbatim at :1254-1321, the taps at    */
/* :1324-1327):                                                           */
/*   out = gauss[0x0FF-i]*s[-3] + gauss[0x1FF-i]*s[-2] +                */
/*        gauss[0x100+i]*s[-1] + gauss[0x000+i]*s[-0]  (out >> 15)      */
/* with i = the counter's interpolation index (spu.h:165 — bits 4..11,  */
/* i.e. the fractional pitch phase quantized to 1/256) and s the        */
/* decoded sample stream (the ring of 3 history + 28 current samples,  */
/* spu.h:48-49). The kernel is IDENTICAL in DuckStation master (the     */
/* gauss table cross-checked entry-for-entry). A key-on reads ZERO      */
/* history (spu.cpp:972-984: "Samples from the previous block for       */
/* interpolation should be zero"); a wrapped sustain loop reads the     */
/* loop TAIL for the 3 back taps (the ring carries the loop_end        */
/* block's last samples — DecodeBlock spu.cpp:1225-1228).               */
/* ==================================================================== */
static const short sh1_spu_gauss[0x200] = {
    -0x001, -0x001, -0x001, -0x001, -0x001, -0x001, -0x001, -0x001,
    -0x001, -0x001, -0x001, -0x001, -0x001, -0x001, -0x001, -0x001,
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0001,
    0x0001, 0x0001, 0x0001, 0x0002, 0x0002, 0x0002, 0x0003, 0x0003,
    0x0003, 0x0004, 0x0004, 0x0005, 0x0005, 0x0006, 0x0007, 0x0007,
    0x0008, 0x0009, 0x0009, 0x000A, 0x000B, 0x000C, 0x000D, 0x000E,
    0x000F, 0x0010, 0x0011, 0x0012, 0x0013, 0x0015, 0x0016, 0x0018,
    0x0019, 0x001B, 0x001C, 0x001E, 0x0020, 0x0021, 0x0023, 0x0025,
    0x0027, 0x0029, 0x002C, 0x002E, 0x0030, 0x0033, 0x0035, 0x0038,
    0x003A, 0x003D, 0x0040, 0x0043, 0x0046, 0x0049, 0x004D, 0x0050,
    0x0054, 0x0057, 0x005B, 0x005F, 0x0063, 0x0067, 0x006B, 0x006F,
    0x0074, 0x0078, 0x007D, 0x0082, 0x0087, 0x008C, 0x0091, 0x0096,
    0x009C, 0x00A1, 0x00A7, 0x00AD, 0x00B3, 0x00BA, 0x00C0, 0x00C7,
    0x00CD, 0x00D4, 0x00DB, 0x00E3, 0x00EA, 0x00F2, 0x00FA, 0x0101,
    0x010A, 0x0112, 0x011B, 0x0123, 0x012C, 0x0135, 0x013F, 0x0148,
    0x0152, 0x015C, 0x0166, 0x0171, 0x017B, 0x0186, 0x0191, 0x019C,
    0x01A8, 0x01B4, 0x01C0, 0x01CC, 0x01D9, 0x01E5, 0x01F2, 0x0200,
    0x020D, 0x021B, 0x0229, 0x0237, 0x0246, 0x0255, 0x0264, 0x0273,
    0x0283, 0x0293, 0x02A3, 0x02B4, 0x02C4, 0x02D6, 0x02E7, 0x02F9,
    0x030B, 0x031D, 0x0330, 0x0343, 0x0356, 0x036A, 0x037E, 0x0392,
    0x03A7, 0x03BC, 0x03D1, 0x03E7, 0x03FC, 0x0413, 0x042A, 0x0441,
    0x0458, 0x0470, 0x0488, 0x04A0, 0x04B9, 0x04D2, 0x04EC, 0x0506,
    0x0520, 0x053B, 0x0556, 0x0572, 0x058E, 0x05AA, 0x05C7, 0x05E4,
    0x0601, 0x061F, 0x063E, 0x065C, 0x067C, 0x069B, 0x06BB, 0x06DC,
    0x06FD, 0x071E, 0x0740, 0x0762, 0x0784, 0x07A7, 0x07CB, 0x07EF,
    0x0813, 0x0838, 0x085D, 0x0883, 0x08A9, 0x08D0, 0x08F7, 0x091E,
    0x0946, 0x096F, 0x0998, 0x09C1, 0x09EB, 0x0A16, 0x0A40, 0x0A6C,
    0x0A98, 0x0AC4, 0x0AF1, 0x0B1E, 0x0B4C, 0x0B7A, 0x0BA9, 0x0BD8,
    0x0C07, 0x0C38, 0x0C68, 0x0C99, 0x0CCB, 0x0CFD, 0x0D30, 0x0D63,
    0x0D97, 0x0DCB, 0x0E00, 0x0E35, 0x0E6B, 0x0EA1, 0x0ED7, 0x0F0F,
    0x0F46, 0x0F7F, 0x0FB7, 0x0FF1, 0x102A, 0x1065, 0x109F, 0x10DB,
    0x1116, 0x1153, 0x118F, 0x11CD, 0x120B, 0x1249, 0x1288, 0x12C7,
    0x1307, 0x1347, 0x1388, 0x13C9, 0x140B, 0x144D, 0x1490, 0x14D4,
    0x1517, 0x155C, 0x15A0, 0x15E6, 0x162C, 0x1672, 0x16B9, 0x1700,
    0x1747, 0x1790, 0x17D8, 0x1821, 0x186B, 0x18B5, 0x1900, 0x194B,
    0x1996, 0x19E2, 0x1A2E, 0x1A7B, 0x1AC8, 0x1B16, 0x1B64, 0x1BB3,
    0x1C02, 0x1C51, 0x1CA1, 0x1CF1, 0x1D42, 0x1D93, 0x1DE5, 0x1E37,
    0x1E89, 0x1EDC, 0x1F2F, 0x1F82, 0x1FD6, 0x202A, 0x207F, 0x20D4,
    0x2129, 0x217F, 0x21D5, 0x222C, 0x2282, 0x22DA, 0x2331, 0x2389,
    0x23E1, 0x2439, 0x2492, 0x24EB, 0x2545, 0x259E, 0x25F8, 0x2653,
    0x26AD, 0x2708, 0x2763, 0x27BE, 0x281A, 0x2876, 0x28D2, 0x292E,
    0x298B, 0x29E7, 0x2A44, 0x2AA1, 0x2AFF, 0x2B5C, 0x2BBA, 0x2C18,
    0x2C76, 0x2CD4, 0x2D33, 0x2D91, 0x2DF0, 0x2E4F, 0x2EAE, 0x2F0D,
    0x2F6C, 0x2FCC, 0x302B, 0x308B, 0x30EA, 0x314A, 0x31AA, 0x3209,
    0x3269, 0x32C9, 0x3329, 0x3389, 0x33E9, 0x3449, 0x34A9, 0x3509,
    0x3569, 0x35C9, 0x3629, 0x3689, 0x36E8, 0x3748, 0x37A8, 0x3807,
    0x3867, 0x38C6, 0x3926, 0x3985, 0x39E4, 0x3A43, 0x3AA2, 0x3B00,
    0x3B5F, 0x3BBD, 0x3C1B, 0x3C79, 0x3CD7, 0x3D35, 0x3D92, 0x3DEF,
    0x3E4C, 0x3EA9, 0x3F05, 0x3F62, 0x3FBD, 0x4019, 0x4074, 0x40D0,
    0x412A, 0x4185, 0x41DF, 0x4239, 0x4292, 0x42EB, 0x4344, 0x439C,
    0x43F4, 0x444C, 0x44A3, 0x44FA, 0x4550, 0x45A6, 0x45FC, 0x4651,
    0x46A6, 0x46FA, 0x474E, 0x47A1, 0x47F4, 0x4846, 0x4898, 0x48E9,
    0x493A, 0x498A, 0x49D9, 0x4A29, 0x4A77, 0x4AC5, 0x4B13, 0x4B5F,
    0x4BAC, 0x4BF7, 0x4C42, 0x4C8D, 0x4CD7, 0x4D20, 0x4D68, 0x4DB0,
    0x4DF7, 0x4E3E, 0x4E84, 0x4EC9, 0x4F0E, 0x4F52, 0x4F95, 0x4FD7,
    0x5019, 0x505A, 0x509A, 0x50DA, 0x5118, 0x5156, 0x5194, 0x51D0,
    0x520C, 0x5247, 0x5281, 0x52BA, 0x52F3, 0x532A, 0x5361, 0x5397,
    0x53CC, 0x5401, 0x5434, 0x5467, 0x5499, 0x54CA, 0x54FA, 0x5529,
    0x5558, 0x5585, 0x55B2, 0x55DE, 0x5609, 0x5632, 0x565B, 0x5684,
    0x56AB, 0x56D1, 0x56F6, 0x571B, 0x573E, 0x5761, 0x5782, 0x57A3,
    0x57C3, 0x57E2, 0x57FF, 0x581C, 0x5838, 0x5853, 0x586D, 0x5886,
    0x589E, 0x58B5, 0x58CB, 0x58E0, 0x58F4, 0x5907, 0x5919, 0x592A,
    0x593A, 0x5949, 0x5958, 0x5965, 0x5971, 0x597C, 0x5986, 0x598F,
    0x5997, 0x599E, 0x59A4, 0x59A9, 0x59AD, 0x59B0, 0x59B2, 0x59B3,
};

/* the interpolated sample at stream position `idx`, phase `ii` — the
 * taps reach 3 samples back (spu.cpp:1324-1327):
 *   - a voice that has NOT wrapped (first pass): idx-3 < 0 reads ZERO
 *     (the key-on zero history, spu.cpp:972-984), idx-3 < loopStart on
 *     the first pass reads the pre-loop data directly;
 *   - a WRAPPED sustain loop: idx-3 < loopStart reads the loop TAIL —
 *     the SPU ring carries the loop_end block's last samples across
 *     the wrap (DecodeBlock's history shift, spu.cpp:1225-1228), i.e.
 *     tap t maps to t + (loopEnd - loopStart) inside the loop.        */
static int sh1_spu_gauss_sample(const short *pcm, int frames,
                                int loopStart, int loopEnd, int looping,
                                int wrapped, int idx, unsigned ii) {
    int s[4];
    for (int k = 0; k < 4; k++) {
        int t = idx - 3 + k;
        if (t < 0) { s[k] = 0; continue; }
        if (looping && wrapped && t < loopStart) {
            t += loopEnd - loopStart;
            if (t >= frames) t = frames - 1;   /* malformed-loop paranoia */
        }
        s[k] = pcm[t];
    }
    long long o = (long long)sh1_spu_gauss[0x0FF - ii] * s[0]
                + (long long)sh1_spu_gauss[0x1FF - ii] * s[1]
                + (long long)sh1_spu_gauss[0x100 + ii] * s[2]
                + (long long)sh1_spu_gauss[0x000 + ii] * s[3];
    return (int)(o >> 15);
}

/* the per-frame position walk — the SPU pitch counter law
 * (spu.cpp:1400-1410 + spu.h:165-166): counter.bits += min(pitch,
 * 0x3FFF) per output frame (the pitch is stored pre-capped at parse);
 * the absolute sample position = counter>>12 (the 12-bit fraction);
 * the interpolation index = counter bits 4..11 (the fractional phase
 * quantized to 1/256 — the hardware stair-steppy phase). The sustain
 * loop wraps as the ADDRESS jump (spu.cpp:1421-1428): a position at or
 * past loopEnd maps to loopStart + (pos-loopEnd) mod loopLen — the
 * counter keeps counting (the hardware never rewrites the counter at
 * the loop, only the sample address).                                       */
static int sh1_spu_walk_pos(unsigned long long ctr, int loopStart,
                             int loopEnd, int looping, int frames,
                             int *wrappedOut) {
    unsigned long long pos = ctr >> 12;
    int wrapped = 0;
    int end = looping ? loopEnd : frames;
    if ((long long)pos >= end) {
        if (looping) {
            unsigned long long len =
                (unsigned long long)(loopEnd - loopStart);
            pos = (unsigned long long)loopStart +
                  ((pos - (unsigned long long)loopEnd) % len);
            wrapped = 1;
        } else {
            return -1;          /* the one-shot natural end: the voice dies */
        }
    }
    *wrappedOut = wrapped;
    return (int)pos;
}

/* ------------------------------------------------------------------ */
/* the mixer: nOut frames at g_audioRate, S16 mono                    */
/* ------------------------------------------------------------------ */
/* W110: the accumulator — the SPU sums every voice into a wide bus and
 * the DAC saturates (swanstation spu.cpp:1669-1684: int32_t left_sum
 * += SampleVoice(voice) for all 24 voices; :1726 the output sample is
 * ApplyVolume(Clamp16(left_sum), main_volume) — the SUM IS CLAMPED
 * (spu.h:307: -0x8000..0x7FFF) BEFORE the main volume). The old
 * (short)(out[f] + (short)(s*gain)) WRAPPED mod 2^16: any over-FS sum
 * (measured: ER04FE's 2-voice bed, true peak 1.186x FS — 1.36% of
 * frames) came out sign-INVERTED (the "distorted" owner report); the
 * SPU's own law saturates instead. The chunk contract: every caller
 * mixes at most 2048 frames (the SDL tick's cap, the waveOut WO_FRAMES,
 * the dump's 1024) — a static accumulator, no allocation to fail.   */
#define SH1_AUDIO_MIX_CHUNK 2048
static int g_mixAcc[SH1_AUDIO_MIX_CHUNK];

static void mix_frame_at(short *out, int nOut) {
    if (nOut < 0) nOut = 0;
    memset(out, 0, (size_t)nOut * sizeof(short));  /* the whole request */
    if (nOut > SH1_AUDIO_MIX_CHUNK)
        nOut = SH1_AUDIO_MIX_CHUNK;   /* the defensive chunk cap (the
                                       * tail above stays silent, never
                                       * stale) */
    if (!g_muted) {
        int *acc = g_mixAcc;
        memset(acc, 0, (size_t)nOut * sizeof(int));
        /* W236: the convolver input accumulator — cleared with the dry
         * bus every chunk (the reverb_on bitfield's own voice sum) */
        memset(g_revAcc, 0, (size_t)nOut * sizeof(int));
        /* W117: the MAP-EVENT machine clock — the state-machine playback
         * port's own cadence (the engine's machine steps at the frame
         * rate; the audio cadence is the PoC's single clock).  The rows
         * fire at their case times BEFORE this chunk's walk, so the new
         * voice contributes from this chunk (the same order the DMS
         * timeline rows fire: the tick precedes the mix). */
        if (g_meArmed) {
            g_meT += (double)nOut / (double)g_audioRate;
            for (int i = 0; i < g_meXaCount; i++) {
                Sh1MeXaRow *r = &g_meXa[i];
                if (r->fired || r->voiceIdx < 0
                    || r->voiceIdx >= g_voiceCount)
                    continue;
                if (g_meT >= r->at) {
                    Sh1AudioVoice *v = &g_voices[r->voiceIdx];
                    v->counter = 0;   /* the SPU key-on reset */
                    v->playing = 1;
                    r->fired = 1;
                    g_active = 1;
                    LOG_DBG("[audio] map-event XA sfxId %d fires at t=%.2f "
                           "(machine %s; %.2f s line, gain %.3f)\n",
                           r->sfxId, r->at, g_meName,
                           (double)v->frames / (double)v->rate,
                           (double)v->gain);
                }
            }
        }
        int bedLive = 0;
        if (g_active) for (int i = 0; i < g_voiceCount; i++) {
            Sh1AudioVoice *v = &g_voices[i];
            if (!v->playing || !v->pcm) continue;
            bedLive++;
            /* W111: the CD-XA SERIAL INPUT — swanstation's own mix law
             * (spu.cpp:1699-1707): the CD audio frame sums STRAIGHT into
             * the mix accumulator (ApplyVolume(cd_audio, cd_volume) — no
             * interpolation, no pitch counter, no ADSR envelope: the
             * serial input is not an SPU voice). The old path routed the
             * XA payload through sh1_spu_gauss_sample with pitch 0x1000
             * under a "0x1000 = the identity" premise that is FALSE (the
             * Gaussian kernel at ii=0 is a fixed FIR with DC gain
             * 0.826 — every voiceline played ~17% quiet + low-passed).
             * The serial flag rides ONLY the 44100 wav44 payload (the
             * exact CD-ROM output-stage stream); a 37800 native payload
             * has no serial stream and keeps the Gaussian resample as
             * the documented fallback. */
            if (v->serialXa) {
                unsigned long long ctr = v->counter;
                for (int f = 0; f < nOut; f++) {
                    if (ctr >= (unsigned long long)v->frames) {
                        v->playing = 0;   /* the serial stream's own end */
                        break;
                    }
                    acc[f] += (int)((double)v->pcm[ctr] * (double)v->gain);
                    /* W236: NO reverb contribution on this path — the
                     * CD-audio serial reverb input is OFF at boot
                     * (Sd_SetReverbEnable(0), sd_call.c:335; swanstation
                     * adds CD audio to reverb_in only under
                     * SPUCNT.cd_audio_reverb, spu.c:1185-1187) */
                    ctr++;
                }
                v->counter = ctr;
                continue;
            }
            unsigned long long ctr = v->counter;
            const unsigned pitch = v->pitch;
            for (int f = 0; f < nOut; f++) {
                int wrapped = 0;
                int idx = sh1_spu_walk_pos(ctr, v->loopStart, v->loopEnd,
                                          v->looping, v->frames, &wrapped);
                if (idx < 0) {
                    /* the one-shot natural end — the hardware's own stop
                     * is the loop_end block without loop_repeat
                     * (spu.cpp:1421-1428: the address jumps +
                     * ForceOff, :999-1006): the envelope goes Off     */
                    sh1_adsr_force_off(&v->adsr);
                    v->playing = 0;
                    break;
                }
                unsigned ii = (unsigned)((ctr >> 4) & 0xFF);
                int smp = sh1_spu_gauss_sample(v->pcm, v->frames,
                                                v->loopStart, v->loopEnd,
                                                v->looping, wrapped, idx,
                                                ii);
                /* W111: the envelope product — SampleVoice's own order
                 * (swanstation spu.cpp:1377-1391): the frame's sample is
                 * ApplyVolume(sample, adsr_volume) — the truncating
                 * (sample*level)>>15 of spu.h:309 — BEFORE the voice
                 * gain (the engine's per-channel volume domain). A voice
                 * with no pair skips the product entirely — the exact
                 * W110 mix.                                              */
                if (v->adsr.on)
                    smp = (smp * v->adsr.level) >> 15;
                {   /* W236: the frame contribution — the dry bus AND,
                     * when the voice's bit is set in the reverb_on
                     * register (spu.c:1765-1766: VagAtr.mode & (1<<2) ->
                     * SpuSetReverbVoice, smf_snd.c:1520-1527), the
                     * convolver input accumulator */
                    int contrib = (int)((double)smp * (double)v->gain);
                    acc[f] += contrib;
                    if (v->reverbOn) g_revAcc[f] += contrib;
                }
                /* TickADSR AFTER the frame's sample (spu.cpp:1395-1396:
                 * the level ticks once per output frame; frame f sounds
                 * the level left by frame f-1's tick)                     */
                if (v->adsr.on && v->adsr.phase != SH1_ADSR_OFF)
                    sh1_adsr_frame(&v->adsr);
                /* the envelope's own end: Release reached zero -> Off
                 * (GetNextADSRPhase, spu.cpp:1025-1030) — the voice is
                 * Off; from the next frame it contributes nothing      */
                if (v->adsr.on && v->adsr.phase == SH1_ADSR_OFF) {
                    v->playing = 0;
                    break;
                }
                ctr += pitch;
            }
            v->counter = ctr;
        }
        /* W111: the release-tail death bookkeeping — a bed whose every
         * voice ended (the release envelopes reached zero) is no longer
         * active; the status line and the dump gate read the true state
         * (the cutscene timeline may re-fire rows independent of the
         * bed flag — the armed program keeps its own state).           */
        if (g_active && !bedLive && !g_csArmed && !g_meArmed)
            g_active = 0;
        /* W99-G: the KDT BGM rides the SAME frames (additive; its own
         * gate — a room with no bed still plays its BGM song)         */
        sh1_bgm_mix(acc, nOut);
        /* W105: the bisection beep (only while armed) */
        if (g_beepLeft > 0.0) {
            double step = 6.283185307179586 * 440.0 / (double)g_audioRate;
            double left = g_beepLeft;
            for (int f = 0; f < nOut && left > 0.0; f++, left -= 1.0 /
                 (double)g_audioRate) {
                double s = 0.25 * 32767.0 * sin(g_beepPhase);
                g_beepPhase += step;
                if (g_beepPhase >= 6.283185307179586)
                    g_beepPhase -= 6.283185307179586;
                acc[f] += (int)s;
            }
            g_beepLeft -= (double)nOut / (double)g_audioRate;
            if (g_beepLeft <= 0.0) {
                g_beepLeft = -1.0;
                g_beepPhase = 0.0;
            }
        }
        /* W236: THE WET TERM — the convolver output ADDED to the dry
         * sum exactly where swanstation's make_frame puts it (spu.c:
         * 1133-1199: the reverb outputs sum with the voice sum BEFORE
         * the Clamp16 + main-volume DAC). The tick is the verbatim
         * process_reverb at the 44.1 kHz frame rate (spu.c:910-951) on
         * the mono bus (left_in = right_in = the CLAMP16'd reverb-on
         * sum, the plain L+R downmix added — the ONE documented port
         * interpretation, src/sh1_reverb.h's header). Never-armed rooms
         * (no audio parse) skip everything; armed + depth 0 adds
         * exactly (out * 0) >> 15 = 0 — the OFF-path BYTE-IDENTITY is
         * the law itself (SdUtSetReverbDepth, smf_snd.c:1129-1138). */
        if (g_revArmed)
            for (int f = 0; f < nOut; f++)
                acc[f] += sh1_reverb_tick_mono(&g_rev, g_revAcc[f]);
        /* W110: the DAC saturation — sum-then-Clamp16 (spu.cpp:1726,
         * Clamp16 spu.h:307). The master volume applies AFTER the clamp
         * (the SPU's own order: ApplyVolume(Clamp16(sum), main_vol)). */
        for (int f = 0; f < nOut; f++) {
            int s = acc[f];
            out[f] = (short)(s > 0x7FFF ? 0x7FFF :
                             (s < -0x8000 ? -0x8000 : s));
        }
    }
    /* W107: the HOST volume bus — the frame's final gain (the Lively
     * cmd_volume / the wallpaper AudioTrack path). Applied AFTER the sum
     * so the mute law (g_muted skips the walk above) and the volume are
     * orthogonal; unity skips the pass entirely (the common case).     */
    if (g_masterVol != 1.0) {
        if (g_masterVol <= 0.0) {
            memset(out, 0, (size_t)nOut * sizeof(short));
        } else {
            for (int f = 0; f < nOut; f++) {
                int v = (int)((double)out[f] * g_masterVol);
                out[f] = (short)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* the dynamic SDL2 audio device (the run_window_sdl contract)         */
/* ------------------------------------------------------------------ */
typedef int (*sdl_init_t2)(unsigned int);
typedef unsigned int (*sdl_opendev_t)(const char *, int, const void *,
                                      void *, int);
typedef int (*sdl_queue_t)(unsigned int, const void *, unsigned int);
typedef unsigned int (*sdl_qsize_t)(unsigned int);
typedef void (*sdl_pause_t)(unsigned int, int);
typedef void (*sdl_closedev_t)(unsigned int);

static sdl_opendev_t p_OpenAudioDevice;
static sdl_queue_t p_QueueAudio;
static sdl_qsize_t p_GetQueuedAudioSize;
static sdl_pause_t p_PauseAudioDevice;
static sdl_closedev_t p_CloseAudioDevice;

/* ------------------------------------------------------------------ */
/* W104-A: the Windows-native winmm waveOut fallback                    */
/* winmm.dll ships WITH Windows (unlike SDL2.dll) — loaded dynamically */
/* like the SDL2 path: no import lib, no bundled DLL, no new Makefile  */
/* link flags. The queue law mirrors the SDL top-up: a fixed ring of  */
/* WO_NBUF buffers of WO_FRAMES frames; each tick reclaims WHDR_DONE   */
/* headers and keeps up to WO_NBUF-2 prepared+queued (~278 ms at      */
/* 44.1 kHz). CALLBACK_NULL polling — no callbacks, no threads.        */
/* ------------------------------------------------------------------ */
#if defined(_WIN32)
/* W112-H: 16 (was 8) — the in-flight cushion (WO_NBUF-2 headers)
 * rises 278 ms -> ~650 ms: a single mid-cutscene stall (the synchronous
 * map-ANM/chara GLB load class) no longer runs the device dry into a
 * pop; the ring stays a static array (16 x 4 KB = 64 KB, BSS). */
#define WO_NBUF 16
#define WO_FRAMES 2048
static void *g_mmsys = NULL;         /* winmm.dll module handle            */
static void *g_waveout = NULL;      /* the HWAVEOUT                       */
/* MMRESULT (u32) prototypes; DWORD_PTR callback args as void* (same  */
/* register width on both Windows ABIs)                                */
static unsigned int (*p_woOpen)(void **, unsigned int, const void *,
                                void *, void *, unsigned int);
static unsigned int (*p_woPrepare)(void *, void *, unsigned int);
static unsigned int (*p_woUnprepare)(void *, void *, unsigned int);
static unsigned int (*p_woWrite)(void *, void *, unsigned int);
static unsigned int (*p_woReset)(void *);
static unsigned int (*p_woClose)(void *);
static WAVEHDR g_woHdr[WO_NBUF];
static short g_woBuf[WO_NBUF][WO_FRAMES];
static WAVEFORMATEX g_woFx;

static int wo_open(void) {
    if (!g_mmsys) {
        g_mmsys = SYS_DLOPEN("winmm.dll");
        if (!g_mmsys) return 0;
        p_woOpen = (void *)SYS_DLSYM(g_mmsys, "waveOutOpen");
        p_woPrepare = (void *)SYS_DLSYM(g_mmsys, "waveOutPrepareHeader");
        p_woUnprepare = (void *)SYS_DLSYM(g_mmsys, "waveOutUnprepareHeader");
        p_woWrite = (void *)SYS_DLSYM(g_mmsys, "waveOutWrite");
        p_woReset = (void *)SYS_DLSYM(g_mmsys, "waveOutReset");
        p_woClose = (void *)SYS_DLSYM(g_mmsys, "waveOutClose");
        if (!p_woOpen || !p_woPrepare || !p_woUnprepare || !p_woWrite ||
            !p_woReset || !p_woClose)
            return 0;
    }
    memset(&g_woFx, 0, sizeof(g_woFx));
    g_woFx.wFormatTag = 1;                       /* WAVE_FORMAT_PCM      */
    g_woFx.nChannels = 1;                       /* mono (the mixer law) */
    g_woFx.nSamplesPerSec = (unsigned int)g_audioRate;
    g_woFx.wBitsPerSample = 16;
    g_woFx.nBlockAlign = 2;
    g_woFx.nAvgBytesPerSec = (unsigned int)(g_audioRate * 2);
    g_woFx.cbSize = 0;
    void *h = NULL;
    /* WAVE_MAPPER = (UINT)-1; CALLBACK_NULL = 0 (the polling contract) */
    if (p_woOpen(&h, 0xFFFFFFFFu, &g_woFx, 0, 0, 0) != 0) return 0;
    g_waveout = h;
    memset(g_woHdr, 0, sizeof(g_woHdr));
    for (int i = 0; i < WO_NBUF; i++) {
        g_woHdr[i].lpData = (char *)g_woBuf[i];
        g_woHdr[i].dwBufferLength = (unsigned long)(WO_FRAMES * 2);
    }
    return 1;
}

/* the waveOut top-up (the winmm mirror of the SDL 150 ms queue law)   */
static void wo_tick(void) {
    if (!g_waveout || !p_woPrepare || !p_woWrite || !p_woUnprepare)
        return;
    /* 1. reclaim finished headers (WHDR_DONE = 0x1) */
    for (int i = 0; i < WO_NBUF; i++) {
        if (g_woHdr[i].dwFlags & 0x1u) {
            if (g_woHdr[i].dwFlags & 0x2u)      /* WHDR_PREPARED       */
                p_woUnprepare(g_waveout, &g_woHdr[i], sizeof(WAVEHDR));
            g_woHdr[i].dwFlags = 0;
            g_woHdr[i].dwBufferLength = (unsigned long)(WO_FRAMES * 2);
        }
    }
    /* 2. count in-flight (prepared+queued) headers */
    int inflight = 0;
    for (int i = 0; i < WO_NBUF; i++)
        if (g_woHdr[i].dwFlags & 0x2u) inflight++;
    /* 3. fill + queue any free header while below the cap */
    for (int i = 0; i < WO_NBUF && inflight < WO_NBUF - 2; i++) {
        WAVEHDR *h = &g_woHdr[i];
        if (h->dwFlags & 0x2u) continue;        /* still queued         */
        mix_frame_at(g_woBuf[i], WO_FRAMES);
        h->dwFlags = 0;
        h->dwLoops = 0;
        h->dwBytesRecorded = 0;
        if (p_woPrepare(g_waveout, h, sizeof(WAVEHDR)) != 0) continue;
        if (p_woWrite(g_waveout, h, sizeof(WAVEHDR)) != 0) {
            p_woUnprepare(g_waveout, h, sizeof(WAVEHDR));
            h->dwFlags = 0;
            continue;
        }
        inflight++;
    }
}

static void wo_close(void) {
    if (!g_waveout) return;
    if (p_woReset) p_woReset(g_waveout);   /* return all buffers done   */
    if (p_woUnprepare)
        for (int i = 0; i < WO_NBUF; i++)
            if (g_woHdr[i].dwFlags & 0x2u)
                p_woUnprepare(g_waveout, &g_woHdr[i], sizeof(WAVEHDR));
    if (p_woClose) p_woClose(g_waveout);
    g_waveout = NULL;
    memset(g_woHdr, 0, sizeof(g_woHdr));
}
#endif /* _WIN32 */

static int sdl_device_open(int rate) {
    if (!g_sdlso) {
        const char *libs[] = { "libSDL2-2.0.so.0", "libSDL2.so",
                              "SDL2.dll", NULL };
        for (int i = 0; libs[i] && !g_sdlso; i++)
            g_sdlso = SYS_DLOPEN(libs[i]);
        if (!g_sdlso) return 0;
    }
    sdl_init_t2 init = (sdl_init_t2)SYS_DLSYM(g_sdlso, "SDL_Init");
    p_OpenAudioDevice = (sdl_opendev_t)SYS_DLSYM(g_sdlso, "SDL_OpenAudioDevice");
    p_QueueAudio = (sdl_queue_t)SYS_DLSYM(g_sdlso, "SDL_QueueAudio");
    p_GetQueuedAudioSize = (sdl_qsize_t)SYS_DLSYM(g_sdlso, "SDL_GetQueuedAudioSize");
    p_PauseAudioDevice = (sdl_pause_t)SYS_DLSYM(g_sdlso, "SDL_PauseAudioDevice");
    p_CloseAudioDevice = (sdl_closedev_t)SYS_DLSYM(g_sdlso, "SDL_CloseAudioDevice");
    if (!p_OpenAudioDevice || !p_QueueAudio || !p_GetQueuedAudioSize ||
        !p_PauseAudioDevice || !p_CloseAudioDevice)
        return 0;
    if (init) init(0x10u /*SDL_INIT_AUDIO*/);
    g_audioRate = rate > 0 ? rate : 44100;
    /* the SDL_AudioSpec layout (SDL2 ABI, 48-56 bytes depending on the
     * platform: we build it byte-exactly for the 3 common ABIs)        */
#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64)
    struct { int freq; unsigned short fmt; unsigned char ch, silence;
             unsigned short samples; unsigned short pad;
             unsigned int size; void *cb; void *arg; } want, have;
    memset(&want, 0, sizeof(want));
    want.freq = g_audioRate; want.fmt = 0x8010u /*AUDIO_S16LSB*/;
    want.ch = 1; want.samples = 2048;
    g_audiodev = p_OpenAudioDevice(NULL, 0, &want, &have, 0);
#else
    /* the 32-bit ABI (SDL_AudioSpec without padding) */
    struct { int freq; unsigned short fmt; unsigned char ch, silence;
             unsigned short samples; unsigned int size; void *cb;
             void *arg; } want, have;
    memset(&want, 0, sizeof(want));
    want.freq = g_audioRate; want.fmt = 0x8010u;
    want.ch = 1; want.samples = 2048;
    g_audiodev = p_OpenAudioDevice(NULL, 0, &want, &have, 0);
#endif
    if (!g_audiodev) return 0;
    p_PauseAudioDevice(g_audiodev, 0);
    return 1;
}

/* ------------------------------------------------------------------ */
/* the public device open: SDL2 preferred, the Windows-native winmm    */
/* waveOut as the fallback (W104-A — the "no audio on Windows" root  */
/* cause was the absent SDL2.dll; waveOut needs nothing shipped).      */
/* W105: a failure is LOUD (stderr + the status line's backend field) */
/* — the W104 audit found the silent return 0 unverifiable by the    */
/* user (stdout may be redirected; stderr survives).                 */
/* ------------------------------------------------------------------ */
int sh1_audio_device_open(int rate) {
    if (g_audiodev) return 1;
#if defined(_WIN32)
    if (g_waveout) return 1;
#endif
    if (g_disabled) {
        LOG_WARN("audio: disabled (FOGPOC_AUDIO=0) — no device "
                "will open\n");
        return 0;
    }
    g_audioRate = rate > 0 ? rate : 44100;
    if (sdl_device_open(rate)) { g_backend = "sdl2"; return 1; }
#if defined(_WIN32)
    if (wo_open()) { g_backend = "waveOut"; return 1; }
#endif
    LOG_WARN("audio: no device (SDL2 and waveOut both failed) — "
            "silent session\n");
    return 0;
}

/* per-tick top-up: keep ~150 ms queued (jitter-tolerant, the queue
 * path needs no callback). The winmm path mirrors the law.           */
void sh1_audio_tick(void) {
    if (g_audiodev && p_GetQueuedAudioSize && p_QueueAudio) {
        /* W112-H (the starvation cliff): the old form queued at most ONE
         * 2048-frame (46.4 ms) chunk per render frame — a hard
         * production ceiling of 44100/2048 = 21.5 fps. Any sustained
         * frame period above that (a slow box's software render + GDI
         * present) drained the 150 ms queue to zero: 46 ms of voice,
         * a gap, 46 ms… — the chopped/garbled "heavily distorted
         * voices" the owner reported. The loop form refills the whole
         * deficit in 2048-frame chunks (the mix_frame_at chunk cap —
         * the W110 accumulator contract), so the production keeps up at
         * ANY frame rate; the queue law (the 150 ms jitter cushion, the
         * W104 comment) is unchanged. */
        unsigned have = p_GetQueuedAudioSize(g_audiodev);
        unsigned wantBytes = (unsigned)(g_audioRate * 2 * 0.15);
        while (have + 4096 < wantBytes) {
            short buf[2048];
            int n = (int)((wantBytes - have) / 2);
            if (n > 2048) n = 2048;
            mix_frame_at(buf, n);
            p_QueueAudio(g_audiodev, buf, (unsigned)(n * 2));
            have = p_GetQueuedAudioSize(g_audiodev);
        }
        return;
    }
#if defined(_WIN32)
    wo_tick();
#endif
}

void sh1_audio_device_close(void) {
    if (g_audiodev && p_CloseAudioDevice) p_CloseAudioDevice(g_audiodev);
    g_audiodev = 0;
#if defined(_WIN32)
    wo_close();
#endif
    g_backend = "none";
}

/* ------------------------------------------------------------------ */
/* the deterministic proof render: --audio-dump out.wav [seconds]      */
/* Mixes the CURRENT boot bed (the same mixer the device path uses)    */
/* to a RIFF file — the headless audit hook (identical bytes on every */
/* platform; the md5 gate material).                                   */
/* ------------------------------------------------------------------ */
/* W110: the DUMP TIMELINE HOOK — a --cutscene boot's audio program is  */
/* TIMELINE-DRIVEN (the driver's Sd_SfxPlay/SD_Call sites ride the     */
/* DMS timer, not the wall clock), so the dump walks the cutscene's own */
/* clock: the host sets a per-chunk tick callback (sh1_main drives    */
/* the Sh1DmsPlayer + sh1_audio_cutscene_tick through it at the device */
/* cadence — the same law the live playback's playback_step runs).    */
static void (*g_dumpTick)(double dtAudio, void *ctx);
static void *g_dumpTickCtx;
void sh1_audio_dump_tick_set(void (*fn)(double, void *), void *ctx) {
    g_dumpTick = fn;
    g_dumpTickCtx = ctx;
}

int sh1_audio_dump(const char *path, float seconds) {
    /* W183-F5 (front 5 of the W182 sweep): THE AUDIO-LESS ROOM'S WALK.
     * The old `if (g_disabled) return 0;` killed the dump BEFORE the
     * loop — a --audio-none-staged room GLB (or FOGPOC_AUDIO=0) sets
     * g_disabled at the parse (sh1_audio.c:2768/:2770), the dump
     * returned 0 without ever invoking the REGISTERED dump tick, and
     * the cutscene driver never walked ONE tick for the whole window
     * (the measured form: AMUSE2B@APUFFFF, 0 FOGPOC_STEPTRACE rows,
     * no END — the dump's "nothing to dump" line the whole surface).
     * THE ENGINE LAW (the W103-A law's own form, extended to the
     * disabled class): the game loop is UNCONDITIONAL — the driver
     * dispatch (game_sys_states.c:805-813, g_MapOverlayHdr.
     * mapEventFuncs[g_MapEventParam]()) never consults the audio
     * presence, and every Sd_SfxPlay/SD_Call site inside the driver
     * bodies degrades to its no-audio no-op (the PS1 SPU always
     * answers; the port's g_disabled is the silent-session form of the
     * same contract). A REGISTERED tick (only the --audio-dump cutscene
     * path sets one — sh1_main.c's dump_cs_tick keys on g_cutPlayer.
     * dms.buf, NOT the audio arm) must run the loop: the audio-less
     * path = no sounds (the WAV renders silence — no bed, no BGM, no
     * XA under the disabled parse), the WALK complete. The walk-less
     * form (no tick registered, nothing armed) keeps the old return:
     * there is genuinely nothing to dump. */
    if (g_disabled && !g_dumpTick) return 0;
    sh1_audio_bed_start(g_rainNow);
    /* W105: the DEVICE mix renders the bed AND the KDT BGM — most of
     * the corpus (bed rows are event-triggered, not bootPlay) is a
     * BGM-ONLY room, audible in every window backend but undumpable
     * under the old g_active gate (the audit blind spot: DR0000 bed
     * rows=0 voices=0 yet its F.KDT song sounds — dumps rms 475 /
     * sustained max 2027 at 8 s, the 0-s key-on transient peaks 15.3k.
     * THRFF03, the W105 note's own example, is actually DATA-ONLY in
     * the shipped corpus: bed [] AND bgm.events 0 — the room is silent
     * in every player; v50 C-F5). Render when EITHER source lives. */
    /* W110: the CUTSCENE program is timeline-driven — its bed `at` rows
     * and XA voiceline rows fire on the DMS timer; a cutscene boot has
     * something to dump whenever the program is armed */
    /* W117: the MAP-EVENT machine program too — the state-machine rows
     * fire on the machine clock; an armed machine has something to dump
     * even when the room bed is idle (the bed_start above resets
     * g_active; the machine rows carry the program). */
    /* W103-A: the registered DUMP TICK is its own surface — the W123/E1-c
     * law (9e9b96e: "a cutscene WITHOUT an audio program still walks its
     * driver ... the walk never ticked once for the whole dump") keys
     * the tick on the CUTSCENE PLAYER (g_cutPlayer.dms.buf, sh1_main.c's
     * cutsceneTick), but THIS gate still early-returned when the room
     * itself carries no audio (a silent-room corpus: bed [] AND no BGM
     * song AND no SH1X.audio.cutscenes block — the PARK-on-ER03FD E2E
     * class) — the tick was registered yet never invoked, the W122 walk
     * never ticked, its sfxCalls XA sites never fired, and the dump
     * printed "nothing to dump" with the cutscene striding nowhere. The
     * engine's own law: the game loop runs unconditionally — the driver
     * walks whether or not the room sounds; silence renders as silence.
     * A registered tick (only the --audio-dump cutscene path sets one)
     * must run the loop. */
    if (!g_active && !sh1_bgm_playing() && !g_csArmed && !g_meArmed
        && !g_dumpTick)
        return 0;
    int nOut = (int)((double)g_audioRate * (double)seconds);
    if (nOut <= 0) nOut = g_audioRate * 5;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int dataLen = nOut * 2;
    /* the canonical 44-byte PCM WAV header (field-exact):
     * RIFF[4] + riffLen[4] + "WAVE"[4] + "fmt "[4] + 16[4] + fmt[2] +
     * ch[2] + rate[4] + byps[4] + align[2] + bits[2] + "data"[4] +
     * dataLen[4] = 44 bytes, every byte initialized (deterministic).   */
    unsigned char hdr[44];
    unsigned u;
    unsigned short u16;
    memcpy(hdr + 0, "RIFF", 4);
    u = 36u + (unsigned)dataLen;  memcpy(hdr + 4, &u, 4);
    memcpy(hdr + 8, "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    u = 16u;                      memcpy(hdr + 16, &u, 4);
    u16 = 1u;                      memcpy(hdr + 20, &u16, 2);   /* PCM    */
    u16 = 1u;                      memcpy(hdr + 22, &u16, 2);   /* mono   */
    u = (unsigned)g_audioRate;      memcpy(hdr + 24, &u, 4);
    u = (unsigned)(g_audioRate * 2); memcpy(hdr + 28, &u, 4);
    u16 = 2u;                      memcpy(hdr + 32, &u16, 2);   /* align  */
    u16 = 16u;                     memcpy(hdr + 34, &u16, 2);   /* bits   */
    memcpy(hdr + 36, "data", 4);
    u = (unsigned)dataLen;         memcpy(hdr + 40, &u, 4);
    fwrite(hdr, 1, 44, f);
    short chunk[1024];
    int done = 0;
    while (done < nOut) {
        int n = nOut - done > 1024 ? 1024 : nOut - done;
        /* W105: the BGM event clock advances at the DEVICE cadence
         * (the loops' law: sh1_bgm_tick(dt) per frame then the frames
         * mix — the bgm self-check's 60 Hz walk, sh1_bgm.c:743+).
         * W110: the CUTSCENE clock too — the host's hook advances the
         * DMS player + fires the timeline rows (bed `at` + XA) at this
         * same cadence, before the frames mix. */
        if (g_dumpTick)
            g_dumpTick((double)n / (double)g_audioRate, g_dumpTickCtx);
        sh1_bgm_tick((double)n / (double)g_audioRate);
        mix_frame_at(chunk, n);
        fwrite(chunk, sizeof(short), (size_t)n, f);
        done += n;
    }
    fclose(f);
    return done;
}

/* the parse status line (the boot print + the --audio-status CLI)     */
void sh1_audio_status(char *out, int cap) {
    int bed = 0, playable = 0;
    for (int i = 0; i < g_bedCount; i++) {
        bed++;
        if (g_bed[i].bootPlay && (!g_bed[i].weatherDependent || g_rainNow))
            playable += g_bed[i].voiceCount;
    }
    /* W183-AUD1: the per-room ambient program embed's own recognition
     * tail — the counts the parse retained (programs/vags), built into
     * its own buffer FIRST (a format piece cannot ride as a %s argument
     * — the %d inside it would never substitute), then appended AFTER
     * the W16X-A marker so every existing substring gate (", embed
     * SH1X-AMBIENT" included) keeps matching the head it always matched */
    char amb[40];
    if (g_ambProgs || g_ambVags)
        snprintf(amb, sizeof(amb), ", ambient progs=%d vags=%d",
                 g_ambProgs, g_ambVags);
    else
        amb[0] = 0;
    if (g_disabled)
        snprintf(out, (size_t)cap, "audio: disabled");
    else
        snprintf(out, (size_t)cap,
                 "audio: %s bed rows=%d voices=%d playable=%d (vab %s"
                 "%s%s, reverb %d, backend %s, vol %d%%"
                 /* W16X-A: the embed identity — the recognized marker rides
                  * the status tail, after the existing fields so every
                  * substring gate that matches the head (the
                  * ambient_roombed/camtrack "PLAYING bed rows" asserts)
                  * stays intact; the tail names the embed the player is
                  * playing */
                 "%s%s%s)",
                 g_active ? "PLAYING" : "idle",
                 bed, g_voiceCount, playable,
                 g_vabName[0] ? g_vabName : "-",
                 g_vabRaw ? " +" : "",
                 g_vabRaw ? (g_vabFromGlb ? "rawBank(GLB)" : "rawBank(disk)")
                          : "",
                 g_reverbDepth, g_backend,
                 sh1_audio_master_volume_get(),
                 g_audioFormat[0] ? ", embed " : "",
                 g_audioFormat[0] ? g_audioFormat : "",
                 amb);
}
