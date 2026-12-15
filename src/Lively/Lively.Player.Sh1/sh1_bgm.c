/* sh1_bgm.c — the KDT BGM playback sequencer (W99-G: schema w99-bgm-1)
 *
 * THE CONTRACT (the ripper's emission, tools/ipd2gltf.py:3463-3468 —
 * _room_bgm, tools/ipd2gltf.py:3495-3595; the event stream = kdt_bgm.py
 * render_events, tools/kdt_bgm.py:915-950):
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
 *     the ripper itself uses (ipd2gltf.py:3048-3080) — byte-equivalent
 *     by construction (the FOGPOC_BGMDUMP harness proves it against the
 *     Python on the real VAB data).
 *   - the gain: (vel/127)*(toneVol/127)*(1/32) — the documented player
 *     simplification of the key_on volume law (smf_io.c:1148-1151:
 *     volume_calc * the seq mvol >> 7) with the BGM layer-volume cap
 *     Q12(0.0312) = 1/32 (bgm_update.c:260-264) — the same law
 *     tools/kdt_bgm.py render_wav documents (kdt_bgm.py:1001).
 *   - 24 live voices, oldest-steal (PORT smf_port[24], smf_io.c:14;
 *     voice_check, smf_io.c:818-879).
 *   - the loop: the NRPN marker wrap (smf_mid.c:438-476 + the jump at
 *     smf_mid.c:931-973): play to the end marker's time, jump the
 *     clock to the start marker's time, rewind the cursor past the
 *     song head; loop_count 127 = infinite (smf_mid.c:939-953). A
 *     10-minute wall-clock viewer cap (BGM_SESSION_CAP) stops the
 *     session — the documented viewer convenience.
 *   - the mix: the same linear-resample walk as the bed's mix_frame_at
 *     (sh1_audio.c:295-326 — the SPU loop law, swanstation
 *     spu.cpp:1421-1428), ADDITIVE onto the caller's frame (the bed
 *     owns the zero-init; the integrator sums bed + BGM).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ==================================================================== */
/* the unity seam (the sh1_audio.c:37-41 pattern)                        */
/* ==================================================================== */
/* This TU is a unity-build fragment: fog_poc.c includes sh1_json.c (the
 * JValue parser + accessors) and sh1_scene.c (sh_b64_decode) BEFORE this
 * file, so the helpers are same-TU statics. The re-typedef of JValue
 * below is the identical-typedef form (C11 6.7.3p3; cc/gcc/clang accept
 * it in c99 mode too): COMPLETE in the unity, INCOMPLETE standalone —
 * this file never dereferences a JValue (every field access rides the
 * sh1_json.c accessors, all of which are NULL/type-safe). The extern
 * declarations take the helpers' internal linkage in the unity (C99
 * 6.2.2p4: an extern declaration after the static definition keeps it)
 * and are simply unresolved symbols in the standalone .o (never linked
 * — the compile check only assembles the TU).                          */
typedef struct JValue JValue;
extern const JValue *jget(const JValue *obj, const char *key);
extern const JValue *jarr(const JValue *obj, const char *key);
extern const JValue *jat(const JValue *arr, int i);
extern int jcount(const JValue *arr);
extern double jnum(const JValue *obj, const char *key, double def);
extern int jint(const JValue *obj, const char *key, int def);
extern const char *jstr(const JValue *obj, const char *key, const char *def);
extern int sh_b64_decode(const char *s, unsigned char *out, int outMax);

/* ---- the public API (declared before use — the sh1_audio.c:44-45
 * style; the integrator wires these into the scene/audio lifecycle) ---- */
int  sh1_bgm_parse(const JValue *aud);   /* aud = the extras.SH1X.audio node */
void sh1_bgm_free(void);
void sh1_bgm_start(void);                 /* clock = 0, note-off all       */
void sh1_bgm_stop(void);
void sh1_bgm_tick(double dt);             /* fire due events + the loop wrap */
void sh1_bgm_mix(short *out, int nOut);   /* additive onto out[]          */
int  sh1_bgm_playing(void);

/* the FOGPOC_BGMDUMP self-check (the last section) — called from
 * sh1_bgm_parse before its definition */
static void bgm_selfcheck(void);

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
 * (_VADPCM_FILTER_POS/_VADPCM_FILTER_NEG, ipd2gltf.py:3049-3050) =
 * DuckStation spu.cpp:1221-1222 (the game's SPU hardware filters).   */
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
} BgmEventVoice;

typedef struct {
    double time;        /* ABSOLUTE seconds (the emitted time field)     */
    int type;
    int idx;            /* the file-order index (the stable sort key)     */
    int track, tick;
    int channel, note, vel;
    int firstVoice;     /* into g_bgmEventVoices[]                       */
    int nVoices;
} BgmEvent;

/* ==================================================================== */
/* the live voice bank (the smf_port[24] mirror, smf_io.c:14)           */
/* ==================================================================== */
typedef struct {
    int inUse;
    int channel, note;  /* the key-off identity — smf_port[vo].midi_ch_3
                         * / note_6 (smf_io.c:1153-1155)                  */
    int evSeq;          /* the key-on ordinal (same-key-on voices take
                         * distinct slots — see bgm_voice_alloc)         */
    int startSeq;       /* the allocation order (the oldest-steal key)   */
    const BgmPcm *pcm;  /* the shared decode-cache entry                 */
    double rate;        /* the SPU playback rate                         */
    double gain;
    double cursor;      /* play position, frames (the resample walk)     */
    int looping;        /* the sustain loop while unreleased            */
    int playing;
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
static int g_bgmDisabled = 0;        /* FOGPOC_AUDIO=0 (sh1_audio.c:30)   */
static double g_bgmClock = 0.0;
static int g_bgmCursor = 0;          /* the monotone event cursor        */
static int g_bgmHaveLoop = 0;
static double g_bgmLoopStartTime = -1.0, g_bgmLoopEndTime = -1.0;
static int g_bgmLoops = 0;
static double g_bgmSession = 0.0;    /* the wall-clock session cap       */

static int g_bgmMixRate = 44100;     /* the device rate — the engine opens
                                      * its audio device at 44100
                                      * (sh1_main.c:1559)                 */
static char g_bgmKdt[24], g_bgmVab[24], g_bgmCmd[48];
static int g_bgmTask;                    /* the SD task number (an int)    */
static int g_bgmDivision, g_bgmTracks;
static int g_bgmLoopStartTick = -1, g_bgmLoopEndTick = -1;
static char g_bgmLoopCount[80];
static char g_bgmFirst[3][112];      /* the dump's first 3 events        */

/* the FOGPOC_BGMDUMP walk statistics */
static int g_bgmStatFired, g_bgmStatNoteOns, g_bgmStatKeyoffs,
           g_bgmStatStarts, g_bgmStatRekeys, g_bgmStatSteals,
           g_bgmStatStops, g_bgmStatDrops;

/* ==================================================================== */
/* the ADPCM decode — DuckStation SPU::Voice::DecodeBlock, the ripper's */
/* verbatim port (_vadpcm_decode_block, ipd2gltf.py:3053-3080;          */
/* spu.cpp:1211-1250; shift>12 acts as 9 + filter clamps to 4 —         */
/* spu.h:191-197; nibbles LOW first — spu.h:199)                        */
/* ==================================================================== */
static void bgm_adpcm_block(const unsigned char *blk, int *s1p, int *s2p,
                            short *out28) {
    int shift = blk[0] & 0x0F;
    int fidx = (blk[0] >> 4) & 0x07;
    if (shift > 12) shift = 9;        /* ipd2gltf.py:3059-3060 / spu.h:191-197 */
    if (fidx > 4) fidx = 4;           /* ipd2gltf.py:3061-3062 / spu.h:191-197 */
    int fp = bgm_vad_pos[fidx];
    int fn = bgm_vad_neg[fidx];
    int s1 = *s1p, s2 = *s2p;
    for (int i = 0; i < 14; i++) {
        unsigned char b = blk[2 + i];
        for (int lo = 0; lo < 2; lo++) {   /* the LOW nibble first (spu.h:199) */
            int nib = lo ? (b >> 4) : (b & 0x0F);
            /* (nib<<12) sign-extended to 16 bits, >> shift (arithmetic —
             * the Python floor shift; gcc/clang/mingw >> is arithmetic) */
            int sample = (nib < 8 ? (nib << 12) : (nib << 12) - 0x10000) >> shift;
            /* sample + ((s1*fp)>>6) + ((s2*fn)>>6), masked to 32 bits, then
             * read back as the two's-complement i32 (the Python
             * &0xFFFFFFFF / bit31 branch, ipd2gltf.py:3070-3072) — the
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
 * _VabBank.decode_vag law (ipd2gltf.py:3160-3187): flag 0x04 = loop
 * start (the repeat address), 0x01 = loop end (the jump-after-this-block
 * semantics: loop_end = 28*(le+1) — swanstation spu.cpp:1421-1428), 0x02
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
    if (ls >= 0) dst->loopStart = 28 * ls;      /* ipd2gltf.py:3184 */
    if (le >= 0) dst->loopEnd = 28 * (le + 1);  /* ipd2gltf.py:3185 */
    dst->sustain = (leFlags & 0x02) ? 1 : 0;    /* ipd2gltf.py:3186 */
    /* the malformed-loop guard — the wav_parse one-shot law
     * (sh1_audio.c:147-149) / render_wav's holds test (kdt_bgm.py:1065) */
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
/* voice slot allocation — the voice_check law (smf_io.c:818-879):
 *  1. the same (channel,note) port is re-keyed (the identity pass,
 *     smf_io.c:849-856 — the retrigger of a held note); voices of the
 *     SAME key-on take distinct slots (the SdVoKeyOn every-tone law,
 *     smf_snd.c:1250-1257),
 *  2. else a free slot (the stat_16==0 pass, smf_io.c:858-865),
 *  3. else the OLDEST live voice is stolen — the documented player
 *     simplification (the render_wav slot law, kdt_bgm.py:1020-1029;
 *     the 24 ports are smf_io.c:14 smf_port[24]).                       */
static int bgm_voice_alloc(int channel, int note, int keyOnSeq) {
    int i;
    for (i = 0; i < BGM_MAX_VOICES; i++)
        if (g_bgmVoice[i].inUse && g_bgmVoice[i].evSeq != keyOnSeq &&
            g_bgmVoice[i].channel == channel && g_bgmVoice[i].note == note)
            return i;
    for (i = 0; i < BGM_MAX_VOICES; i++)
        if (!g_bgmVoice[i].inUse)
            return i;
    int best = 0;
    for (i = 1; i < BGM_MAX_VOICES; i++)
        if (g_bgmVoice[i].startSeq < g_bgmVoice[best].startSeq) best = i;
    return best;
}

/* noteOff/keyOff — the engine's key-off: the sustain loop RELEASES
 * (SpuSetKey(0), smf_io.c:960-964) and the voice plays its tail to the
 * VAG's natural end — an immediate stop is NOT the law; a one-shot is
 * already headed to its natural end (its ADSR release is the documented
 * unmodeled part, kdt_bgm.py:959-965).                                  */
static void bgm_release(int channel, int note) {
    for (int i = 0; i < BGM_MAX_VOICES; i++) {
        BgmLiveVoice *v = &g_bgmVoice[i];
        if (!v->inUse || v->channel != channel || v->note != note) continue;
        if (v->looping) v->looping = 0;   /* the sustain loop releases */
        g_bgmStatKeyoffs++;
    }
}

static void bgm_fire(const BgmEvent *ev) {
    if (ev->type == BGMEV_NOTEON) {
        g_bgmStatNoteOns++;
        int keyOnSeq = ++g_bgmKeyOnSeq;
        for (int k = 0; k < ev->nVoices; k++) {
            const BgmEventVoice *evv = &g_bgmEventVoices[ev->firstVoice + k];
            if (evv->cacheIdx < 0) { g_bgmStatDrops++; continue; } /* no payload */
            int slot = bgm_voice_alloc(ev->channel, ev->note, keyOnSeq);
            BgmLiveVoice *v = &g_bgmVoice[slot];
            if (v->inUse && v->playing) {
                if (v->evSeq != keyOnSeq) g_bgmStatRekeys++;  /* the retrigger */
                else g_bgmStatSteals++;                        /* the oldest steal */
            }
            const BgmPcm *pcm = &g_bgmCache[evv->cacheIdx];
            v->inUse = 1;
            v->playing = 1;
            v->channel = ev->channel;
            v->note = ev->note;
            v->evSeq = keyOnSeq;
            v->startSeq = ++g_bgmSeq;
            v->pcm = pcm;
            v->rate = evv->rate;
            v->gain = evv->gain;
            v->cursor = 0.0;
            /* the sustain loop while it carries one (the SPU 0x04/0x01/0x02
             * block flags — the decode records them); key-off releases it */
            v->looping = (pcm->sustain && pcm->loopStart >= 0 &&
                          pcm->loopEnd > pcm->loopStart) ? 1 : 0;
            g_bgmStatStarts++;
        }
    } else if (ev->type == BGMEV_NOTEOFF || ev->type == BGMEV_KEYOFF) {
        bgm_release(ev->channel, ev->note);
    }
    /* the data-only kinds (ctrl/tempo/programChange/...) ride the stream
     * for the consumers — the player has nothing to fire for them      */
}

void sh1_bgm_tick(double dt) {
    if (!g_bgmPlaying || g_bgmDisabled) return;
    g_bgmClock += dt;
    g_bgmSession += dt;
    if (g_bgmSession >= BGM_SESSION_CAP) {   /* the viewer session cap */
        sh1_bgm_stop();
        return;
    }
    /* one monotone pass: fire every event whose time <= clock */
    while (g_bgmCursor < g_bgmEventCount &&
           g_bgmEvents[g_bgmCursor].time <= g_bgmClock) {
        bgm_fire(&g_bgmEvents[g_bgmCursor]);
        g_bgmCursor++;
        g_bgmStatFired++;
    }
    /* the loop wrap (the NRPN jump, smf_mid.c:931-973): at the end
     * marker's time the clock jumps to the start marker's time and the
     * cursor rewinds to the first event at/after the loop start — the
     * song head before the start never replays; the wrap is infinite
     * (loop_count 127, smf_mid.c:939-953).                              */
    if (g_bgmHaveLoop && g_bgmClock >= g_bgmLoopEndTime) {
        g_bgmClock = g_bgmLoopStartTime;
        g_bgmLoops++;
        g_bgmCursor = 0;
        while (g_bgmCursor < g_bgmEventCount &&
               g_bgmEvents[g_bgmCursor].time < g_bgmLoopStartTime)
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
        g_bgmVoice[i].cursor = 0.0;
    }
}

void sh1_bgm_start(void) {
    if (g_bgmDisabled || g_bgmEventCount == 0) return;
    bgm_all_off();
    g_bgmClock = 0.0;          /* the clock = 0 (the song's time domain) */
    g_bgmCursor = 0;           /* the head; t=0 events fire on tick #1   */
    g_bgmSession = 0.0;
    g_bgmLoops = 0;
    g_bgmPlaying = 1;
}

void sh1_bgm_stop(void) {
    g_bgmPlaying = 0;
    bgm_all_off();
}

int sh1_bgm_playing(void) { return g_bgmPlaying; }

/* ==================================================================== */
/* the mixer — the mix_frame_at walk (sh1_audio.c:295-326) verbatim:   */
/* the linear resample at the device rate + the SPU loop law (a sustain */
/* voice wraps from loopEnd back to loopStart — swanstation            */
/* spu.cpp:1421-1428; a released/one-shot voice runs to the file end),  */
/* ADDITIVE onto the caller's frame.                                     */
/* ==================================================================== */
void sh1_bgm_mix(short *out, int nOut) {
    if (!g_bgmPlaying || g_bgmDisabled || nOut <= 0) return;
    for (int i = 0; i < BGM_MAX_VOICES; i++) {
        BgmLiveVoice *v = &g_bgmVoice[i];
        if (!v->inUse || !v->playing || !v->pcm || !v->pcm->pcm) continue;
        const BgmPcm *p = v->pcm;
        double step = v->rate / (double)g_bgmMixRate;
        for (int f = 0; f < nOut; f++) {
            double end = v->looping ? (double)p->loopEnd : (double)p->frames;
            if (v->cursor >= end) {
                if (v->looping) {
                    v->cursor = (double)p->loopStart;  /* the repeat address */
                } else {
                    /* the natural end: the voice dies here */
                    v->playing = 0;
                    v->inUse = 0;
                    g_bgmStatStops++;
                    break;
                }
            }
            int i0 = (int)v->cursor;
            double t = v->cursor - (double)i0;
            int i1 = i0 + 1 < p->frames ? i0 + 1 : i0;
            double s = (double)p->pcm[i0] * (1.0 - t) +
                       (double)p->pcm[i1] * t;
            /* the bed's accumulation law verbatim (sh1_audio.c:322) —
             * the inner cast is gain-bounded (gain <= 1/32 * vel/127 *
             * toneVol/127 <= 1/8), the outer sum is the bed's own wrap
             * class (the integrator owns the bed+BGM headroom)          */
            out[f] = (short)(out[f] + (short)(s * v->gain));
            v->cursor += step;
        }
    }
}

/* ==================================================================== */
/* the parse (aud = the extras.SH1X.audio node; the bgm block inside)   */
/* ==================================================================== */
int sh1_bgm_parse(const JValue *aud) {
    sh1_bgm_free();
    { const char *e = getenv("FOGPOC_AUDIO");   /* the sh1_audio.c:169-170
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
    g_bgmEventVoices = nVoices > 0 ?
        (BgmEventVoice *)malloc((size_t)nVoices * sizeof(BgmEventVoice)) : NULL;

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
                 * BGM layer-volume cap Q12(0.0312) = 1/32
                 * (bgm_update.c:260-264; kdt_bgm.py render_wav :1001)    */
                dv->gain = ((double)d->vel / 127.0) *
                           ((double)toneVol / 127.0) * (1.0 / 32.0);
                /* the SPU playback rate — the emitted sampleRate
                 * (44100*pitch/0x1000, Note2Pitch smf_io.c:27-57; the
                 * emission's rounding (kdt_bgm.py:937:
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
                     * sh1_audio.c:147-149; bgm_fire's cacheIdx < 0 drop). */
                    dv->rate = 0.0;
                    dv->cacheIdx = -1;   /* memset left 0 — a VALID index */
                    g_bgmSilentVoices++;
                    d->nVoices++;
                    continue;
                }
                dv->rate = (double)sr;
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

    { const char *e = getenv("FOGPOC_BGMDUMP");   /* the integrator's test */
      if (e && e[0]) bgm_selfcheck(); }
    return n;
}

void sh1_bgm_free(void) {
    for (int i = 0; i < g_bgmCacheCount; i++) {
        free(g_bgmCache[i].pcm);
        g_bgmCache[i].pcm = NULL;
    }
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
     * sh1_audio_tick top-up cadence, sh1_audio.c:390-392), the mixer
     * consuming the same frames the clock advances                     */
    sh1_bgm_start();
    double dt = 1.0 / 60.0;
    int steps = (int)(BGM_DUMP_WALK_S / dt);   /* 600 */
    short buf[1024];
    int peak = 0;
    for (int s = 0; s < steps; s++) {
        sh1_bgm_tick(dt);
        int frames = (int)((double)g_bgmMixRate * dt + 0.5);   /* 735 */
        for (int done = 0; done < frames; ) {
            int chunk = frames - done < 1024 ? frames - done : 1024;
            memset(buf, 0, (size_t)chunk * sizeof(short));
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
           "(natural), dropped %d, live at end %d\n",
           g_bgmStatStarts, g_bgmStatRekeys, g_bgmStatSteals,
           g_bgmStatStops, g_bgmStatDrops, live);
    printf("[bgm] walk: mix peak %d/32767 playing=%d\n",
           peak, g_bgmPlaying);
    sh1_bgm_stop();
    bgm_stat_reset();
}
