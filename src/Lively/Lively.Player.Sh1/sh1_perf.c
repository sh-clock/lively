/* sh1_perf.c — W128-F: the cutscene FREEZE profiler implementation        */
/* (the stall table + the frame histogram; see sh1_perf.h for the law)      */
#include "sh1_perf.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifdef _WIN32
/* W130-A1: the Zig Windows cross target carries no clock_gettime/CLOCK_  */
/* MONOTONIC (POSIX) — the monotonic law moves to QueryPerformanceCounter  */
/* (the native Windows monotonic clock; zig cc links kernel32 by default   */
/* — the same clock MSVC's std::chrono steady_clock rides).                */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

/* the zone registry (SH1_PERF_ZONE_N rows, in enum order)                  */
static struct {
    const char *name;
    long long   calls;
    double     totalMs;     /* inclusive of nested zones                  */
    double     maxMs;       /* worst single call                           */
} g_perfZone[SH1_PERF_ZONE_N] = {
    { "FRAME",          0, 0.0, 0.0 },
    { "ADVANCE",        0, 0.0, 0.0 },
    { "PB_STEP",        0, 0.0, 0.0 },
    { "DMS_STEP",       0, 0.0, 0.0 },
    { "DMS_APPLY",      0, 0.0, 0.0 },
    { "CS_AUDIO",       0, 0.0, 0.0 },
    { "ANIM_SCRIPT",    0, 0.0, 0.0 },
    { "CHARA_TICK",     0, 0.0, 0.0 },
    { "CAM_TRACK",       0, 0.0, 0.0 },
    { "RENDER",         0, 0.0, 0.0 },
    { "CUT_UI",         0, 0.0, 0.0 },
    { "MAPMSG",         0, 0.0, 0.0 },
    { "CORPUS_SCAN",    0, 0.0, 0.0 },
    { "XA_REG",         0, 0.0, 0.0 },
    { "XA_BIND",        0, 0.0, 0.0 },
    { "GLB_OPEN",       0, 0.0, 0.0 },
};

static int    g_perfOn = 0;            /* FOGPOC_STALLTAB — default OFF    */
static int    g_perfTrace = 0;        /* FOGPOC_PERFTRACE — the live wire */
static double g_perfWall0 = 0.0;       /* the arm-time wall reference      */

/* W-PERF2: FOGPOC_PERFTRACE — the per-second streaming form of the same    */
/* table (the W128-F report only prints ONCE at exit; a freeze's WHERE     */
/* needs the WHEN).  Every ~1 s of wall time one compact line: the zone    */
/* DELTAS accumulated in that second (mean ms per frame, i.e. the          */
/* composition of a typical frame in that second) + the worst single       */
/* frame of the second (the freeze meter).  The very first line also      */
/* carries the boot wall (arm -> first frame) — the "time to first frame"  */
/* measurement.  Rides the FOGPOC_STEPTRACE env convention (set the env,   */
/* get the stream; unset -> zero prints, zero allocation, the zone hooks   */
/* early-out on the same g_perfOn int).                                    */
static long long g_perfTraceCalls[SH1_PERF_ZONE_N];
static double    g_perfTraceMs[SH1_PERF_ZONE_N];
static double    g_perfTraceNext = 0.0;   /* the next 1 s wall boundary    */
static double    g_perfSecMaxFrame = 0.0;
static long long g_perfSecFrames = 0;
static int       g_perfFirstFrame = 1;

/* the nesting stack (inclusive zones: the parent's clock keeps running)  */
#define SH1_PERF_MAX_DEPTH 32
static int    g_perfStack[SH1_PERF_MAX_DEPTH];
static double g_perfT0[SH1_PERF_MAX_DEPTH];   /* CLOCK_MONOTONIC/QPC seconds */
static int    g_perfDepth = 0;

/* the frame histogram (log-ish buckets, cutscene-freeze scale)            */
static const double kPerfBucketMs[] = {
    2, 5, 10, 20, 40, 80, 160, 500, 1000, 2000, 4000, 8000, 16000
};
#define SH1_PERF_NB (int)(sizeof(kPerfBucketMs) / sizeof(kPerfBucketMs[0]))
static long long g_perfHist[SH1_PERF_NB + 1];   /* +1 for the >last bucket */
static long long g_perfFrames = 0;
static double    g_perfFrameSum = 0.0;
static double    g_perfFrameMax = 0.0;
static long long g_perfFrameMaxAt = -1;

/* W234: FOGPOC_PERFTICK — the per-tick wall histogram.  The W128-F/W-PERF2
 * meters report per-zone TOTALS and per-second DELTAS but never the SHAPE
 * of a single tick; the freeze complaint's last unmeasured residual is the
 * LIVE path's per-tick wall composition (the W226 stall triage proved the
 * DETERMINISTIC walk engine-faithful — the realtime window/benchmark was
 * never measured per tick).  This instrument bins each tick's three leaf
 * components — the playback_step wall (SH1_PERF_PB_STEP), the render wall
 * (SH1_PERF_RENDER), the audio-mix wall (SH1_PERF_CS_AUDIO + the XA
 * payload register/bind; on the live path audio nests INSIDE playback_step,
 * so it is reported as step's audio share, never ADDED to it) — into the
 * cutscene-freeze scale bins <=1/<=2/<=4/<=8/<=16/>16 ms, and keeps the
 * worst-10 tick digests (tick index, the components, the frame wall).
 * Zero overhead when unset (the FOGPOC_STEPTRACE env-gate law: one int
 * test per sh1_perf_exit, one block per sh1_perf_frame; no prints, no
 * allocation, the timeline untouched — clock reads only).             */
static int    g_perfTickOn = 0;               /* FOGPOC_PERFTICK           */
static double g_perfTickAcc[SH1_PERF_ZONE_N]; /* this tick's per-zone ms    */
enum { SH1_PT_STEP = 0, SH1_PT_RENDER, SH1_PT_AUDIO, SH1_PT_N };
static const char *const g_perfTickName[SH1_PT_N] = {
    "playback_step", "render", "audio-mix"
};
#define SH1_PERF_TICK_B 6
static const double kPerfTickBinMs[SH1_PERF_TICK_B] = { 1, 2, 4, 8, 16, 1e18 };
static const char *const kPerfTickBinName[SH1_PERF_TICK_B] = {
    "<=1ms", "<=2ms", "<=4ms", "<=8ms", "<=16ms", ">16ms"
};
static long long g_perfTickHist[SH1_PT_N][SH1_PERF_TICK_B];
static double    g_perfTickSum[SH1_PT_N];
static long long g_perfTickN = 0;
/* the worst-10 tick digests: ms[0..2] = step/render/audio, ms[3] = frame */
typedef struct { long long tick; double ms[4]; } Sh1PerfTickDigest;
static Sh1PerfTickDigest g_perfTickWorst[10];
static int g_perfTickWorstN = 0;

static double perf_now(void) {
#ifdef _WIN32
    /* W130-A1: QueryPerformanceCounter — monotonic on every Windows since  */
    /* XP; the frequency is fixed at boot, fetched once (thread-safe: the  */
    /* stale zero just re-fetches on the racing first callers).             */
    static LARGE_INTEGER freq = {0};
    LARGE_INTEGER now;
    if (freq.QuadPart == 0)
        QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
}

void sh1_perf_init(void) {
    if (getenv("FOGPOC_STALLTAB") || getenv("FOGPOC_PERFTRACE") ||
        getenv("FOGPOC_PERFTICK")) {   /* W234: PERFTICK arms the same table */
        g_perfOn = 1;
        g_perfTrace = getenv("FOGPOC_PERFTRACE") ? 1 : 0;
        g_perfTickOn = getenv("FOGPOC_PERFTICK") ? 1 : 0;
        g_perfWall0 = perf_now();
        g_perfTraceNext = g_perfWall0 + 1.0;
        atexit(sh1_perf_report);
    }
}

void sh1_perf_enter(int zone) {
    if (!g_perfOn || g_perfDepth >= SH1_PERF_MAX_DEPTH) return;
    if (zone < 0 || zone >= SH1_PERF_ZONE_N) return;
    g_perfStack[g_perfDepth] = zone;
    g_perfT0[g_perfDepth] = perf_now();
    g_perfDepth++;
}

void sh1_perf_exit(void) {
    if (!g_perfOn || g_perfDepth <= 0) return;
    g_perfDepth--;
    int z = g_perfStack[g_perfDepth];
    double ms = (perf_now() - g_perfT0[g_perfDepth]) * 1000.0;
    g_perfZone[z].calls++;
    g_perfZone[z].totalMs += ms;
    if (ms > g_perfZone[z].maxMs) g_perfZone[z].maxMs = ms;
    if (g_perfTrace) {                 /* W-PERF2: the per-second deltas    */
        g_perfTraceCalls[z]++;
        g_perfTraceMs[z] += ms;
    }
    if (g_perfTickOn)                  /* W234: this tick's component wall  */
        g_perfTickAcc[z] += ms;
}

/* W-PERF2: the per-second trace line — the zones that RAN in the second,  */
/* each as "NAME tot.ms[/frames]" (the total spent in the second; for     */
/* per-tick zones the total, for once-a-frame zones the per-frame cost),  */
/* then the second's worst single frame.  Zones are INCLUSIVE (the        */
/* W128-F law) — FRAME absorbs its children; read the leaves for the      */
/* exclusive costs.                                                        */
static void sh1_perf_trace_flush(double now) {
    printf("[perftrace] t=%+5.1fs f=%-4lld mx=%7.1fms |",
           now - g_perfWall0, g_perfSecFrames, g_perfSecMaxFrame);
    for (int z = 0; z < SH1_PERF_ZONE_N; z++) {
        if (g_perfTraceCalls[z] == 0) continue;
        if (z == SH1_PERF_FRAME) {
            /* FRAME = every loop body: report the MEAN frame ms            */
            printf(" FRAME %5.1fms", g_perfTraceMs[z] /
                   (double)(g_perfTraceCalls[z] > 0 ? g_perfTraceCalls[z]
                                                   : 1));
        } else {
            printf(" %s %6.1fms/%-4lld", g_perfZone[z].name,
                   g_perfTraceMs[z], g_perfTraceCalls[z]);
        }
        g_perfTraceCalls[z] = 0;          /* the delta window slides         */
        g_perfTraceMs[z] = 0.0;
    }
    printf("\n");
    fflush(stdout);
    g_perfSecFrames = 0;
    g_perfSecMaxFrame = 0.0;
}

void sh1_perf_frame(double ms) {
    if (!g_perfOn) return;
    g_perfFrames++;
    g_perfFrameSum += ms;
    if (ms > g_perfFrameMax) { g_perfFrameMax = ms; g_perfFrameMaxAt = g_perfFrames; }
    int b = 0;
    while (b < SH1_PERF_NB && ms >= kPerfBucketMs[b]) b++;
    g_perfHist[b]++;
    if (g_perfTickOn) {          /* W234: close the tick's component walls  */
        double comp[SH1_PT_N];
        comp[SH1_PT_STEP]   = g_perfTickAcc[SH1_PERF_PB_STEP];
        comp[SH1_PT_RENDER] = g_perfTickAcc[SH1_PERF_RENDER];
        comp[SH1_PT_AUDIO]  = g_perfTickAcc[SH1_PERF_CS_AUDIO] +
                              g_perfTickAcc[SH1_PERF_XA_REG] +
                              g_perfTickAcc[SH1_PERF_XA_BIND];
        for (int z = 0; z < SH1_PERF_ZONE_N; z++) g_perfTickAcc[z] = 0.0;
        g_perfTickN++;
        for (int c = 0; c < SH1_PT_N; c++) {
            g_perfTickSum[c] += comp[c];
            int tb = 0;
            while (tb < SH1_PERF_TICK_B && comp[c] >= kPerfTickBinMs[tb]) tb++;
            g_perfTickHist[c][tb]++;
        }
        /* the worst-10 digests, sorted descending by the frame wall */
        int w = g_perfTickWorstN < 10 ? g_perfTickWorstN : 10;
        while (w > 0 && g_perfTickWorst[w - 1].ms[3] < ms) w--;
        if (w < 10) {
            int end = g_perfTickWorstN < 10 ? g_perfTickWorstN : 9;
            for (int m = end; m > w; m--)
                g_perfTickWorst[m] = g_perfTickWorst[m - 1];
            g_perfTickWorst[w].tick = g_perfFrames;
            g_perfTickWorst[w].ms[0] = comp[SH1_PT_STEP];
            g_perfTickWorst[w].ms[1] = comp[SH1_PT_RENDER];
            g_perfTickWorst[w].ms[2] = comp[SH1_PT_AUDIO];
            g_perfTickWorst[w].ms[3] = ms;
            if (g_perfTickWorstN < 10) g_perfTickWorstN++;
        }
    }
    if (!g_perfTrace) return;
    double now = perf_now();
    if (g_perfFirstFrame) {
        /* the BOOT wall (arm -> first presented frame): the time-to-first- */
        /* frame measurement the freeze audit asked for                    */
        printf("[perftrace] first frame at t=%+5.1fs (arm -> present)\n",
               now - g_perfWall0);
        fflush(stdout);
        g_perfFirstFrame = 0;
    }
    g_perfSecFrames++;
    if (ms > g_perfSecMaxFrame) g_perfSecMaxFrame = ms;
    if (now >= g_perfTraceNext) {
        sh1_perf_trace_flush(now);
        while (g_perfTraceNext <= now) g_perfTraceNext += 1.0;
    }
}

void sh1_perf_report(void) {
    if (!g_perfOn) return;
    double wall = perf_now() - g_perfWall0;
    if (g_perfDepth != 0)   /* an enter/exit imbalance — instrumentation decay */
        printf("[perf] WARNING: zone stack unbalanced at exit (depth %d — "
               "the table below mis-attributes the unbalanced zones)\n",
               g_perfDepth);
    printf("\n[perf] ==== stall table (FOGPOC_STALLTAB) — zones are "
           "INCLUSIVE (child zones nest inside their parents) ====\n");
    printf("[perf] %-12s %10s %12s %10s %8s\n",
           "zone", "calls", "total ms", "max ms", "%wall");
    for (int z = 0; z < SH1_PERF_ZONE_N; z++) {
        if (g_perfZone[z].calls == 0 && g_perfZone[z].totalMs == 0.0)
            continue;   /* an unused zone (this run never entered it)       */
        printf("[perf] %-12s %10lld %12.1f %10.1f %7.1f%%\n",
               g_perfZone[z].name, g_perfZone[z].calls,
               g_perfZone[z].totalMs, g_perfZone[z].maxMs,
               wall > 0.0 ? g_perfZone[z].totalMs / (wall * 1000.0) * 100.0
                          : 0.0);
    }
    printf("[perf] wall %.1f ms | frames %lld | avg %.2f ms | max %.1f ms "
           "@frame %lld\n",
           wall * 1000.0, g_perfFrames,
           g_perfFrames > 0 ? g_perfFrameSum / (double)g_perfFrames : 0.0,
           g_perfFrameMax, g_perfFrameMaxAt);
    printf("[perf] frame-time histogram (ms buckets):\n");
    for (int b = 0; b <= SH1_PERF_NB; b++) {
        if (g_perfHist[b] == 0) continue;
        if (b == 0)
            printf("[perf]   %10s %-6g ms : %lld\n", "<", kPerfBucketMs[0],
                   g_perfHist[0]);
        else if (b == SH1_PERF_NB)
            printf("[perf]   %10s %-6g ms : %lld\n", ">=", kPerfBucketMs[b - 1],
                   g_perfHist[b]);
        else
            printf("[perf]   %10g-%-6g ms : %lld\n", kPerfBucketMs[b - 1],
                   kPerfBucketMs[b], g_perfHist[b]);
    }
    if (!g_perfTickOn) return;
    printf("\n[perf] ==== per-tick wall histogram (FOGPOC_PERFTICK) ====\n");
    printf("[perf] %lld ticks; audio-mix nests INSIDE playback_step on the "
           "live path (step's audio share — never added to step)\n",
           g_perfTickN);
    for (int c = 0; c < SH1_PT_N; c++) {
        printf("[perf] %-12s mean %7.3f ms |", g_perfTickName[c],
               g_perfTickN > 0 ? g_perfTickSum[c] / (double)g_perfTickN
                               : 0.0);
        for (int tb = 0; tb < SH1_PERF_TICK_B; tb++) {
            long long n = g_perfTickHist[c][tb];
            double pct = g_perfTickN > 0
                       ? 100.0 * (double)n / (double)g_perfTickN : 0.0;
            printf(" %s=%lld(%.2f%%)", kPerfTickBinName[tb], n, pct);
        }
        printf("\n");
    }
    printf("[perf] worst-%d ticks (tick idx, playback_step / render / "
           "audio-mix ms, frame wall ms):\n", g_perfTickWorstN);
    for (int m = 0; m < g_perfTickWorstN; m++)
        printf("[perf]   tick %-8lld step %8.2f render %8.2f audio %7.2f "
               "| frame %8.2f ms\n",
               g_perfTickWorst[m].tick, g_perfTickWorst[m].ms[0],
               g_perfTickWorst[m].ms[1], g_perfTickWorst[m].ms[2],
               g_perfTickWorst[m].ms[3]);
}
