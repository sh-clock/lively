/* sh1_perf.h — W128-F: the cutscene FREEZE profiler (the stall table)     */
/*                                                                          */
/* The owner: "The app is very poorly optimised and the cutscene will       */
/* freeze for long periods of time!" — this module MEASURES WHERE the       */
/* per-frame time goes before anything is changed:                          */
/*                                                                          */
/*   FOGPOC_STALLTAB=1 ./fog_poc --glb ... --cutscene NURSE2 ...            */
/*                                                                          */
/* arms a zone table (per subsystem: call count, total ms, max single-call  */
/* ms) + a frame-time histogram, printed ONCE at process exit (atexit) —     */
/* the run's normal stdout/stderr is UNCHANGED when the env is unset (the   */
/* zone hooks early-out on a single int test; no prints, no allocation).     */
/* ACCURACY ABOVE ALL: the profiler observes, it never alters the           */
/* simulated timeline (no clock gates, no skipping — only clock_gettime    */
/* reads around the existing calls).                                       */
/*                                                                          */
/* W-PERF2 (FOGPOC_PERFTRACE=1): the LIVE form of the same table — one      */
/* compact line per ~1 s of wall time (that second's zone deltas + the      */
/* worst frame of the second) so a freeze's WHERE comes with its WHEN; the  */
/* first line also prints the arm -> first-frame boot wall (the            */
/* time-to-first-frame measurement).  Same env convention as               */
/* FOGPOC_STALLTAB (the FOGPOC_STEPTRACE pattern).                          */
/*                                                                          */
/* W234 (FOGPOC_PERFTICK=1): the PER-TICK form — each loop body (one tick   */
/* of the live/benchmark path) closes into three component walls binned    */
/* at the cutscene-freeze scale (playback_step / render / audio-mix in     */
/* <=1/<=2/<=4/<=8/<=16/>16 ms bins) plus the worst-10 tick digests,        */
/* printed once at exit.  Answers "which component dominates the slow      */
/* ticks, and is any component >16 ms in >1% of ticks" with the actual     */
/* histogram.  audio-mix = the CS_AUDIO + XA register/bind zones — on the  */
/* live path they nest INSIDE playback_step, so audio is step's share,     */
/* never added on top.  Same env-gate law: unset -> the hooks early-out    */
/* on the same g_perfOn int; zero prints, zero allocation.                  */
/*                                                                          */
/* Zones are INCLUSIVE (a parent zone's total contains its child zones'     */
/* time — FRAME ⊃ ADVANCE ⊃ PB_STEP/DMS_STEP...), so the deepest rows are   */
/* the exclusive costs; read the table top-down for the composition and    */
/* bottom-up for the leaf costs.                                           */
/*                                                                          */
/* The nesting law holds only where the frame hooks live: run_benchmark +   */
/* the SDL/X11 window loops. The native Win32 GDI loop carries no frame     */
/* hooks — its table has sub-zone rows but no FRAME/ADVANCE/RENDER          */
/* parents and an empty histogram (a Windows --benchmark run IS fully       */
/* instrumented).                                                           */
#ifndef SH1_PERF_H
#define SH1_PERF_H

enum {
    SH1_PERF_FRAME = 0,     /* one whole loop body: advance + render        */
    SH1_PERF_ADVANCE,       /* live_advance: playback_step + fx families   */
    SH1_PERF_PB_STEP,       /* playback_step (the cutscene tick chain)     */
    SH1_PERF_DMS_STEP,      /* sh1_dms_player_step — the DMS walk          */
    SH1_PERF_DMS_APPLY,     /* sh1_dms_player_apply — the camera compose    */
    SH1_PERF_CS_AUDIO,      /* sh1_audio_cutscene_tick — the timeline rows */
    SH1_PERF_ANIM_SCRIPT,   /* the driver anim-status block (the map ANM load) */
    SH1_PERF_CHARA_TICK,    /* sh1_chara_tick — the ANM playback + skin     */
    SH1_PERF_CAM_TRACK,     /* cam_update_track                            */
    SH1_PERF_RENDER,        /* render_frame                                */
    SH1_PERF_CUT_UI,        /* sh1_cutscene_ui_draw — the border + fade     */
    SH1_PERF_MAPMSG,        /* sh1_mapmsg_draw_fb — the glyph layout        */
    SH1_PERF_CORPUS_SCAN,   /* cs_xa_corpus_scan — the chara-GLB sweep     */
    SH1_PERF_XA_REG,        /* xa payload register — b64 + ADPCM decode    */
    SH1_PERF_XA_BIND,       /* xa_pool_bind — the first-fire voice copy    */
    SH1_PERF_GLB_OPEN,      /* glb_open — the JSON container parse         */
    SH1_PERF_ZONE_N
};

/* arm (reads FOGPOC_STALLTAB; no-op when unset); call once at main() top  */
void sh1_perf_init(void);
/* zone enter/exit — balanced pairs; nested zones stack (inclusive)       */
void sh1_perf_enter(int zone);
void sh1_perf_exit(void);
/* the frame wall (ms) for the histogram + the worst-frame record         */
void sh1_perf_frame(double ms);
/* the table + histogram (auto-invoked at exit when armed)                 */
void sh1_perf_report(void);

#endif /* SH1_PERF_H */
