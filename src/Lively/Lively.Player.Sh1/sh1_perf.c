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
static double g_perfWall0 = 0.0;       /* the arm-time wall reference      */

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
    if (getenv("FOGPOC_STALLTAB")) {
        g_perfOn = 1;
        g_perfWall0 = perf_now();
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
}

void sh1_perf_frame(double ms) {
    if (!g_perfOn) return;
    g_perfFrames++;
    g_perfFrameSum += ms;
    if (ms > g_perfFrameMax) { g_perfFrameMax = ms; g_perfFrameMaxAt = g_perfFrames; }
    int b = 0;
    while (b < SH1_PERF_NB && ms >= kPerfBucketMs[b]) b++;
    g_perfHist[b]++;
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
}
