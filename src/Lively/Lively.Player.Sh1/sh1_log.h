/* sh1_log.h — W155 (the owner's canonical log law): the minimal level
 * util.  One translation unit (fog_poc.c unity-includes every component),
 * one accessor, four macros — nothing invasive.
 *
 *   LOG_ERR(...)   ERROR: stderr, ALWAYS.  Real failures (load failed,
 *                  invalid data, REGISTER FAILED, bad CLI args).
 *   LOG_WARN(...)  WARN:  stderr, ALWAYS.  Degraded-but-running (a
 *                  refused camdat, a missing staged asset the engine
 *                  substitutes for, audio unavailable).
 *   LOG_INFO(...)  INFO:  stdout, ALWAYS, ONE concise line, major
 *                  milestones only (boot summary; cutscene start
 *                  [name+duration]; cutscene end; the audio scan's
 *                  aggregate completion line; "wrote X" artifacts).
 *   LOG_DBG(...)   DEBUG: behind --verbose/-v (FOGPOC_VERBOSE — the W143
 *                  g_verbose tier, sh1_log_verbose()).  Everything
 *                  else: per-row registrations, per-event echoes,
 *                  engineering prose dumps.
 *
 * Pre-existing stricter gates stay untouched: the FOGPOC_* harness env
 * families (FOGPOC_CUTTRACE / STEPTRACE / TIMTRACE / BRDBG / WATERDBG /
 * TVPP ...) and sh1_dms_step_trace() keep their own knobs — a harness
 * trace env never widens the default tier, and a macro never removes one.
 * The law's target is the DEFAULT verbosity output only. */
#ifndef SH1_LOG_H
#define SH1_LOG_H

#include <stdio.h>

/* the W143 verbose tier (sh1_main.c g_verbose; --verbose/-v or
 * FOGPOC_VERBOSE).  Declared extern here so every component shares the
 * ONE definition instead of re-declaring it locally. */
int sh1_log_verbose(void);

#define LOG_ERR(...)  fprintf(stderr, __VA_ARGS__)   /* ERROR: stderr, always */
#define LOG_WARN(...) fprintf(stderr, __VA_ARGS__)   /* WARN:  stderr, always */
#define LOG_INFO(...) printf(__VA_ARGS__)            /* INFO:  stdout, always */
#define LOG_DBG(...)  do { if (sh1_log_verbose()) printf(__VA_ARGS__); } while (0)

#endif /* SH1_LOG_H */
