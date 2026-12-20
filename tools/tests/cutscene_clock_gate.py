#!/usr/bin/env python3
"""cutscene_clock_gate.py — W127: THE CUTSCENE CLOCK GATE (the systemic
44-driver audit of the cutscene length/speed class).

THE OWNER'S REPORT (verbatim): "the whole cutscene length is incorrect as
well, and some play faster, some play slower... I am sure several issues
are affecting the whole cutscene system!"

THE CLOCK CHAIN this gate audits (the decomp, verbatim):
  1. THE TICK — game_main.c:129-136/292: g_DeltaTime = Q12_MULT(vCount,
     1063) (hblanks*1063>>12) = 136 Q12-units per 30 Hz tick = Q12(1/30);
     the stall cap 4 vblanks -> 273 (= 1/15 s).
  2. THE TIMER — Event_CutsceneTimerAdvance (include/maps/common/shared/
     Event_CutsceneTimerAdvance.h:17-43): the startTime floor clamp-up
     (RETURN, no advance that tick), timer += Q12_MULT_PRECISE(g_DeltaTime,
     rate), the endTime cap (clampToEnd), autoAdvance -> StateStepIncrement.
     rate = Q12 playback frames PER SECOND (Q12(10.0) = 10 units/s) — the
     DMS timeline unit is ONE playback frame (the natural rate 30/s), so
     a 100-unit span at rate 10 is 10 s of wall time.
  3. THE OTHER STATE EXITS — Event_WaitTimer (events_util.c:88-95: the
     g_DeltaTimeRaw accumulator + the strict <), Event_DisplayMapMsgWithAudio
     (events_util.c:564-576: the step BLOCKS per message page; each page
     Finish fires the next audioCmds[] XA; SelectEntry0 advances — the
     page hold is the ~J0(n) display timer, map_msg.c:155-187),
     Event_ScreenFadeCmd (events_util.c:215-291), the AUDIO gates
     (Sd_AudioStreamingCheck — NURSE2 case 14, map7_s01_2.c:500: the step
     holds while the CD-XA dialogue streams), and THE JUMPS
     (SysWork_StateStepSet — NURSE2 case 16 -> 19, map7_s01_2.c:512: the
     case graphs are NOT linear step+1).
  4. THE END — SysWork_StateStepReset -> NO_VALUE -> the switch's DEFAULT
     clause (game.h:506-514); the timeline end is the LAST timer row's cap
     == the DMS totalFrames - 1 (the A1-F1 law — the engine's own exit:
     map0_s00_2.c:162's Q12(72.0) on OPEN's 73 frames; CAFE's last row
     caps at 308 = 309 - 1).

LAYER A (all 44 drivers, the data audit — the JSON is NEVER trusted alone:
a from-scratch regex sweep of the 51 decomp driver functions re-derives
every jump/gate site):
  A1  every SysWork_StateStepSet(0,N)/Event_SysStateStepSet(false,N) MAIN-
      step site is a stepSet row in tools/driver_semantics.json with the
      exact (step, target) + the condition class + the verbatim guard;
  A2  every Sd_AudioStreamingCheck() site is an audioGates row with the
      exact class (none/playing);
  A3  the reference walk (the engine's own state-machine law re-implemented
      here — the timer law verbatim, the waits, the fades, the message ~J
      holds + the audioCmd fires, the audio gates, the JUMP law, the END)
      TERMINATES and reaches the DEFAULT clause for every driver with
      extracted rows;
  A4  the A1-F1 timeline law: the engine's LAST TIMELINE WRITE (the last
      timer row's cap OR the direct g_Cutscene_Timer=Q12(x) case-body
      write — GARAGE1 case 27's 122.0f covering the trailing single-frame
      hold segment, map5_s03_2.c:464-505) == the DMS file's totalFrames - 1
      (read from sh1_assets/ANIM_FULL/<NAME>.DMS), with the documented
      TRUNCATION class pinned (DWSTWY/HSPTL6/ENDAB — the game's own data
      ends the timeline below the file end, PINNED_TF_TRUNCATION below);
  A5  the timer coverage: the walk's final timer == the ENGINE'S OWN END —
      the last write's value when the walk's last row-carrying step is
      exited by the timer row's own law, or the pinned EARLY-EXIT value
      when a CONCURRENT gate (the fade/msg/wait that shares the last row's
      case body, Event_ScreenFadeCmd's Wait-form advancing the MAIN step at
      the fade's completion, events_util.c:276-291 + game.h:448-458) ends
      the case first (NURSE2 case 13: the 0.25 s fade exits at 144.67, the
      152 cap unreached — PINNED_ENGINE_END below) — and the wall
      accounting closes: wall == sum(timer legs) + sum(gate holds) + the
      documented nominal class (every second attributed);
  A6  the JUMP topology: at every UNCONDITIONAL in-case jump row the
      reference walk's next step == the target (the skipped cases are
      NEVER visited).

LAYER B (the binary E2E — the locally staged embeds):
  B1  NURSE2@ER04FD: the steptrace shows steps 17/18 NEVER visited (the
      16 -> 19 jump), step 14's audio gate holding >= 5 s with the staged
      9.233 s 4662 payload (the line plays OUT — the W103/W124 "Lisa cut
      2.195 s early" closure), and the walk's END wall within tolerance
      of the reference model;
  B2  NURSE2 no-payload boot (the riptest/e2e corpus): the gate passes
      immediately (no staged line = no stream) and the walk still ends;
  B3  the W120-A1/W103-A tick-class re-proof: a copy of the room GLB with
      the WHOLE SH1X.audio block stripped (the silent-room class) still
      walks (>= 100 steptrace lines — the cutsceneTick = dms.buf != NULL
      law, sh1_main.c:6280; the dump's !g_dumpTick loop law, sh1_audio.c:
      3076-3077 — the "PARK-on-ER03FD 0 vs 8623 lines" class).

usage: python3 -I cutscene_clock_gate.py [BIN] [ER04FD.glb] [camdat.json]
Exit 0 PASS / 1 FAIL.
"""
import json
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
# W128-C: the decomp root — the default resolution walks the KNOWN roots
# in order (the sandbox stages the decomp at /home/z/my-project/repos/decomp;
# the pre-W128 default pointed at a single nonexistent path, so the A1/A2
# fresh sweeps found 0 sites and every comparison degenerated to drift).
def _default_decomp():
    for p in (os.path.join(os.path.dirname(ROOT), "silent-hill-decomp"),
              "/home/z/my-project/repos/decomp",
              "/home/z/my-project/repos/silent-hill-decomp"):
        if os.path.isdir(os.path.join(p, "src", "maps")):
            return p
    return os.path.join(os.path.dirname(ROOT), "silent-hill-decomp")
DECOMP = os.environ.get("SH1_DECOMP", _default_decomp())
RIP = os.environ.get("SH1_RIP", "/home/z/my-project/sh1_assets")
BIN = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "fog_poc")
E2E = sys.argv[2] if len(sys.argv) > 2 else \
    "/home/z/my-project/riptest/e2e/ER04FD.glb"
CAMDAT = sys.argv[3] if len(sys.argv) > 3 else \
    "/home/z/my-project/riptest/e2e/camdat.json"

SEM = os.path.join(ROOT, "tools", "driver_semantics.json")
CUT_TABLE = os.path.join(ROOT, "tools", "room_cutscene_table.json")
VOICES = os.path.join(ROOT, "tools", "chara_voice_table.json")

DT = 1.0 / 30.0          # the engine tick (game_main.c's 136-Q12-unit tick)

# ------------------------------------------------------ the fresh sweep --
STEP_SET_RE = re.compile(
    r"\b(?:SysWork_StateStepSet|Event_SysStateStepSet)\("
    r"\s*(\w+)\s*,\s*([^,)]+?)\s*\)")
AUDIO_RE = re.compile(
    r"Sd_AudioStreamingCheck\(\)\s*([=!])=\s*(AudioStreamingState_\w+)")
SWITCH_RE = re.compile(r"\bswitch\s*\((.+?)\)")
CASE_RE = re.compile(r"(?:case\s+([-\w]+)|default)\s*:")
STATE_STEP_RE = re.compile(r"^g_SysWork\.sysStateSteps\[\d+\]$")


def find_function(text, fname):
    pat = re.compile(r"^void\s+%s\s*\(" % re.escape(fname))
    lines = text.splitlines()
    for i, ln in enumerate(lines):
        if pat.match(ln):
            depth, started, body = 0, False, []
            for j in range(i, len(lines)):
                for ch in lines[j]:
                    if ch == "{":
                        depth += 1
                        started = True
                    elif ch == "}":
                        depth -= 1
                if started:
                    body.append((j + 1, lines[j]))
                if started and depth <= 0 and j > i:
                    return body
            return body
    return None


def parse_enums(text):
    out = {}
    s = re.sub(r"//.*", "", text)
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    for m in re.finditer(r"typedef\s+enum[^{]*\{(.*?)\}", s, re.S):
        nv = 0
        for ent in m.group(1).split(","):
            ent = ent.strip()
            if not ent:
                continue
            mm = re.match(r"^(\w+)\s*=\s*(.+)$", ent, re.S)
            if not mm:
                if re.match(r"^\w+$", ent):
                    out[ent] = nv
                    nv += 1
                continue
            try:
                v = eval(mm.group(2).replace("f", ""), {}, out)
            except Exception:
                continue
            out[mm.group(1)] = v
            nv = v + 1
    return out


def sweep_sites(text, fn, enums):
    """a from-scratch walk of one driver fn: [(lineno, line, case)] on the
    INNERMOST switch over g_SysWork.sysStateSteps[n] (the same attribution
    law gen_driver_semantics.py documents — re-implemented here so the
    gate's derivation is independent of the tool it audits)."""
    body = find_function(text, fn)
    if body is None:
        return None
    depth, stack, pending = 0, [], None
    out = []
    for lineno, raw in body:
        line = raw.strip()
        opens, closes = line.count("{"), line.count("}")
        m = SWITCH_RE.search(line)
        if m and pending is None:
            pending = m.group(1).strip()
        if pending is not None and opens:
            stack.append([pending, None, depth + 1])
            pending = None
        labels = list(CASE_RE.finditer(line))
        if labels and stack:
            tok = labels[-1].group(1)
            if tok is None:
                stack[-1][1] = -1
            else:
                try:
                    stack[-1][1] = int(tok, 0)
                except ValueError:
                    stack[-1][1] = enums.get(tok, -3)
        cur = None
        for e in stack:
            if STATE_STEP_RE.match(e[0]):
                cur = e[1]
        out.append((lineno, line, cur))
        depth += opens - closes
        while stack and depth < stack[-1][2]:
            stack.pop()
    return out


def fresh_sweep(decomp, cut_table):
    """the independent decomp sweep: {(dms): [(step, target, cond, guard),
    ...]} for the stepSet sites + {(dms): [(step, cls)]} for the gates.
    W128-C: a table row's driverSteps[] (the interleaved fn chains — one
    fn driving TWO DMS files) filters the sites the same way the extractor
    filters its rows: a site at a case outside the entry's ranges belongs
    to the OTHER file (func_800E787C's case-18 site is ENDAB's, not
    ENDAA's — map7_s03_3.c:7430's ENDAB-timeline law)."""

    def _in(dsteps, case):
        if not dsteps or case is None or case < 0:
            return True          # pre-switch guards + the default clause
        return any(lo <= case <= hi for lo, hi in dsteps)

    jumps, gates = {}, {}
    for okey, rows in cut_table["overlays"].items():
        for row in rows:
            base = row["dms"][:-4]
            dsteps = row.get("driverSteps")
            last_file = None
            for part in re.split(r"\s*\+\s*", row.get("driver") or ""):
                m = re.match(r"^([\w.]+):([\w]+)$", part.strip())
                if not m and last_file and re.match(r"^[\w]+$",
                                                     part.strip()):
                    m = re.match(r"^([\w.]+):([\w]+)$",
                                 "%s:%s" % (last_file, part.strip()))
                if not m:
                    continue
                fname, fn = m.group(1), m.group(2)
                last_file = fname
                p = os.path.join(decomp, "src", "maps", okey.lower(), fname)
                if not os.path.isfile(p):
                    continue
                text = open(p).read()
                enums = parse_enums(text)
                for lineno, line, case in sweep_sites(text, fn, enums) or []:
                    ms = STEP_SET_RE.search(line)
                    if ms and ms.group(1) in ("0", "false") and \
                            _in(dsteps, case):
                        tgt = ms.group(2).strip()
                        try:
                            target = int(tgt, 0)
                        except ValueError:
                            target = -1 if tgt == "NO_VALUE" \
                                     else enums.get(tgt)
                        jumps.setdefault(base, []).append(
                            (case if case is not None else -2,
                             target, lineno, fname))
                    ma = AUDIO_RE.search(line)
                    if ma and case is not None and _in(dsteps, case):
                        gates.setdefault(base, []).append(
                            (case, ma.group(1) + "=", ma.group(2),
                             lineno, fname))
    return jumps, gates


# ------------------------------------------------ the reference walk --
def dms_total_frames(path):
    """the DMS header's totalFrames (the last segment end, the same parse
    the engine's Dms_HeaderFixOffsets walks)."""
    if not os.path.isfile(path):
        return None
    b = open(path, "rb").read()
    if len(b) < 0x2C or b[0x20:0x24] != b"%CAM":
        return None
    segN = b[2]
    segOff = struct.unpack_from("<I", b, 8)[0]
    total = 0
    for i in range(segN):
        s, c = struct.unpack_from("<hh", b, segOff + 4 * i)
        if s + c > total:
            total = s + c
    return total


def j0_seconds(page):
    """the ~J0(x.y) display seconds of one message page (the engine's
    mapMsgTimer arm, text_draw.c:802-841)."""
    m = re.search(r"~J0\(([\d.]+)\)", page or "")
    return float(m.group(1)) if m else 0.0


def reference_walk(entry, durs):
    """the engine's own state-machine law, re-implemented PER TICK (the C
    walk's independent twin — sh1_dms_sem_walk's law: the timer law
    VERBATIM, the concurrent case-body gates, the audio gates, the JUMP
    law, the END). W128-C: THE FN GROUP HAND-OFF — the multi-function
    drivers (AQRM 2 / LAST5 2 / PARK 4 fns on one DMS) share ONE
    g_SysWork.stateStep counter; the first fn group's past-the-last-step
    walk is NOT the cutscene END — the switch's DEFAULT clause advanced
    D_800F4805 to the next driver fn whose OWN case 0 runs on the SAME
    counter (SysWork_StateStepSet zeroes the sub-steps at a fn boundary,
    game.h:476-503). The LAST group's END is the cutscene END. The
    interleaved-fn entries (ENDAA/ENDAB, ENDBA/ENDBB, AMUSE2/AMUSE2B)
    carry driverSteps/startStep: one fn driving TWO DMS files, the entry
    starts at its own first attributed case (the counter is NOT reset at
    a mid-fn DMS swap). Returns a dict:
      steps: the visit sequence; wall: s; timer: the final DMS units;
      legs: s (the timer-row ticks); holds: s (the message pages +
      waits + fades + audio-gate holds); nominal: s (the documented
      rowless/never-stall class); ended: bool.
    THE ACCOUNTING LAW: every tick is attributed EXACTLY ONE bucket — a
    tick at a step with a RUNNING timer row is a LEG (the DMS timeline
    advancing, Event_CutsceneTimerAdvance.h:20-42 — the concurrent gates
    ride the same tick, NURSE2 case 9's WaitTimer,
    map7_s01_2.c:478-481); a tick at a gate-only step is a HOLD; the
    never-stall approximations + the rowless steps are NOMINAL.
    """
    # the row tables, keyed (fnGroup, step) — the fn groups own SEPARATE
    # switch graphs (fn1's row at step N is NOT fn2's row at step N)
    def _keyed(rs):
        return {(r.get("fnGroup", 0), r["step"]): r for r in rs}
    timers = _keyed(entry.get("timerSteps", []))
    waits = _keyed(entry.get("waits", []))
    fades = _keyed(entry.get("fades", []))
    msgs = _keyed(entry.get("msgs", []))
    awaits = _keyed(entry.get("awaitAnims", []))
    tsets = _keyed(entry.get("timerSets", []))
    agates = {(g.get("fnGroup", 0), g["step"]): g.get("class")
              for g in entry.get("audioGates", [])}
    inc = set((s.get("fnGroup", 0), s["step"])
              for s in entry.get("stepInc", []))
    inc_gated = set((s.get("fnGroup", 0), s["step"])
                    for s in entry.get("stepInc", []) if s.get("gated"))
    resets = set((s.get("fnGroup", 0), s["step"])
                 for s in entry.get("stepReset", []))
    crosses = set((r.get("fnGroup", 0), r["step"])
                  for r in entry.get("crossfades", []))
    jumps = {}
    for j in entry.get("stepSet", []):
        if j.get("cond") == "unconditional" and j["step"] >= 0:
            jumps[(j.get("fnGroup", 0), j["step"])] = j["target"]
    sfxs = {}
    for s in entry.get("sfxCalls", []):
        sfxs.setdefault((s.get("fnGroup", 0), s["step"]), []).append(s)
    groups = entry.get("fnGroups") or [{"fn": "?"}]
    ng = len(groups)
    # W128-C: TWO row sets, mirroring the C loader's own pair —
    #  ALLPAIRS: the semMaxStep source (sh1_dms.c:1681-1734 — the max
    #   step over EVERY row kind + the jump targets + the resets).
    #  GATE_ROWS: the C walk's (f) anyRow source (sh1_dms.c:2822-2852 —
    #   msgs/timers/waits/fades/awaits/timerSets/sfx/charaStates/spawns
    #   + the audio gates + the crossfades). NO stepSet rows (a step whose
    #   ONLY rows are the CONDITIONAL sets — CAFE's case 12
    #   `if (g_Cutscene_Timer == Q12(48.0f) && D_800DE251 == 2)
    #   SysWork_StateStepSet(0, 13)` (map0_s01_events.c:240), UFO5's
    #   case 10 savegame pair (map6_s02_2.c:510-516) — is ROWLESS to the
    #   (f): the guarded conditions are not headless-replayable, the
    #   never-stall nominal owns the advance) and NO stepInc rows (the
    #   fall-through + the gated forms own those steps).
    _cs = set((c.get("fnGroup", 0), c["step"])
              for c in entry.get("charaStates", []))
    _sp = set((s.get("fnGroup", 0), s["step"])
              for s in entry.get("spawns", []))
    allpairs = set(timers) | set(waits) | set(fades) | set(msgs) | \
        set(awaits) | set(tsets) | set(agates) | inc | inc_gated | \
        resets | set(jumps) | set(sfxs) | _cs | _sp
    gate_rows = set(timers) | set(waits) | set(fades) | set(msgs) | \
        set(awaits) | set(tsets) | set(agates) | set(crosses) | \
        set(sfxs) | _cs | _sp
    # the jump targets count into the group's bound (the C loader's law)
    for j in entry.get("stepSet", []):
        if j.get("cond") == "unconditional" and j["step"] >= 0:
            allpairs.add((j.get("fnGroup", 0), j["target"]))
    max_step = [0] * ng
    for g, s in allpairs:
        if 0 <= g < ng and s > max_step[g]:
            max_step[g] = s
    if not entry.get("stepReset"):
        for g in range(ng - 1):
            if not max_step[g + 1]:
                max_step[g + 1] = max_step[g]
    global_max = max(max_step) if max_step else 0
    if not (timers or waits or fades or msgs or inc):
        return None     # the no-rows class (the fallback walk)
    start = entry.get("startStep", 0)

    def _out(ended, loop=None):
        return {"steps": seq, "wall": wall, "timer": timer, "legs": legs,
                "holds": holds, "nominal": nominal, "ended": ended,
                "max_step": global_max, "loop": loop}

    timer = 0.0
    wall = 0.0
    legs = holds = nominal = 0.0
    fn = 0
    step = start
    seq = []
    entered = set()
    audio_idx = 0
    xa_end = -1.0        # the active dialogue line's natural end (wall s)
    fired_sfx = set()
    # the message display state (the engine's Gfx_MapMsg_Draw statics)
    disp = None
    # the per-step accumulators (the engine's sysStateStepData[1] — reset
    # at every step change)
    wait_acc = fade_acc = cross_acc = hold_acc = 0.0
    visits = {}

    def fire(id_):
        nonlocal xa_end
        d = durs.get(id_, 0.0)
        if d > 0.0:
            xa_end = wall + d

    def zero_accs():
        nonlocal wait_acc, fade_acc, cross_acc, hold_acc
        wait_acc = fade_acc = cross_acc = hold_acc = 0.0

    for _ in range(200000):
        seq.append(step)
        # THE TERMINAL CHECK + THE FN GROUP HAND-OFF (W128-C): the step
        # past the CURRENT group's last known case hands off to the NEXT
        # group's case 0 (the engine's own D_800F4805++ boot chain);
        # the LAST group's END is the cutscene END (SysWork_StateStepReset
        # -> NO_VALUE -> the switch's DEFAULT clause, game.h:506-514).
        # W128-C: the stepReset rows are NOT an entry-refusal — the reset
        # is INSIDE the case body (UFO5's case 11: Event_WaitTimer(2.5)
        # THEN `if (sysStateSteps[0] != 11) SysWork_StateStepReset()`,
        # map6_s02_2.c:520-526 — the wait's expiry tick advances the
        # counter THEN the guarded reset fires on the SAME tick): a
        # reset step runs its gates and its EXIT is the reset (the
        # advance sites route through _adv(): step+1 normally, -1 =
        # NO_VALUE at a reset step). Only step < 0 (the NO_VALUE form)
        # and the past-the-group's-last-step form terminate HERE.
        if step < 0 or step > max_step[fn]:
            if fn + 1 < ng:
                nominal += DT          # the boot's own hand-off tick
                fn += 1
                step = 0              # the fn boundary resets the counter
                entered = set()
                disp = None
                audio_idx = 0
                zero_accs()
                continue
            return _out(True)
        visits[(fn, step)] = visits.get((fn, step), 0) + 1
        if visits[(fn, step)] > 30000:
            # a stuck hold (no gate ever fires) — the honest halt
            return _out(False, step)
        entered.add((fn, step))

        def _adv():
            """the step's exit — the reset law: a stepReset row makes the
            completion a SysWork_StateStepReset (NO_VALUE = -1 -> the
            # terminal check's own hand-off/END branch on the next tick)
            instead of the plain increment."""
            nonlocal step
            step = -1 if (fn, step) in resets else step + 1

        # the entry one-shots: the direct timer writes (W127/F11 —
        # g_Cutscene_Timer = Q12(x) BEFORE any gate reads it) + the XA
        # sfxCalls at their steps (SD_Call(19) = the stop)
        ts = tsets.get((fn, step))
        if ts is not None:
            timer = (ts.get("valueQ12") or 0) / 4096.0
        for s in sfxs.get((fn, step), []):
            if (fn, step) in fired_sfx:
                continue
            fired_sfx.add((fn, step))
            if s.get("sfxId", 0) == 19:
                xa_end = -1.0
            elif s.get("sfxId", 0) >= 4096:
                fire(s["sfxId"])
        # THE JUMP LAW (the unconditional in-case StateStepSet rows)
        if (fn, step) in jumps:
            wall += DT          # the engine's tick ends at the case break
            nominal += DT       # the jump case's own tick (attributed)
            step = jumps[(fn, step)]
            zero_accs()
            continue
        # the immediate fall-through (the un-GATED stepInc markers only)
        if (fn, step) in inc and (fn, step) not in inc_gated and \
                (fn, step) not in agates:
            step += 1
            continue
        # ---- one tick at this step: the case body's gates, in order ----
        wall += DT
        t = timers.get((fn, step))
        m = msgs.get((fn, step))
        # W128-C: THE ONE-BUCKET LAW — every tick is attributed EXACTLY
        # ONE bucket, decided ONCE at the tick's top (the old form added
        # legs at (a) AND at (b) for the same msg-display tick — the
        # accounting drifted by whole seconds). A timer row's tick is a
        # LEG (the DMS timeline — advancing or capped); an await-anim
        # step's tick is NOMINAL (the never-stall approximation); a
        # msg/wait/fade/audio-gate/crossfade tick is a HOLD; a rowless
        # step's tick is NOMINAL.
        if t is not None:
            legs += DT
        elif awaits.get((fn, step)) is not None:
            nominal += DT
        elif ((m and m.get("pages")) or (fn, step) in waits or
              (fn, step) in fades or (fn, step) in agates or
              (fn, step) in crosses):
            holds += DT
        else:
            nominal += DT
        # THE PLAIN END MARKER: a reset step with NO gate rows — the
        # engine's case body is the bare SysWork_StateStepReset (the
        # FIRST tick runs it: the walk ends on this very tick)
        if (fn, step) in resets and (fn, step) not in gate_rows:
            step = -1              # NO_VALUE -> the default clause
            zero_accs()
            continue
        # (a) the MESSAGE (Event_DisplayMapMsgWithAudio — the step blocks
        # per page: each page Finish fires the next audioCmd, the ~E page's
        # SelectEntry0 advances; a ~J-less page never arms the display
        # timer — the W103-A 1.0 s input-gated class)
        if m and m.get("pages"):
            pages = m["pages"]
            if disp is None or disp["row"] is not m:
                j0 = j0_seconds(pages[0])
                disp = {"row": m, "page": 0,
                        "left": (j0 if j0 > 0 else 1.0) + 2 * DT}
                cmds = m.get("audioCmds") or []
                if audio_idx < len(cmds):
                    fire(cmds[audio_idx])
                    audio_idx += 1
                continue                # the init tick (A2-F5)
            disp["left"] -= DT
            if disp["left"] <= 0:
                disp["page"] += 1
                if disp["page"] < len(pages):
                    pg = pages[disp["page"]]
                    j0 = j0_seconds(pg)
                    disp["left"] = (j0 if j0 > 0 else 1.0) + 2 * DT
                    cmds = m.get("audioCmds") or []
                    if audio_idx < len(cmds):
                        fire(cmds[audio_idx])
                        audio_idx += 1
                    continue
                disp = None            # SelectEntry0 — the step ends
                _adv()
                zero_accs()
                continue
            # the message still displaying: the timer runs CONCURRENTLY
        # (b) the TIMER — the VERBATIM Event_CutsceneTimerAdvance law
        # (Event_CutsceneTimerAdvance.h:20-42). W128-C: the row's tick is
        # a LEG and the OTHER gates run CONCURRENTLY on the same tick
        # (map7_s01_2.c:478-481 — case 9's timer row + Event_WaitTimer):
        # the autoAdvance exit falls through to them, the non-auto row
        # falls through too.
        if t:
            rate = (t["rateQ12"] or 0) / 4096.0
            frm = (t["fromQ12"] or 0) / 4096.0
            cap = (t["capQ12"] if t["capQ12"] is not None else 0) / 4096.0
            if timer < frm:
                timer = frm                 # the floor clamp-up: no adv
            elif rate > 0:
                timer += min(rate * DT, max(0.0, cap - timer))
            if timer >= cap - 1e-9 and t.get("autoAdvance"):
                _adv()
                zero_accs()
                continue
        # (b2) the CAPPED NON-AUTO row with no other gate: the engine's
        # await-anim class — the walk's nominal 1.0 s hold (the C walk's
        # (b2), documented)
        if t and not t.get("autoAdvance") and timer >= \
                (t["capQ12"] if t["capQ12"] is not None else 0) / 4096.0 - \
                1e-9 and not (m and m.get("pages")) and \
                (fn, step) not in waits and (fn, step) not in fades and \
                (fn, step) not in agates and (fn, step) not in awaits:
            hold_acc += DT
            if hold_acc >= 1.0:
                hold_acc = 0.0
                _adv()
                zero_accs()
                continue
        # (b3) the AWAIT-ANIM gate (W127/F8): the headless model carries
        # no chara playback — the never-stall nominal 1.0 s hold (the C
        # walk's pb<0 law, the documented approximation)
        aw = awaits.get((fn, step))
        if aw is not None:
            hold_acc += DT
            if hold_acc >= 1.0:
                hold_acc = 0.0
                _adv()
                zero_accs()
                continue
        # (c) the WAIT (Event_WaitTimer — the accumulator + the strict
        # > test, events_util.c:88-95)
        w = waits.get((fn, step))
        if w is not None:
            wait_acc += DT
            secs = w.get("secondsF")
            if secs is None:
                secs = (w.get("seconds") or 0) / 4096.0
            if wait_acc > secs:
                _adv()
                zero_accs()
                continue
            continue
        # (d) the FADE (Event_ScreenFadeCmd — the timestep is the duration).
        # W128-C: THE TIMER-GUARDED FADE — a fade row carrying timerGuardQ12
        # arms only once the timeline passes the guard (ENDC case 12,
        # map7_s03_3.c:7966-7969: the engine runs the 124->400 row for
        # ~11.7 s of timeline BEFORE the 0.3 s fade arms past Q12(375.0f)
        # — the pre-W128 walk fired the fade at the case's first tick and
        # cut 117 frames of the ending's timeline).
        f = fades.get((fn, step))
        if f is not None and (
                f.get("timerGuardQ12") is None or
                int(round(timer * 4096.0)) > f["timerGuardQ12"]):
            fade_acc += DT
            secs = f.get("fadeTimestepF")
            if secs is None:
                secs = (f.get("fadeTimestepQ12") or 0) / 4096.0
            if fade_acc >= secs:
                _adv()
                zero_accs()
                continue
            continue
        # (d2) the AUDIO GATE (Sd_AudioStreamingCheck's class pair)
        ag = agates.get((fn, step))
        if ag is not None:
            if ag == "none":               # hold while a line streams
                if wall < xa_end - 1e-9:
                    continue
                _adv()
                zero_accs()
                continue
            # "playing": the wait-for-start — the PoC's synchronous fire
            # resolves on the fire's own next tick; the never-stall form
            # (a data-only fire never streams) holds a nominal 1.0 s
            if xa_end > wall - 2.0:
                _adv()
                zero_accs()
                continue
            hold_acc += DT
            if hold_acc >= 1.0:
                hold_acc = 0.0
                _adv()
                zero_accs()
            continue
        # (e) the CROSSFADE (Bgm_CrossfadeToTrack's 3-case sub-machine —
        # the MAIN step advances at its case 3, ~4 ticks)
        if (fn, step) in crosses:
            cross_acc += DT
            if cross_acc >= 4.0 / 30.0:
                _adv()
                zero_accs()
                continue
        # (f) the ROWLESS step — the nominal 1.0 s class (documentated);
        # W128-C: the row test is the C walk's own anyRow law (gate_rows:
        # NO stepSet/stepInc/stepReset rows — CAFE's case 12 conditional
        # jump and UFO5's case 10 savegame pair are ROWLESS to this walk,
        # the never-stall nominal owns the advance; the C walk's (f)
        # carries the identical list, sh1_dms.c:2822-2852)
        if (fn, step) not in gate_rows:
            hold_acc += DT
            if hold_acc >= 1.0:
                hold_acc = 0.0
                _adv()
                zero_accs()
            continue
        # a row exists but no gate completed this tick — the step HOLDS
        # (the engine's steady state: the case runs its per-tick effects)
        continue
    return _out(False)


def load_durations():
    """tools/chara_voice_table.json -> {sfxId: seconds} (the XA line
    lengths; absent -> {} — the gate degrades to the no-payload law)."""
    if not os.path.isfile(VOICES):
        return {}
    t = json.load(open(VOICES))
    out = {}
    for ch in t.get("charas", {}).values():
        for r in ch.get("lines", []):
            out[r["sfxId"]] = r.get("durationSec", 0.0) or 0.0
    return out


# ------------------------------------------------------------ the gate --
def main():
    fails = 0

    def check(tag, ok, detail=""):
        print("[%s] %-58s%s" % ("PASS" if ok else "FAIL", tag,
                                (" — " + detail) if detail else ""))
        return 0 if ok else 1

    if not os.path.isfile(SEM):
        print("[FAIL] %s missing (run tools/gen_driver_semantics.py)" % SEM)
        return 1
    sem = json.load(open(SEM))
    drivers = sem.get("drivers", {})
    cut_table = json.load(open(CUT_TABLE))
    durs = load_durations()

    # ---------------- LAYER A: the fresh decomp sweep vs the JSON -----
    fjumps, fgates = fresh_sweep(DECOMP, cut_table)
    a1 = a2 = a2b = 0
    for base in sorted(drivers):
        rows = drivers[base].get("stepSet", [])
        got = sorted((r["step"], r["target"]) for r in rows)
        want = sorted((s, t) for s, t, _ln, _f in fjumps.get(base, []))
        if got != want:
            print("[FAIL] A1 %-8s stepSet drift: JSON %s vs decomp %s"
                  % (base, got, want))
            a1 += 1
    for base in sorted(drivers):
        rows = drivers[base].get("audioGates", [])
        got = sorted((r["step"], r["cmp"], r["state"]) for r in rows)
        want = sorted((s, op, st) for s, op, st, _ln, _f in
                      fgates.get(base, []))
        if got != want:
            print("[FAIL] A2 %-8s audioGate drift: JSON %s vs decomp %s"
                  % (base, got, want))
            a2 += 1
        # A2b: the CLASS law (the walk's none/playing pair) against the
        # pinned corpus table — every gate read in the decomp by hand:
        #   NURSE2 14 none    (map7_s01_2.c:500 `!= None` break-form)
        #   AMUSE2/2B 43 none (map6_s04_2.c:3012 `== None` inside)
        #   ENDAA/AB 13 none (map7_s03_3.c:7366 `== None` inside)
        #   LAST3 31 none     (:6319 `!= XaPlaying` inside)
        #   LAST3 36 none     (:6359 `== None` inside)
        #   LAST12 17/18 playing (:5974/:5983 `== XaPlaying` inside)
        #   LAST3 32 playing  (:6326 `!= XaPlaying` break-form, advance)
        want_cls = PINNED_GATE_CLASSES.get(base, set())
        got_cls = set((r["step"], r["class"]) for r in rows)
        if got_cls != want_cls:
            print("[FAIL] A2b %-8s class drift: JSON %s vs the pinned %s"
                  % (base, sorted(got_cls), sorted(want_cls)))
            a2b += 1
    fails += check("A1 every decomp StateStepSet site is a stepSet row "
                   "(the fresh sweep, %d sites)" % sum(len(v) for v in
                                                       fjumps.values()),
                   a1 == 0, "%d drifting drivers" % a1)
    fails += check("A2 every Sd_AudioStreamingCheck site is an audioGate "
                   "row (%d sites) with the pinned class law",
                   a2 == 0 and a2b == 0,
                   "%d raw drift + %d class drift" % (a2, a2b))

    # ---------------- LAYER A: the 44-driver reference walk table ------
    print("\n%-8s %5s %6s %4s %4s %4s %8s %8s %8s %8s  %s" %
          ("DMS", "frms", "lastCp", "jmp", "ag", "END", "timer s",
           "legs s", "holds s", "noml s", "verdict"))
    a3 = a4 = a5 = a6 = 0
    walkrefs = {}
    for base in sorted(drivers):
        entry = drivers[base]
        dpath = os.path.join(RIP, "ANIM_FULL", base + ".DMS")
        if not os.path.isfile(dpath):
            dpath = os.path.join(ROOT, "input", "anim", base + ".DMS")
        tf = dms_total_frames(dpath)
        ref = reference_walk(entry, durs)
        caps = [t["capQ12"] for t in entry.get("timerSteps", [])]
        last_cap = (max(caps) / 4096.0) if caps else None
        nj = sum(1 for j in entry.get("stepSet", [])
                 if j.get("cond") == "unconditional" and j["step"] >= 0)
        ng = len(entry.get("audioGates", []))
        if ref is None:
            print("%-8s %5s %6s %4d %4d %4s %8s %8s %8s %8s  %s" %
                  (base, tf if tf else "?", last_cap if last_cap else "-",
                   nj, ng, "-    ", "-", "-", "-", "-",
                   "NO extracted rows (the fallback walk — the documented "
                   "class)" if not entry.get("timerSteps") else
                   "EMPTY schedule"))
            continue
        walkrefs[base] = ref
        # A4: the A1-F1 timeline law (the drivers with extracted rows) —
        # W128-C: the ENGINE'S OWN EXIT is the LAST TIMELINE WRITE, not
        # the last row cap alone: the direct g_Cutscene_Timer=Q12(x)
        # case-body writes ride the same audit (GARAGE1 case 27's 122.0f
        # walks the trailing single-frame HOLD segment past the last
        # animated frame — the engine's own "the last write covers the
        # file end" form). The three drivers whose own data ends the
        # timeline BELOW the file end are the pinned TRUNCATION class.
        writes = [t["capQ12"] for t in entry.get("timerSteps", [])] + \
            [t.get("valueQ12", 0) for t in entry.get("timerSets", [])
             if t.get("valueQ12", 0) >= 0]
        last_write = (max(writes) / 4096.0) if writes else None
        ok4 = last_write is not None and tf is not None and (
            abs(last_write - (tf - 1)) < 1e-9 or
            (base in PINNED_TF_TRUNCATION and
             abs(last_write - PINNED_TF_TRUNCATION[base]) < 1e-9))
        if entry.get("timerSteps") and not ok4:
            a4 += 1
        # A5: the timer coverage (the ENGINE'S OWN END) + the wall
        # accounting. W128-C: the coverage half is NOT "== the last cap"
        # — a CONCURRENT gate sharing the last row's case body (the fade's
        # Wait form advancing the MAIN step at the fade's completion,
        # events_util.c:276-291 + game.h:448-458 — SysWork_StateStep-
        # Increment(0) is the reset law) ends the case BEFORE the cap:
        # NURSE2 case 13's 0.25 s fade leaves the timer at 144.67 with the
        # 152 cap unreached (the engine's own end). The pinned
        # EARLY-EXIT table freezes those ends as the regression oracle;
        # every other driver must end exactly at its last write.
        engine_end = PINNED_ENGINE_END.get(base, last_write)
        ok5 = True
        if engine_end is not None:
            ok5 = abs(ref["timer"] - engine_end) < 1e-6
        accounted = ref["legs"] + ref["holds"] + ref["nominal"]
        if abs(accounted - ref["wall"]) > 0.75:
            ok5 = False
        if entry.get("timerSteps") and not ok5:
            a5 += 1
        # A3: the termination + the END
        if not ref["ended"]:
            a3 += 1
        # A6: the jump topology (the skipped cases never visited)
        jumps_at = {j["step"]: j["target"] for j in
                    entry.get("stepSet", [])
                    if j.get("cond") == "unconditional" and j["step"] >= 0}
        ok6 = True
        for s, tgt in jumps_at.items():
            if s in ref["steps"]:
                i = ref["steps"].index(s)
                if i + 1 >= len(ref["steps"]) or \
                        ref["steps"][i + 1] != tgt:
                    ok6 = False
        if jumps_at and not ok6:
            a6 += 1
        verdict = "PASS" if (ref["ended"] and ok6) else \
                  ("LOOP@%s" % ref.get("loop") if not ref["ended"] else
                   "JUMP-DRIFT")
        print("%-8s %5s %6s %4d %4d %4s %8.2f %8.2f %8.2f %8.2f  %s" %
              (base, tf if tf is not None else "?",
               ("%.0f" % last_cap) if last_cap is not None else "-",
               nj, ng, "yes" if ref["ended"] else "NO",
               ref["timer"], ref["legs"], ref["holds"], ref["nominal"],
               verdict))
    fails += check("A3 the reference walk TERMINATES + reaches the END "
                   "(all drivers with extracted rows)", a3 == 0,
                   "%d non-terminating" % a3)
    fails += check("A4 the A1-F1 law: the engine's last timeline write == "
                   "totalFrames-1 (the truncation class pinned)",
                   a4 == 0, "%d violations" % a4)
    fails += check("A5 the wall accounting closes (legs+holds+nominal == "
                   "wall) + the walk's final timer == the ENGINE's own end "
                   "(the pinned early-exit class)", a5 == 0,
                   "%d violations" % a5)
    fails += check("A6 the JUMP topology honored (the skipped cases never "
                   "visited)", a6 == 0, "%d violations" % a6)

    # ---------------- LAYER B: the binary E2E ------------------------
    if not os.path.isfile(BIN) or not os.path.isfile(E2E):
        print("\n[SKIP] layer B (BIN %s / E2E %s missing)" %
              (BIN if os.path.isfile(BIN) else "-",
               E2E if os.path.isfile(E2E) else "-"))
        print("cutscene_clock_gate: %s" % ("ALL PASS" if fails == 0 else
                                          str(fails) + " FAIL"))
        return 1 if fails else 0

    env = dict(os.environ)
    env["FOGPOC_STEPTRACE"] = "1"
    env["FOGPOC_CUTTRACE"] = "1"

    # B1: NURSE2@ER04FD (the payload staged beside it — the nurse1e2e
    # corpus dir carries glbs_chara/BLISA.glb with the 9.233 s 4662 line)
    cwd = os.path.dirname(E2E)
    glbs_chara = "/home/z/my-project/nurse1e2e"
    run_cwd = glbs_chara if os.path.isdir(
        os.path.join(glbs_chara, "glbs_chara")) else cwd
    with tempfile.TemporaryDirectory(prefix="w127b1_") as tmp:
        wav = os.path.join(tmp, "b1.wav")
        p = subprocess.run(
            [BIN, "--glb", E2E, "--camdat", CAMDAT, "--cutscene", "NURSE2",
             "--no-hud", "--audio-dump", wav, "--audio-seconds", "30"],
            capture_output=True, text=True, timeout=600, cwd=run_cwd, env=env)
        log = (p.stdout or "") + (p.stderr or "")
        steps = [int(m.group(1)) for m in re.finditer(
            r"\[steptrace\] step=(\d+)", log)]
        # the jump: 17/18 NEVER visited
        fails += check("B1a NURSE2: steps 17/18 never visited (the 16->19 "
                       "jump, map7_s01_2.c:512)",
                       17 not in steps and 18 not in steps,
                       "17 seen: %dx, 18 seen: %dx" %
                       (steps.count(17), steps.count(18)))
        fails += check("B1b NURSE2: the 16 -> 19 transition observed",
                       16 in steps and 19 in steps and
                       steps.index(19) > steps.index(16))
        # the audio gate: step 14 holds (the line plays OUT)
        if 14 in steps:
            i14 = steps.index(14)
            i15 = steps.index(15) if 15 in steps else None
            hold = (i15 - i14) * DT if i15 is not None else 0.0
            fails += check("B1c NURSE2: step 14's audio gate holds the "
                           "4662 line out (>= 5 s with the staged payload)",
                           hold >= 5.0, "hold %.2f s" % hold)
        else:
            fails += check("B1c NURSE2: step 14 visited", False, "absent")
        # Lisa's line: never stopped early (case 18's SD_Call(19) never ran)
        fails += check("B1d NURSE2: case 18's SD_Call(19) NEVER fires "
                       "(the Lisa-line cut — the W103/W124 closure)",
                       "step 18: SD_Call" not in log)
        # the walk's END wall vs the reference
        m = re.search(r"driver walk: the DEFAULT clause — the cutscene "
                      r"END \(step (\d+)\)", log)
        ref = walkrefs.get("NURSE2")
        if m and ref:
            # count the steptrace lines up to the step-19 entry (the walk's
            # end is the step that follows 19's increment)
            i19 = steps.index(19)
            walk_end = (i19 + 2) * DT
            fails += check("B1e NURSE2: the walk's END wall == the "
                           "reference (±1.5 s)", abs(walk_end - ref["wall"]) <= 1.5,
                           "binary %.2f s vs reference %.2f s" %
                           (walk_end, ref["wall"]))

    # B2: the no-payload boot (the riptest corpus — no glbs_chara staged)
    with tempfile.TemporaryDirectory(prefix="w127b2_") as tmp:
        wav = os.path.join(tmp, "b2.wav")
        p = subprocess.run(
            [BIN, "--glb", E2E, "--camdat", CAMDAT, "--cutscene", "NURSE2",
             "--no-hud", "--audio-dump", wav, "--audio-seconds", "30"],
            capture_output=True, text=True, timeout=600, cwd=cwd, env=env)
        log = (p.stdout or "") + (p.stderr or "")
        steps = [int(m.group(1)) for m in re.finditer(
            r"\[steptrace\] step=(\d+)", log)]
        fails += check("B2 the no-payload boot: the gate passes (no staged "
                       "line = no stream) + the walk ends",
                       17 not in steps and 18 not in steps and
                       ("DEFAULT clause" in log),
                       "steps 17/18 seen: %d/%d" %
                       (steps.count(17), steps.count(18)))

    # B3: the silent-program class (the W120-A1/W103-A law): a copy of
    # the room GLB with ONLY the SH1X.audio.cutscenes block stripped (the
    # room keeps its bed/BGM/VAB — the cutscene's OWN audio program dies;
    # the W103-A E2E class) still walks (cutsceneTick = dms.buf != NULL,
    # sh1_main.c:6280; the dump's !g_dumpTick loop law, sh1_audio.c:3076-
    # 3077 — the "PARK-on-ER03FD 0 vs 8623 lines" class).
    with tempfile.TemporaryDirectory(prefix="w127b3_") as tmp:
        stripped = os.path.join(tmp, "ER04FD_nocs.glb")
        raw = open(E2E, "rb").read()
        jl = struct.unpack("<I", raw[12:16])[0]
        js = json.loads(raw[20:20 + jl])
        audio = js["scenes"][0]["extras"]["SH1X"].get("audio", {})
        audio.pop("cutscenes", None)
        jstr = json.dumps(js, separators=(",", ":")).encode("utf-8")
        jstr += b" " * ((-len(jstr)) % 4)    # the GLB 4-byte chunk padding
        bin_off = 20 + jl
        bin_b = raw[bin_off + 8:]
        total = 12 + 8 + len(jstr) + 8 + len(bin_b)
        out = struct.pack("<III", 0x46546C67, 2, total)
        out += struct.pack("<II", len(jstr), 0x4E4F534A) + jstr
        out += struct.pack("<II", len(bin_b), 0x004E4942) + bin_b
        open(stripped, "wb").write(out)
        p = subprocess.run(
            [BIN, "--glb", stripped, "--camdat", CAMDAT,
             "--cutscene", "NURSE2", "--no-hud", "--audio-dump",
             os.path.join(tmp, "b3.wav"), "--audio-seconds", "8"],
            capture_output=True, text=True, timeout=600, cwd=cwd, env=env)
        log = (p.stdout or "") + (p.stderr or "")
        n_traces = len(re.findall(r"\[steptrace\]", log))
        fails += check("B3 the silent-program class: the walk ticks without "
                       "the cutscene audio program (the W103-A law, >= 100 "
                       "lines)", n_traces >= 100,
                       "%d steptrace lines" % n_traces)

    print("\ncutscene_clock_gate: %s" % ("ALL PASS" if fails == 0
                                        else str(fails) + " FAIL"))
    return 1 if fails else 0


def classify(op, state):
    """the (op, state) pair -> the walk class (the C loader's law)."""
    if state == "AudioStreamingState_XaPlaying":
        return "playing" if op == "==" else "none"
    return "none"


# the hand-derived corpus truth (every gate site read in the decomp):
# the walk class = where the ADVANCE sits — inside the compare's block
# (fires on the compare TRUE) or after it (the break form — fires on the
# compare FALSE). This table is the pinned expectation for A2b.
# W128-C: AMUSE2B/ENDAB REMOVED — the sites the old unfiltered sweep
# double-claimed belong to the OTHER file's case ranges: the gate at
# map6_s04_2.c:3012 sits in case 43 = AMUSE2's driverSteps [0,44]
# (AMUSE2B's own ranges are [45,99] — the Fs_QueueStartRead(
# FILE_ANIM_AMUSE2B_DMS) it guards is the SWAP this case performs), and
# the gate at map7_s03_3.c:7366 sits in case 13 = ENDAA's driverSteps
# [0,16] (ENDAB's own ranges are [17,19]+[23,30]). One site, one file.
PINNED_GATE_CLASSES = {
    "NURSE2":  {(14, "none")},
    "AMUSE2":  {(43, "none")},
    "ENDAA":   {(13, "none")},
    "LAST12":  {(17, "playing"), (18, "playing")},
    "LAST3":   {(31, "none"), (32, "playing"), (36, "none")},
}

# W128-C: THE TRUNCATION CLASS — the drivers whose own decomp law ends the
# timeline BELOW totalFrames-1 (the A1-F1 law is the g_Cutscene_Timer
# class, verified site by site):
#   DWSTWY  75  — map3_s02_2.c:342/:347 are the ONLY two TimerAdvance
#                sites (caps 60 then 75, rate 12, on the overlay-local
#                D_800D1FEC) and the default clause writes NO_VALUE —
#                the engine samples frames 0..75 of the 203-frame DMS.
#   HSPTL6  150 — map7_s00_2.c:286-292 (the last row (6, 106, 150)) and
#                case 28's direct write Q12(150.0f) at :298; the default
#                clause writes NO_VALUE — frames 0..150 of the 244-frame
#                DMS.
#   ENDAB   121 — map7_s03_3.c:7530 (case 29, (10, 96, 121)) is the last
#                row inside ENDAB's driverSteps [17,19]+[23,30]; case 30
#                carries no timer law — frames 0..121 of the 142-frame
#                DMS (the interleaved fn continues into ENDAA's own
#                timeline, func_800E787C's case-31 write Q12(225.0f)).
PINNED_TF_TRUNCATION = {"DWSTWY": 75.0, "HSPTL6": 150.0, "ENDAB": 121.0}

# W128-C: THE PINNED ENGINE-END CLASS — the drivers whose own decomp law
# ends the walk's timeline BELOW the last write: the LAST timer row's case
# body carries a CONCURRENT gate that advances the MAIN step before the
# row's cap (the fade's Wait form completing — events_util.c:276-291 with
# the increment's sub-step reset, game.h:448-458; the message's
# SelectEntry0 — events_util.c:185-203/:564-576; the await-anim's
# never-stall approximation — the documented headless class). Each value
# below was hand-derived from the decomp's own last case (the row's entry
# + rate x the gate's engine duration) and is frozen here as the
# regression oracle for A5's coverage half:
PINNED_ENGINE_END = {
    # case 62: (10, 111->145, auto=F) + Event_DisplayMapMsgWithAudio(75)
    # — the msg's page display ends the case, map6_s04_2.c:3123-3127
    "AMUSE2B": 140.333333333,
    # case 40: (10, 140->165, auto=F) + Event_CharaAnimPlayToEnd(0x78)
    # — the await-anim class' documented never-stall 1.0 s hold,
    # map4_s01_2.c:592-598
    "AQSH1": 150.0,
    # case 2: (10, 0->32, auto=F) + the instant fade Q12(0.0f) — case 1's
    # 31.0 cap + one tick, map7_s01_2.c:1707-1710
    "DRIVR": 31.333333333,
    # case 3: (12, 0->75, auto=F) + the 1.0 s fade — case 2's 60.0 cap +
    # 31 ticks at rate 12, map3_s02_2.c:341-347
    "DWSTWY": 72.4,
    # case 35: (10, 260->340, auto=F) + the 0.4 s fade — case 33's
    # 325.0 cap + 13 ticks at rate 10, map7_s03_3.c:7581-7584
    "ENDAA": 329.333333333,
    # case 12: (10, 124->400, auto=F) + the TIMER-GUARDED 0.3 s fade (the
    # guard Q12(375.0f), map7_s03_3.c:7965-7971) — case 11's 258.0 cap +
    # 360 ticks at rate 10: the timeline crosses the guard at tick 352,
    # the fade completes 9 ticks later (the 378.0 end — the engine walks
    # the row ~11.7 s PAST the pre-W128 walk's unguarded-fade end of 261)
    "ENDC": 378.0,
    # case 23: (9, 23->139, auto=F) + Event_ScreenFadeCmd(Wait) on case
    # 21's 1.0 s fade-out — the entry 124.4 + 1 tick at rate 9,
    # map3_s04_2.c:418-422
    "HSPTL3": 124.7,
    # fn2 case 12: (6.5, 202->301, auto=F) + the instant fade Q12(0.0f)
    # — the 281.95 entry + 1 tick, map7_s03_3.c:7184-7187
    "LAST5": 282.166666667,
    # case 13: (10, 101->152, auto=F) + Event_ScreenFadeCmd(Auto, true,
    # 0, Q12(0.25f)) — case 11's 142.0 cap + 8 fade ticks at rate 10 (the
    # B1e-validated engine end), map7_s01_2.c:488-493
    "NURSE2": 144.666666667,
    # CybilDeath case 7: (10, 131->195, auto=F) + Event_DisplayMapMsg(false,
    # 41) — the msg 41's ~J0(6.0) page ends the case at 131 + 181 ticks,
    # map6_s04_2.c:2347-2352
    "PARK": 191.333333333,
    # case 18: (2.5, 68->143, auto=F) + Event_DisplayMapMsg(false, 19) —
    # the msg 19's display ends the case at 68 + 159 ticks,
    # map6_s00.c:272-275
    "RSU": 81.25,
    # case 12: (3.8, 129->228, auto=F) + the 1.0 s fade — the 219.18
    # entry + 31 ticks at rate 3.8, map4_s01_2.c:1242-1245
    "SQSU": 223.108496094,
}


if __name__ == "__main__":
    sys.exit(main())
