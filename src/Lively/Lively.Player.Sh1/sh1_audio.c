/* sh1_audio.c — the SH1X.audio ambient bed player (W95)
 *
 * THE CONTRACT (all four players implement the same semantics):
 *   scenes[0].extras.SH1X.audio = {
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
 * law, ipd2gltf.py:3087-3145). The staged DISK file (input/SND/<name>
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
 * interpolation index = counter bits 4..12, spu.h:165-166) — replacing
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
/* ipd2gltf.py:3394) — a voice with no pair keeps the W110 law EXACTLY  */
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
     * Gaussian interpolation index = counter bits 4..12 (spu.h:165).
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
    int voiceIdx[SH1_AUDIO_MAX_VOICES];
    int voiceCount;
} Sh1AudioBedRow;

static Sh1AudioVoice g_voices[SH1_AUDIO_VOICE_POOL];
static int g_voiceCount = 0;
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

/* the _VabBank header law (ipd2gltf.py:3095-3145): the pVAB/pBAV
 * magic, VabHdr ps@0x12 ts@0x14 vs@0x16 mvol@0x18, fsize@0x0C, and
 * the size-table closure sum(size[1..vs])*8 == fsize - (0xA20 +
 * ps*0x200) — the ripper's own validity gate. Takes ownership of raw
 * on success (frees on failure). */
static int vab_bank_parse(unsigned char *raw, int n) {
    if (n < 0x20) { free(raw); return 0; }
    if (memcmp(raw, "pVAB", 4) != 0 && memcmp(raw, "pBAV", 4) != 0) {
        free(raw);
        return 0;
    }
    int fsize = raw[0x0C] | (raw[0x0D] << 8) | (raw[0x0E] << 16) |
                ((int)raw[0x0F] << 24);
    int ps = raw[0x12] | (raw[0x13] << 8);
    int ts = raw[0x14] | (raw[0x15] << 8);
    int vs = raw[0x16] | (raw[0x17] << 8);
    int mvol = raw[0x18];
    int vh = 0xA20 + ps * 0x200;              /* smf_snd.c:558 */
    if (fsize <= 0 || fsize > n || vs < 1 || vs > 255 || ps < 0 ||
        ps > 127 || vh > n) { free(raw); return 0; }
    /* the size table: u16[256] at 0x820 + ps*0x200 (== vh - 0x200);
     * the closure law (smf_snd.c:1428-33 — the ripper's own gate,
     * ipd2gltf.py:3140-3145): sum(size[1..vs])*8 == fsize - vh */
    const unsigned char *sz = raw + 0x820 + ps * 0x200;
    long long body = 0;
    for (int i = 1; i <= vs; i++)
        body += (long long)(sz[i * 2] | (sz[i * 2 + 1] << 8)) * 8;
    if (body != (long long)fsize - vh) { free(raw); return 0; }
    g_vabRaw = raw;
    g_vabRawSize = n;
    g_vabPs = ps; g_vabTs = ts; g_vabVs = vs;
    g_vabMvol = mvol; g_vabFsize = fsize;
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
                fprintf(stderr, "sh1_audio: vab.vabBytes invalid (magic/"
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
        if (g_vabRaw) printf("[audio] vab %s: the bank from the DISK "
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
             * [3]=end (exclusive) — the second u32 quad at +36 */
            v->loopStart = (int)(body[44] | (body[45] << 8) |
                                 (body[46] << 16) | ((unsigned)body[47] << 24));
            v->loopEnd = (int)(body[48] | (body[49] << 8) |
                               (body[50] << 16) | ((unsigned)body[51] << 24));
            v->looping = 1;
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
/* DecodeBlock port (the bgm_adpcm_block twin, sh1_bgm.c:318-352; the   */
/* ripper's own _vadpcm_decode_block, ipd2gltf.py:3053-3084) + the SPU  */
/* loop-point scan (the _VabBank.decode_vag law, ipd2gltf.py:3160-     */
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
    /* the malformed-loop guard (the wav_parse one-shot law, :147-149) */
    if (v->looping && (v->loopStart < 0 || v->loopEnd > frames ||
                       v->loopStart >= v->loopEnd))
        v->looping = 0;
    return 1;
}

/* ==================================================================== */
static int bed_rows_parse(const JValue *bed) {
    int nBed = jcount(bed);
    if (nBed > SH1_AUDIO_MAX_BED) nBed = SH1_AUDIO_MAX_BED;
    for (int i = 0; i < nBed; i++) {
        const JValue *row = jat(bed, i);
        if (!row || row->type != JV_OBJ) continue;
        Sh1AudioBedRow *r = &g_bed[g_bedCount];
        memset(r, 0, sizeof(*r));
        snprintf(r->sfx, sizeof(r->sfx), "%s", jstr(row, "sfx", ""));
        r->sfxId = jint(row, "sfxId", 0);
        r->bootPlay = jintb(row, "bootPlay", 0);
        r->weatherDependent = jintb(row, "weatherDependent", 0);
        const JValue *vs = jarr(row, "voices");
        int nv = jcount(vs);
        int poolWarned = 0;
        for (int k = 0; k < nv && k < SH1_AUDIO_MAX_VOICES; k++) {
            /* W104-F: the TOTAL pool bound (was: no bound — over-read)  */
            if (g_voiceCount >= SH1_AUDIO_VOICE_POOL) {
                if (!poolWarned) {
                    fprintf(stderr, "sh1_audio: voice pool full (%d) - "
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
                /* W122: the volumeMin BASE-VOLUME term the emitted gain
                 * omits.  The engine's caller-side volume is built BEFORE
                 * the key-on: sd_call.c:427-428 targetVol = volumeSe(127,
                 * Q7_CLAMPED(1.0f) — sd_call.c:284/:300) +
                 * g_Vab_InfoTable[].volumeMin (the row's own emitted
                 * field, ipd2gltf.py:3336), minus the reduction; the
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
                 * value (ipd2gltf.py:3394); a legacy/hostile block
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
                 * "adsr": [adsr1, adsr2] (the ipd2gltf.py:3394 emission —
                 * the VagAtr adsr1/adsr2 u16 fields, VH +0x820+i*32+16,
                 * libsnd.h:131-132). The element reads are the array
                 * value-node law (sh1_bgm.c:689-704's el->type == JV_NUM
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
    /* W118: the room's SFX BANK — the GLB's own embedded vabBytes (the
     * GLB-alone law; the whole .VAB the engine loads for this overlay,
     * validated + retained for the SFX path) with the staged disk file
     * as the fallback (never a requirement). */
    vab_payload_load(aud);
    vab_payload_dump();
    const JValue *bed = jarr(aud, "bed");
    /* W99-G: the KDT BGM rides the SAME parse (the w99-bgm-1 block of
     * the same audio dict — the event stream + the VAG payload table);
     * a room with no bed still carries its BGM song) */
    sh1_bgm_parse(aud);
    bed_rows_parse(bed);
    adsr_selfcheck();   /* W111: FOGPOC_ADSRDUMP — the envelope proof   */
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
    g_bedCount = 0;
    g_active = 0;
    g_vabName[0] = 0;
    g_reverbDepth = -1;
    vab_payload_free();   /* W118: the retained SFX bank dies with the bed */
    g_meArmed = 0;          /* W117: the machine dies with the pool */
    g_meXaCount = 0;
    sh1_bgm_free();     /* W99-G: the BGM block frees with the bed */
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
            started++;
        }
    }
    g_active = started > 0;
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

static void cs_pool_reset(void) {
    for (int i = 0; i < g_voiceCount; i++) {
        free(g_voices[i].pcm);
        g_voices[i].pcm = NULL;
        g_voices[i].playing = 0;
    }
    g_voiceCount = 0;
    g_bedCount = 0;
    g_active = 0;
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
/*   cdlFilter.file = field_8_24 / chan = field_4_24 (sd_call.c:919-     */
/*   922); the XA-ADPCM decode (SwanStation cd_xa.cpp:10-106, ported     */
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
        fprintf(stderr, "sh1_audio: XA registry full (%d) — line %d "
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
        fprintf(stderr, "sh1_audio: XA sfxId %d: raw payload undecodable"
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
        fprintf(stderr, "sh1_audio: XA registry full (%d) — line %d "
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
        fprintf(stderr, "sh1_audio: XA sfxId %d: WAV payload unparseable\n",
                sfxId);
        return 0;
    }
    Sh1AudioXaVoice *x = &g_xa[g_xaCount++];
    x->sfxId = sfxId;
    x->pcm = pcm;
    x->frames = frames;
    x->rate = rate;
    x->speaker[0] = 0;
    return 1;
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
/* ==================================================================== */
static int s_xaCorpusScanned = 0;

static void cs_xa_corpus_register(const char *path) {
    Glb g;
    if (!glb_open(&g, path)) return;
    const JValue *scenes = jarr(g.json, "scenes");
    const JValue *sceneDef = jat(scenes, jint(g.json, "scene", 0));
    const JValue *chInfo = jget(jget(sceneDef, "extras"), "chara");
    const JValue *voices = jarr(chInfo, "voices");
    int n = jcount(voices);
    for (int i = 0; i < n; i++) {
        const JValue *v = jat(voices, i);
        if (!v || v->type != JV_OBJ) continue;
        const JValue *p = jget(v, "payload");
        if (!p || p->type != JV_OBJ) continue;    /* the data-only line */
        const char *b64 = jstr(p, "wav44", NULL);
        if (!b64) b64 = jstr(p, "wav", NULL);
        /* W124-B4: the raw-xa-only form — the b4-corpus rows carry the
         * byte-exact XA sound-group payload (the PS1-faithful form; the
         * C-side SwanStation decode registers it exactly like the wav44
         * rows). */
        const char *xab64 = NULL;
        if (!b64 || !b64[0]) {
            xab64 = jstr(p, "xaBytes", NULL);
            if (!xab64 || !xab64[0]) continue;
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
        if (ok)
            printf("[audio] chara voiceline registered from %s: sfxId %d "
                   "(%s, %s, %.1f s) [the corpus scan — the driver stages "
                   "the speaker hard-coded; the DMS roster does not carry "
                   "it]%s\n", path, sfxId, jstr(v, "sfxEnum", "?"),
                   jstr(v, "speaker", "?"), jnum(v, "durationSec", 0.0),
                   xab64 ? " [the raw-xa form]" : "");
    }
    glb_close(&g);
}

static void cs_xa_corpus_scan(void) {
    sh1_perf_enter(SH1_PERF_CORPUS_SCAN);   /* W128-F: the chara-GLB sweep */
    if (s_xaCorpusScanned) { sh1_perf_exit(); return; }
    s_xaCorpusScanned = 1;
    /* the staged chara corpus dir (the same first search dir the
     * --cutscene auto-actor probes, sh1_main.c:4940).
     * W115: + the BOOTED GLB's own dir (sh1_main_glb_dir()) — the
     * auto-actor's own third dir (sh1_main.c:4972's dirs[] law).  On the
     * ANDROID twin the chara GLBs sit BESIDE the booted room GLB (the
     * flat assets staging; the JNI passes --input <filesDir>/sh1 but
     * never chdir's, so a CWD-relative "glbs_chara" can never resolve
     * on-device) — without this dir the speaker corpus scan finds
     * nothing on-device and EVERY voiceline sits data-only (the
     * "most voicelines missing" family).  Desktop boots: the booted
     * GLB's dir is the repo/zip root — the same place glbs_chara
     * already lives, a harmless duplicate probe. */
    const char *dirs[3];
    int nd = 0;
    dirs[nd++] = "glbs_chara";
    {
        const char *boot = sh1_main_glb_dir();
        if (boot) dirs[nd++] = boot;
    }
    for (int d = 0; d < nd; d++) {
#ifndef _WIN32
        DIR *dp = opendir(dirs[d]);
        if (!dp) continue;
        struct dirent *e;
        while ((e = readdir(dp)) != NULL) {
            size_t nl = strlen(e->d_name);
            if (nl < 5 || strcmp(e->d_name + nl - 4, ".glb")) continue;
            char cand[600];
            snprintf(cand, sizeof(cand), "%s/%s", dirs[d], e->d_name);
            cs_xa_corpus_register(cand);
        }
        closedir(dp);
#else
        char pat[600];
        snprintf(pat, sizeof(pat), "%s/*.glb", dirs[d]);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            char cand[600];
            snprintf(cand, sizeof(cand), "%s/%s", dirs[d], fd.cFileName);
            cs_xa_corpus_register(cand);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
#endif
    }
    sh1_perf_exit();   /* W128-F: CORPUS_SCAN */
}

/* ==================================================================== */
/* W117-A: the shared XA pool binding — one law, two callers (the        */
/* cutscene events rows + the map-event state-machine rows below).        */
/* The engine's own XA volume law — the FULL chain, BOTH Q7 multi-       */
/* plications (Sd_XaAudioPlayTaskAdd's XaLoadState_Initialize step,      */
/* sd_call.c:867-898): the switch runs on xaAudioIdxCheck = sfx &        */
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
static int xa_pool_bind(int sfxId) {
    int x = -1;
    for (int k = 0; k < g_xaCount; k++)
        if (g_xa[k].sfxId == sfxId) { x = k; break; }
    if (x < 0) return -1;
    if (g_voiceCount >= SH1_AUDIO_VOICE_POOL) {
        fprintf(stderr, "sh1_audio: voice pool full — XA row sfxId %d "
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
        int xaIdx = sfxId & 0xFFF;   /* sd_call.c:830 */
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
        /* W117 (audit P2 #5): the SECOND Q7 multiplication — Sd_XaVolume-
         * Set(vol,vol) (sd_call.c:900-901) -> SdSetSerialVol(0, Q7_MULT(vol,
         * globalVolumeXa), ...) (:1170-1172) with the boot default global-
         * VolumeXa = 127 (sd_call.c:317): default 84->83, the 53-family
         * 83->82, 723/725 50->49, 724 40->39 — the serial-input volume
         * the SPU actually applies (SdSetSerialVol's voll<<8 -> swan-
         * station ApplyVolume (cd*vol)>>15, spu.h:309 = Q7/128).  The old
         * form stopped at the first multiplication: every line ran 1-2
         * LSB hot (the W117 audit's P2). */
        int volSerial = (volXa * 127) >> 7;   /* Q7_MULT(volXa, 127)      */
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
    cs_xa_corpus_scan();     /* the speaker payloads (idempotent)          */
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
        printf("[audio] map-event XA sfxId %d registered to fire at t=%.2f "
               "(machine %s, %s)%s\n", r->sfxId, r->at, s->machine, s->cite,
               r->voiceIdx < 0 ? " — no payload staged, data-only" : "");
    }
    snprintf(g_meName, sizeof g_meName, "%s", s->machine);
    g_meArmed = 1;
    g_active = 1;    /* the dump gate + the mix walk see the machine      */
    printf("[audio] map-event machine %s armed (%s): %s%s\n",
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
            printf("[audio] map-event machine %s: the WORLD-OBJECT law — "
                   "the room GLB's mapData carries no world-object table "
                   "(the ripper-side gap); the firing condition needs the "
                   "runtime world-cell/player-position law.  Payload "
                   "registered (the corpus scan); the fire needs the "
                   "world-object port. [%s]\n", s->machine, s->cite);
            return;
        }
        const JValue *mapData = sh1_mapdata_node(json);
        if (!forced && !mapevent_row_exists(mapData, s->machine)) {
            printf("[audio] map-event machine %s: the booted map's "
                   "mapEvents carries no %s row — the machine belongs to "
                   "%s (the arm refused; use the trailing-'!' force only "
                   "for the headless proof gate)\n",
                   s->machine, s->machine, s->overlay);
            return;
        }
        mapevent_arm(s, forced, mapData);
        return;
    }
    fprintf(stderr, "[audio] FOGPOC_MAPEVENT: unknown machine '%s' (the "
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
     * ripper's data-only row contract) */
    for (int i = 0; i < g_csXaCount; i++) {
        int have = 0;
        for (int k = 0; k < g_xaCount; k++)
            if (g_xa[k].sfxId == g_csXa[i].sfxId) { have = 1; break; }
        if (!have) { cs_xa_corpus_scan(); break; }
    }
    for (int i = 0; i < g_csXaCount; i++) {
        if (g_csXa[i].voiceIdx >= 0) continue;
        sh1_perf_enter(SH1_PERF_XA_BIND);   /* W128-F */
        int vi = xa_pool_bind(g_csXa[i].sfxId);
        sh1_perf_exit();
        if (vi < 0) continue;
        g_csXa[i].voiceIdx = vi;
        Sh1AudioVoice *v = &g_voices[vi];
        printf("[audio] cutscene XA sfxId %d bound (row %d): %d frames "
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
            printf("[audio] cutscene XA sfxId %d at t=%.1f: no chara-GLB "
                   "voice payload staged — data-only (the ripper's "
                   "data-only row contract)\n",
                   g_csXa[i].sfxId, g_csXa[i].at);
}

int sh1_audio_cutscene_arm(const JValue *aud, const JValue *rootJson,
                            const char *csName) {
    if (g_disabled || !aud || aud->type != JV_OBJ) return 0;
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
                    printf("[audio] cutscene program %s: the @-suffixed "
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
    /* stop the ROOM program (bed + song) — the cutscene's own starts */
    sh1_audio_bed_stop();
    sh1_bgm_stop();
    cs_pool_reset();
    /* W110: the XA voiceline rows reset per arm (the events[] data-only
     * rows re-parse; the payload registry is session-scoped) */
    g_csXaCount = 0;
    /* the cutscene's bed rows ride the SAME voice-pool law */
    const JValue *bed = jarr(node, "bed");
    bed_rows_parse(bed);
    g_csArmed = 1;
    for (int i = 0; i < g_bedCount && i < SH1_AUDIO_MAX_BED; i++) {
        const JValue *row = jat(bed, i);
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
    /* the cutscene's song: the SAME w99-bgm-1 schema (node->bgm) */
    sh1_bgm_parse(node);
    sh1_bgm_start();
    g_csBgm = sh1_bgm_playing() != 0;
    /* W123 (THE DOUBLE-FIRE LAW): the driver's SD_Call XA sites have
     * ONE authority — the W122 driver-semantics walk (sh1_dms.c's
     * sem walk: msgs[].audioCmds fire on each message Finish +
     * sfxCalls[] at their steps).  These W110 events[] rows are the
     * SAME sites' flat-timer approximation (the ripper's
     * gen_cutscene_audio.py driver sweep extracts them from the same
     * decomp driver functions the walk replays).  Arming BOTH
     * double-fires every covered line — two pool voices carrying the
     * same payload sum to 2x the waveform and saturate the DAC
     * (measured live: NURSE1's 4664 fired via the walk AND its
     * events[] row at t=97 — the mix clipped +-32768 for 201 samples
     * over t=37..41, the owner's "heavily distorted voices").  A row
     * whose sfxId the walk covers (msgs[].audioCmds or sfxCalls[])
     * is the same site's duplicate — suppressed.  An UNCOVERED row
     * (a follow-on map-event fn's site, outside the driver corpus)
     * keeps firing — the walk does not replay those functions.  A
     * pre-W122 embed without semantics keeps every row (back-compat).*/
    int semCov[SH1_AUDIO_MAX_XA];   /* the walk's covered sfxIds      */
    int semCovN = 0;
    if (rootJson && rootJson->type == JV_OBJ) {
        const JValue *scenes = jarr(rootJson, "scenes");
        const JValue *sceneDef = jat(scenes, jint(rootJson, "scene", 0));
        const JValue *ex = sceneDef ? jget(sceneDef, "extras") : NULL;
        const JValue *sh = ex ? jget(ex, "SH1X") : NULL;
        const JValue *csTree = sh ? jget(sh, "cutscenes") : NULL;
        const JValue *dnode = NULL;
        if (csTree && csTree->type == JV_OBJ) {
            dnode = jget(csTree, want);           /* the exact key */
            if (!dnode && want[0]) {              /* the @-suffix twin */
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
            /* W123-b: THE WALK-ARMED GATE — the suppression is lawful
             * ONLY when the walk ACTUALLY arms for this cutscene.
             * W127/F12: the walk arms on its OWN data (msgs/timerSteps/
             * charaStates) — rows[] is the OLD timer-row walk's separate
             * surface and may be EMPTY (the not-yet-extracted files:
             * HIDDEN1/KITCHEN1/LAST12 — sh1_dms.c's arming decoupling;
             * their semantics load and the legacy rows the walk covers
             * suppress — the walk is the SOLE authority; an uncovered row
             * (a follow-on map-event fn site) keeps firing). */
            int semAny = jcount(jarr(drv, "msgs")) > 0 ||
                         jcount(jarr(drv, "timerSteps")) > 0 ||
                         jcount(jarr(drv, "charaStates")) > 0;
            if (!semAny) {
                /* the walk stands down — collect NOTHING; the legacy
                 * rows keep firing (KITCHEN1's 4731 rides the events[]
                 * row alone) */
                drv = NULL;
            }
        }
        if (drv && drv->type == JV_OBJ) {
            const JValue *msgsJ = jarr(drv, "msgs");
            for (int i = 0; i < jcount(msgsJ); i++) {
                const JValue *mv = jat(msgsJ, i);
                const JValue *cmds = jarr(mv, "audioCmds");
                for (int c = 0; c < jcount(cmds); c++) {
                    /* the audioCmds elements are raw u16 numbers — the
                     * same accessor law sh1_dms.c's sem parse uses */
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
                int id = jint(jat(sfJ, i), "sfxId", 0);
                if (id <= 0 || semCovN >= SH1_AUDIO_MAX_XA) continue;
                int dup = 0;
                for (int t = 0; t < semCovN; t++)
                    if (semCov[t] == id) dup = 1;
                if (!dup) semCov[semCovN++] = id;
            }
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
                printf("[audio] cutscene XA row sfxId %d suppressed (the "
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
    sh1_bgm_stop();           /* cutscene loops + the song               */
    g_csArmed = 0;
    g_csBgm = 0;
}

int sh1_audio_cutscene_active(void) { return g_csArmed; }
int sh1_audio_cutscene_song(void)   { return g_csBgm; }

/* ==================================================================== */
/* W122: THE DIALOGUE XA FIRING — the driver walk's Event_DisplayMapMsg- */
/* WithAudio law (events_util.c:564-576): on EACH message Finish the    */
/* next audioCmds[idx++] fires (SD_Call -> Sd_XaAudioPlayTaskAdd,       */
/* sd_call.c:828-844) and the engine's page-advance path stops the prior */
/* line first (map_msg.c:236 `if (VoiceDialog) SD_Call(19)` — 19 = the  */
/* XA stop task, the W106 'SD_Call(19) exit' law). The payload lives in */
/* the SPEAKER chara GLB's extras (the owner's embed law); the corpus   */
/* scan registers them; this fire binds ONE pool voice per sfxId (the   */
/* cached re-fire: the engine re-issues the task per call, the pool      */
/* slot re-keys-on — counter=0 + playing=1, the cs_fire_row law).        */
/* ==================================================================== */
static struct { int sfxId; int voiceIdx; } g_dlgBind[SH1_AUDIO_MAX_XA];
static int  g_dlgBindCount = 0;
void sh1_audio_dialogue_xa_stop(void);   /* the forward (the fire calls it) */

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
        if (!have) cs_xa_corpus_scan();      /* the payloads (the gap law) */
    }
    /* THE XA EXCLUSIVITY LAW: the engine's CD-XA channel is ONE stream —
     * a new Sd_XaAudioPlayTaskAdd REPLACES the playing line (the drive
     * filter re-targets; the old task's stream ends — sd_call.c:828-860,
     * the XaLoadState_Initialize re-issue). The engine ALSO issues the
     * explicit SD_Call(19) stop at each page advance (map_msg.c:236).
     * Without the stop, the fire's key-on overlaps the prior line and
     * the summed voices saturate the DAC (the owner's "heavily
     * distorted" family: the clipping at full scale)               */
    sh1_audio_dialogue_xa_stop();
    int vi = -1;
    for (int i = 0; i < g_dlgBindCount; i++)
        if (g_dlgBind[i].sfxId == sfxId) { vi = g_dlgBind[i].voiceIdx; break; }
    if (vi < 0 || vi >= g_voiceCount) {
        /* a fresh bind (or a pool reset between arms re-binds)         */
        sh1_perf_enter(SH1_PERF_XA_BIND);   /* W128-F */
        vi = xa_pool_bind(sfxId);
        sh1_perf_exit();
        if (vi < 0) {
            printf("[audio] dialogue XA sfxId %d: no payload staged — "
                   "data-only\n", sfxId);
            return -1;
        }
        if (g_dlgBindCount < SH1_AUDIO_MAX_XA) {
            g_dlgBind[g_dlgBindCount].sfxId = sfxId;
            g_dlgBind[g_dlgBindCount].voiceIdx = vi;
            g_dlgBindCount++;
        }
    }
    Sh1AudioVoice *v = &g_voices[vi];
    v->counter = 0;                            /* the SPU key-on reset */
    v->playing = 1;                             /* (spu.cpp:975)         */
    sh1_adsr_key_on(&v->adsr);                  /* Attack from 0 (:986) */
    g_active = 1;
    printf("[audio] dialogue XA fires: sfxId %d (%.2f s line, gain %.3f)\n",
           sfxId, (double)v->frames / (double)v->rate, (double)v->gain);
    return vi;
}

/* the page-advance STOP — SD_Call(19) (map_msg.c:236/:178): the XA stop
 * task releases the CURRENT dialogue line before the next fires        */
void sh1_audio_dialogue_xa_stop(void) {
    for (int i = 0; i < g_dlgBindCount; i++) {
        int vi = g_dlgBind[i].voiceIdx;
        if (vi < 0 || vi >= g_voiceCount) continue;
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

/* W127: Sd_AudioStreamingCheck's PoC twin (the CD-XA drive state the map
 * drivers' exit steps hold on — e.g. NURSE2 case 14, map7_s01_2.c:500
 * `if (Sd_AudioStreamingCheck() != AudioStreamingState_None) break;`).
 * The engine's states: None (idle) / XaLoadPending / XaPlaying; the PoC
 * fires lines synchronously (no CD latency), so "a dialogue line is
 * streaming" == any bound voice still playing — the mixer's serial-XA
 * stream-end clears v->playing (sh1_audio.c's `the serial stream's own
 * end`), so the query tracks the line's real playback length. */
int sh1_audio_dialogue_xa_active(void) {
    if (g_disabled) return 0;
    for (int i = 0; i < g_dlgBindCount; i++) {
        int vi = g_dlgBind[i].voiceIdx;
        if (vi < 0 || vi >= g_voiceCount) continue;
        if (g_voices[vi].playing) return 1;
    }
    return 0;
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
            printf("[audio] cutscene XA sfxId %d fires at t=%.1f "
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
/* with i = the counter's interpolation index (spu.h:165 — bits 4..12,  */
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
 * the interpolation index = counter bits 4..12 (the fractional phase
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
                    printf("[audio] map-event XA sfxId %d fires at t=%.2f "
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
                acc[f] += (int)((double)smp * (double)v->gain);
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
        fprintf(stderr, "audio: disabled (FOGPOC_AUDIO=0) — no device "
                "will open\n");
        return 0;
    }
    g_audioRate = rate > 0 ? rate : 44100;
    if (sdl_device_open(rate)) { g_backend = "sdl2"; return 1; }
#if defined(_WIN32)
    if (wo_open()) { g_backend = "waveOut"; return 1; }
#endif
    fprintf(stderr, "audio: no device (SDL2 and waveOut both failed) — "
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
    if (g_disabled) return 0;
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
    if (g_disabled)
        snprintf(out, (size_t)cap, "audio: disabled");
    else
        snprintf(out, (size_t)cap,
                 "audio: %s bed rows=%d voices=%d playable=%d (vab %s"
                 "%s%s, reverb %d, backend %s, vol %d%%)",
                 g_active ? "PLAYING" : "idle",
                 bed, g_voiceCount, playable,
                 g_vabName[0] ? g_vabName : "-",
                 g_vabRaw ? " +" : "",
                 g_vabRaw ? (g_vabFromGlb ? "rawBank(GLB)" : "rawBank(disk)")
                          : "",
                 g_reverbDepth, g_backend,
                 sh1_audio_master_volume_get());
}
