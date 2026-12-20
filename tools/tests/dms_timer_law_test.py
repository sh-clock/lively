#!/usr/bin/env python3
"""dms_timer_law_test.py — the W118-P0 gate: the verbatim
Event_CutsceneTimerAdvance law on the DMS driver-table walk.

The engine's timer law for a cutscene driver is per-case
(src/include/maps/common/shared/Event_CutsceneTimerAdvance.h:20-42):

    if (timer < startTime) { timer = startTime; return; }   // floor clamp-up
    timer += Q12_MULT_PRECISE(g_DeltaTime, rate);
    if (timer > endTime) {
        if (clampToEnd)   timer = endTime;      // ONLY if clampToEnd
        if (autoAdvance)  StateStepIncrement();  // ONLY if autoAdvance
    }

and the state exit for an autoAdvance=FALSE row is the CONCURRENT
Event_WaitTimer (src/bodyprog/events/events_util.c:88-95). NURSE2's case
table (map7_s01_2.c:431/:435/:449/:469/:478-481/:488/:495 — the twin
map7_s02_2.c:565..630 identical):

    case 2:  (10,   0,  43, true,  true)
    case 3:  (10,  44,  59, true,  true)
    case 5:  (10,  60,  76, true,  true)
    case 7:  (10,  77, 100, true,  true)
    case 9:  (10, 101, 152, true, FALSE) + Event_WaitTimer(Q12(0.3f))
    case 11: (10, 101, 142, FALSE, true)
    case 13: (10, 101, 152, true, false)   // the terminal hold

so the timer is MONOTONE 101 -> ~104 (the wait exit) -> 142 -> 152 and
NEVER a backward jump. The pre-W118 walk always clamped + always
advanced at the cap: row 9 ran its full 5.1 s cap, row 11 was entered
at 152 and CLAMPED BACK to 142 — the camera + every DMS actor
re-playing the final ~10 frames (the audit's P0: wall 15 s timer
151.469 -> wall 16 s 150.965).

CHECKS (all must pass, on the FOGPOC_TIMTRACE per-tick trace of a
18 s NURSE2@ER04FD boot):
  1. MONOTONIC  — the timer never decreases between ticks.
  2. END VALUE  — the final timer is the ENGINE'S OWN END: case 13's
                  fade-exit (~145 — the row (10, 101, 152, true, false)
                  + Event_ScreenFadeCmd(Auto, true, false, Q12(0.25f)),
                  map7_s01_2.c:488-493: the fade's Wait-form sub-machine
                  advances the MAIN step at the fade's completion,
                  events_util.c:276-291 — the 152 cap UNREACHED; the
                  pre-W128 check demanded the 152.000 "terminal hold",
                  the pre-fade-model walk's own artifact).
  3. THE WAIT   — row 4 (the 101->152 wait-gated row) is EXITED at a
                  timer in [103, 106] (0.3 s * 10 rows/s past 101 = the
                  engine's ~104 exit — the audit's own events-row math),
                  NOT at its 152 cap (the pre-fix row-5 entry at 152).
  4. ROW 5 UNCLAMPED — the (101, 142, clampToEnd=FALSE) row is entered
                  BELOW its cap (the wait left it at ~104; the pre-fix
                  entry was 152 with the backward clamp).
  5. ROW COUNT  — every one of the 7 generated rows is visited.
  6. WALL TOTAL — the arm's "(total X s wall)" print is the law-aware
                  sum (~14.8 s of timer law; the pre-fix flat sum
                  printed 24.0 s).

usage: python3 -I dms_timer_law_test.py [BIN] [GLB] [CAMDAT]
       BIN      default /tmp/dmsfix/fog_poc (the agent's own build —
                the protocol forbids `make` in the canonical tree)
       GLB      default <e2e>/ER04FD.glb (NURSE2's authored room)
       CAMDAT   default <e2e>/camdat.json
Exit 0 PASS / 1 FAIL.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
E2E = "/home/z/my-project/riptest/e2e"
BIN = sys.argv[1] if len(sys.argv) > 1 else "/tmp/dmsfix/fog_poc"
GLB = sys.argv[2] if len(sys.argv) > 2 else os.path.join(E2E, "ER04FD.glb")
CAMDAT = sys.argv[3] if len(sys.argv) > 3 else os.path.join(E2E, "camdat.json")

DUR = "18"          # beyond the last row's 152 cap + the terminal holds
TIM_RE = re.compile(r"\[TIM\] before=([0-9.]+) tabRow=(\d+) glbRow=(\d+)")


def main():
    fails = 0

    def check(tag, ok, detail=""):
        print("[%s] %s%s" % ("PASS" if ok else "FAIL", tag,
                             (" — " + detail) if detail else ""))
        return 0 if ok else 1

    if not os.path.isfile(BIN):
        print("[FAIL] BIN missing: %s" % BIN)
        return 1
    env = dict(os.environ)
    env["FOGPOC_TIMTRACE"] = "1"
    with tempfile.TemporaryDirectory(prefix="w118p0_") as tmp:
        p = subprocess.run(
            [BIN, "--glb", GLB, "--camdat", CAMDAT, "--cutscene", "NURSE2",
             "--no-hud", "--duration", DUR],
            capture_output=True, text=True, timeout=300, env=env)
        log = (p.stdout or "") + (p.stderr or "")
        rows = [m.groups() for m in TIM_RE.finditer(log)]
        # the cursor the GLB-embed table walk uses (glbRow; tabRow stays 0)
        cursor_of = lambda r: int(r[2]) if int(r[2]) else int(r[1])

        fails += check("boot rc + trace rows", p.returncode == 0 and len(rows) > 100,
                       "rc=%d, %d [TIM] rows" % (p.returncode, len(rows)))
        if not rows:
            print(log[-2000:])
            return 1

        # 1. MONOTONIC
        bad = []
        prev = None
        for t, tr, gr in rows:
            tv = float(t)
            if prev is not None and tv < prev - 1e-9:
                bad.append((tv, prev))
            prev = tv
        fails += check("MONOTONIC timer (never a backward jump)",
                       not bad, "first regression: %s" % (bad[:1] or "none"))

        # 2. END VALUE — W128-C: THE ENGINE'S OWN END (the case-13
        # fade-exit). Case 13's body is the row (10, 101, 152, true,
        # false) + Event_ScreenFadeCmd(ScreenFadeCmd_Auto, true, false,
        # Q12(0.25f), false) (map7_s01_2.c:488-493): the fade's Wait-form
        # sub-machine advances the MAIN step at the fade's completion
        # (events_util.c:276-291) — the case ends ~0.25 s past its ~142.5
        # entry with the 152 cap UNREACHED (the pre-W118 "terminal hold
        # to 152" was the pre-fade-model walk's own artifact; the B1e
        # E2E wall — binary 21.93 s vs the reference 21.40 s — proves
        # the fade-exit timeline).
        final = float(rows[-1][0])
        fails += check("END VALUE the case-13 fade-exit (~145, the 152 cap "
                       "unreached — map7_s01_2.c:488-493)",
                       144.5 <= final <= 145.5, "final=%.3f" % final)

        # the per-row entry points (the first trace row seen at each cursor)
        entries = {}
        for r in rows:
            c = cursor_of(r)
            if c not in entries:
                entries[c] = float(r[0])
        fails += check("all 7 generated rows visited",
                       sorted(entries) == list(range(7)),
                       "rows seen: %s" % sorted(entries))

        # 3. THE WAIT — row 4 (0-indexed; the generated rows match the
        # decomp's case rows 1:1 for NURSE2) exits in [103, 106]
        r5 = entries.get(5)
        fails += check("row 4's Event_WaitTimer(0.3) exit: row 5 entered "
                       "at ~104 (NOT at the 152 cap)",
                       r5 is not None and 103.0 <= r5 <= 106.0,
                       "row 5 entry timer=%s" % r5)

        # 4. ROW 5 (101,142,clampToEnd=FALSE) entered BELOW its cap 142
        fails += check("row 5 entered below its cap (clampToEnd=FALSE row, "
                       "no backward clamp)", r5 is not None and r5 < 142.0,
                       "entry=%.3f < 142" % r5 if r5 is not None else "n/a")

        # 5. the row-5 exit -> row 6 entered in (104, 142] — running 104->142
        #    then 142->152, both below their caps until they clamp
        r6 = entries.get(6)
        # W117 fix (the primary): row 5 caps the timer AT 142.0; row 6 (the
        # 101->152 terminal row) takes over on the FIRST tick past the cap —
        # its entry is in (142, 152), one dt past 142.0 (the observed 142.172
        # on the 10/4096 row-5 rate is the engine's own handoff tick). The
        # old (104, 142] window asserted the impossible pre-cap entry.
        fails += check("row 6 (the 101->152 terminal row) entered on the "
                       "first tick past row 5's 142.0 cap — the engine's "
                       "142->152 leg",
                       r6 is not None and 142.0 < r6 < 152.0,
                       "row 6 entry timer=%s" % r6)

        # 6. the WALL TOTAL print (the law-aware sum)
        m = re.search(r"camera track active.*\(total ([0-9.]+) s wall\)", log)
        wall = float(m.group(1)) if m else None
        fails += check("WALL TOTAL ~14.8 s (the engine's timer law; the "
                       "pre-fix flat sum printed 24.0)",
                       wall is not None and 14.0 <= wall <= 15.6,
                       "wall=%s" % wall)

        # 7. the embed + driver-table lines (the W118-P1b companion: the
        #    GLB embed served — run from ANY cwd, no loose input/anim)
        fails += check("the ROOM GLB embed served (the GLB-first law)",
                       "served from the ROOM GLB embed" in log)
        fails += check("the GLB driver table attached",
                       "driver table from the ROOM GLB embed" in log)

    print("dms_timer_law_test: %s" % ("ALL PASS" if fails == 0
                                      else str(fails) + " FAIL"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
