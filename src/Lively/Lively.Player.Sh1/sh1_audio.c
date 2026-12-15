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
 *     vab: the bank identity }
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
 * The players resample to the device rate (linear interpolation — the
 * modern-DAC approximation of the SPU's fractional-step output).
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
typedef struct {
    short *pcm;             /* PCM16 mono frames (malloc'd)              */
    int frames;             /* frame count                               */
    int rate;               /* the WAV sample rate (the SPU play rate)   */
    int loopStart, loopEnd; /* SPU loop points, frames (smpl semantics)  */
    int looping;            /* loop.sustain                               */
    float gain;             /* 0..1, the SdUtKeyOnV law / 0x3FFF         */
    /* the runtime cursor */
    double cursor;          /* play position, frames (float for the
                             * linear resample step)                     */
    int playing;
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
#define SYS_DLOPEN(n) dlopen(n, RTLD_NOW | RTLD_LOCAL)
#define SYS_DLSYM(h, n) dlsym((h), (n))
#endif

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
void sh1_bgm_mix(short *out, int nOut);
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
            if (!b64 || !b64[0]) continue;
            int need = (int)(strlen(b64) * 3 / 4) + 4;
            unsigned char *raw = (unsigned char *)malloc((size_t)need);
            if (!raw) continue;
            int nb = sh_b64_decode(b64, raw, need);
            Sh1AudioVoice *v = &g_voices[g_voiceCount];
            memset(v, 0, sizeof(*v));
            v->gain = (float)jnum(vj, "gain", 1.0);
            if (nb > 0 && wav_parse(raw, nb, v)) {
                /* W106: the row's own volume multiplier (Sd_SfxPlay's Q8
                 * vol arg — sd_call.c:427-431: targetVol -=
                 * (targetVol*vol)/255; a fraction on our linear gain) */
                v->gain *= (float)jnum(row, "volume", 1.0);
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
    const JValue *bed = jarr(aud, "bed");
    /* W99-G: the KDT BGM rides the SAME parse (the w99-bgm-1 block of
     * the same audio dict — the event stream + the VAG payload table);
     * a room with no bed still carries its BGM song) */
    sh1_bgm_parse(aud);
    bed_rows_parse(bed);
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
            v->cursor = 0.0;
            v->playing = 1;
            started++;
        }
    }
    g_active = started > 0;
}

void sh1_audio_bed_stop(void) {
    for (int i = 0; i < g_voiceCount; i++) {
        g_voices[i].playing = 0;
        g_voices[i].cursor = 0.0;
    }
    g_active = 0;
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
}

static void cs_fire_row(int i) {
    Sh1AudioBedRow *r = &g_bed[i];
    for (int k = 0; k < r->voiceCount; k++) {
        Sh1AudioVoice *v = &g_voices[r->voiceIdx[k]];
        v->cursor = 0.0;
        v->playing = 1;
    }
    g_active = 1;
}

int sh1_audio_cutscene_arm(const JValue *aud, const char *csName) {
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
        }
    }
    /* the cutscene's song: the SAME w99-bgm-1 schema (node->bgm) */
    sh1_bgm_parse(node);
    sh1_bgm_start();
    g_csBgm = sh1_bgm_playing() != 0;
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

void sh1_audio_cutscene_tick(double t) {
    if (!g_csArmed) return;
    for (int i = 0; i < g_bedCount && i < SH1_AUDIO_MAX_BED; i++) {
        if (g_csStop[i] >= 0.0 && t >= g_csStop[i]) {
            Sh1AudioBedRow *r = &g_bed[i];
            for (int k = 0; k < r->voiceCount; k++)
                g_voices[r->voiceIdx[k]].playing = 0;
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
}

/* ------------------------------------------------------------------ */
/* the mixer: nOut frames at g_audioRate, S16 mono                    */
/* ------------------------------------------------------------------ */
static void mix_frame_at(short *out, int nOut) {
    memset(out, 0, (size_t)nOut * sizeof(short));
    if (!g_muted) {
        if (g_active) for (int i = 0; i < g_voiceCount; i++) {
            Sh1AudioVoice *v = &g_voices[i];
            if (!v->playing || !v->pcm) continue;
            double step = (double)v->rate / (double)g_audioRate;
            for (int f = 0; f < nOut; f++) {
                /* the SPU loop law: a sustain loop jumps from the END of
                 * the loop_end block back to the loop_start block's
                 * address (swanstation spu.cpp:1421-1428) — the wrap
                 * point is loopEnd, NOT the file end (a VAG may carry a
                 * release tail past loopEnd that the loop never plays). */
                double end = v->looping ? (double)v->loopEnd
                                        : (double)v->frames;
                if (v->cursor >= end) {
                    if (v->looping) {
                        v->cursor = (double)v->loopStart;
                    } else {
                        v->playing = 0;
                        break;
                    }
                }
                int i0 = (int)v->cursor;
                double t = v->cursor - (double)i0;
                int i1 = i0 + 1 < v->frames ? i0 + 1 : i0;
                double s = (double)v->pcm[i0] * (1.0 - t) +
                           (double)v->pcm[i1] * t;
                out[f] = (short)(out[f] + (short)(s * (double)v->gain));
                v->cursor += step;
            }
        }
        /* W99-G: the KDT BGM rides the SAME frames (additive; its own
         * gate — a room with no bed still plays its BGM song)         */
        sh1_bgm_mix(out, nOut);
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
                int v = out[f] + (int)s;
                out[f] = (short)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
            }
            g_beepLeft -= (double)nOut / (double)g_audioRate;
            if (g_beepLeft <= 0.0) {
                g_beepLeft = -1.0;
                g_beepPhase = 0.0;
            }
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
#define WO_NBUF 8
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
        unsigned have = p_GetQueuedAudioSize(g_audiodev);
        unsigned wantBytes = (unsigned)(g_audioRate * 2 * 0.15);
        if (have < wantBytes) {
            short buf[2048];
            int n = (int)((wantBytes - have) / 2);
            if (n > 2048) n = 2048;
            mix_frame_at(buf, n);
            p_QueueAudio(g_audiodev, buf, (unsigned)(n * 2));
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
    if (!g_active && !sh1_bgm_playing()) return 0;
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
         * mix — the bgm self-check's 60 Hz walk, sh1_bgm.c:743+).    */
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
                 "audio: %s bed rows=%d voices=%d playable=%d (vab %s, "
                 "reverb %d, backend %s, vol %d%%)",
                 g_active ? "PLAYING" : "idle",
                 bed, g_voiceCount, playable,
                 g_vabName[0] ? g_vabName : "-", g_reverbDepth, g_backend,
                 sh1_audio_master_volume_get());
}
