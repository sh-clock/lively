#!/usr/bin/env python3
"""gen_driver_semantics.py — W122-A3: the decomp sweep + overlay-BIN read
behind the driver-semantics DATA (the pinned schema's msgs[]/charaStates[]
/spawns[]/waits[] for the 44 DMS cutscene drivers).

THE LAW this tool ports (every row carries a cite):

 1. THE DRIVER CORPUS is tools/room_cutscene_table.json — the 51 rows /
    44 distinct DMS files, one 'driver' ("file:func") per row (+ the
    LAST5 two-function finale driver).  Each driver is the SysWork state
    machine `switch (g_SysWork.sysStateSteps[0])` (the finale's
    D_800F4805 dispatch CALLS the driver fns — map7_s03_3.c:5268/5535/
    5566/5596 — but the driver fns themselves switch on
    sysStateSteps[0], so the sweep walks those directly).

 2. THE MESSAGE-AUDIO LAW is Event_DisplayMapMsgWithAudio
    (src/bodyprog/events/events_util.c:564-580):
        Gfx_MapMsg_Draw(mapMsgIdx)  -> blocks the step;
        SelectEntry0               -> SysWork_StateStepIncrement(0);
        Finish                     -> SD_Call(audioCmds[*audioIdx]); *audioIdx += 1;
    i.e. every FINISHED message page fires the NEXT audioCmds[] XA voice-
    line (the audioIdx variable is reset in the driver's case 0 —
    e.g. map7_s01_2.c:233 D_800E2C64 = 0).  The audioCmds arrays are
    overlay .data: symbol VA in configs/USA/maps/sym.<overlay>.txt, bytes
    at (VA - 0x800C9578) in sh1_assets/VIN/MAP*.BIN (the W120-proven
    overlay load-base law; the whole overlay — .rodata included — sits
    at that base, so the same offset law reads the MAP_MESSAGES string
    pointers AND the strings themselves).

 3. ARRAY LENGTHS: the naive 'first implausible u16' termination is NOT
    enough — two audio arrays can sit adjacent (PROVEN, NURSE1: the
    D_800E14E8 array is 12 entries / 24 bytes and ENDS exactly where the
    next array D_800E1500 begins at +0x18; a naive plausible-scan over-
    reads into it).  The length law this tool applies, by PRECEDENCE:
      a. an in-source u16[] literal (the map2_s01_2.c:171 law) wins;
      b. else the USA sym's own size when the sym file carries one
         (type:u16 size:0xN — the regions differ: map4_s01's main array
         is 0xA8/84 entries in USA vs 0x52/41 in the JAP builds);
      c. else the JAP0/JAP1/JAP2 sym gap to the next D_*/g_* symbol —
         the decomp's auto-names D_XXXXXXXX are the USA VAs and the JAP
         builds lay the SAME symbol run out (PROVEN map7_s01:
         D_800E14E8 -> D_800E1500 = 0x18, D_800E1504 VECTOR3,
         D_800E1510[26], D_800E1544[5] — the exact map7_s01.h
         declaration order; PROVEN map0_s01: g_Cutscene_MapMsgAudioCmds
         -> D_800DE124 = +0x58 = 44 entries);
      d. else (weakest — under-reads trailing 0/padding entries) the
         first u16 outside the gSDXATable raw range [4096, 4822]
         (sd_dat.c:83 gSDXATable[727]; Sfx_XaAudioNNN = 4096 + NNN,
         sfx_ids.h — e.g. Sfx_XaAudio568 = 4664).

 4. THE MESSAGE TEXTS are the per-overlay MAP_MESSAGES pointer tables
    (the map_msg.c draw path: g_MapOverlayHdr.mapMessages[mapMsgIdx] —
    src/bodyprog/text/map_msg.c Gfx_MapMsg_StringDraw) — the symbol VA is
    in the overlay's sym file; the NEEDED strings (the indices the
    drivers reference) are read verbatim from the BIN (raw ~J0(2.5)/~N/~E
    escape language, bytes kept verbatim, latin-1 -> JSON-escaped).

 5. MAP_MSG(idx) is the IDENTITY for USA (include/maps/<map>/mapN_sMM.h:
    `#if VERSION_REGION_IS(NTSC) #define MAP_MSG(idx) (idx)`), so the
    driver literals are the USA table indices as-is.

Direct SD_Call sites (Sfx_XaAudioNNN or raw ids) are emitted as the
dedicated sfxCalls[] rows (NOT msgs[] rows — msgs[] stays strictly the
Event_DisplayMapMsgWithAudio sites; the choice is documented here, in
the output JSON's source note and in tools/glb_dms_embed.py's law text):
    {"step", "sfxId", "sfxEnum", "cite", "fn", "overlay"}.

step semantics: the driver case number of the site; -1 = the switch's
default clause (documented); -2 = before the switch (the init/queue
block).  waits[] 'seconds' is the RAW Q12 int of the source literal
(Q12(0.8f) -> 3277; 'secondsF' is the float convenience twin).

Output: tools/driver_semantics.json (consumed by tools/glb_dms_embed.py).

Usage:
  python3 tools/gen_driver_semantics.py \
      [--decomp /path/to/silent-hill-decomp] [--rip-root /path/to/sh1_assets]
  defaults: --decomp ../silent-hill-decomp (or $SH1_DECOMP),
            --rip-root /home/z/my-project/sh1_assets
"""
import argparse
import json
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CUT_TABLE = os.path.join(ROOT, "tools", "room_cutscene_table.json")
OUT = os.path.join(ROOT, "tools", "driver_semantics.json")

OVERLAY_BASE = 0x800C9578     # the W120-proven overlay load base
XA_LO, XA_HI = 4096, 4822      # gSDXATable[727] raw id range (sd_dat.c:83)

CALL_PATTERNS = {
    "msg": re.compile(
        r"Event_DisplayMapMsgWithAudio\(\s*([^,]+?),\s*&(\w+)\s*,\s*"
        r"&?(\w+)\s*\)"),
    "msgPlain": re.compile(
        r"\bEvent_DisplayMapMsg\(\s*(\w+)\s*,\s*([^,]+?)\s*,"),
    "setstate": re.compile(
        r"Event_CharaAnimCmdExecute\(\s*CharaAnimCmd_SetState\s*,\s*"
        r"&?(PLAYER_CHARA\(\)|NPC_CHARA\(\s*\d+\s*\)|"
        r"g_SysWork\.npcs(?:\[\s*\d*\s*\])?)\s*,\s*(-?\w+)\s*,"),
    "spawn": re.compile(r"Chara_Spawn\(([^;]*?)\)\s*;"),
    "load": re.compile(r"Chara_Load\(([^;]*?)\)\s*;"),
    "fsimg": re.compile(r"Chara_FsImageCalc\(([^;]*?)\)\s*;"),
    "wait": re.compile(
        r"Event_WaitTimer\(\s*([^,]+?),\s*(\w+)\s*\)"),
    "sd": re.compile(r"\bSD_Call\(\s*([A-Za-z_]\w*|\d+)\s*\)"),
    # W122-A4: the timer/step/fade/crossfade gates the PLAYER walk needs —
    # every Event_CutsceneTimerAdvance call with its OWN verbatim bools
    # (events_util.h:31-43: clampToEnd, autoAdvance), the immediate
    # SysWork_StateStepIncrement(0) fall-through markers, the
    # Event_ScreenFadeCmd gates (events_util.c:215-291 — the Wait
    # branch advances the MAIN step when incSubStep=FALSE,
    # Event_SysStateStepIncrement :55-64) and the Bgm_CrossfadeToTrack
    # gates (bgm_utils.c:24-58 — the sub-machine's case 3 advances the
    # MAIN step).
    "timer": re.compile(
        r"Event_CutsceneTimerAdvance\(\s*&?\w+\s*,\s*([^,]+),\s*([^,]+),\s*"
        r"([^,]+),\s*(\w+)\s*,\s*(\w+)\s*\)"),
    "inc": re.compile(r"\bSysWork_StateStepIncrement\(\s*0\s*\)"),
    "fade": re.compile(
        r"Event_ScreenFadeCmd\(\s*([\w]+)\s*,\s*(\w+)\s*,\s*([^,]*),\s*([^,]*),\s*"
        r"(\w+)\s*\)"),
    "crossfade": re.compile(r"\bBgm_CrossfadeToTrack\(\s*([\w]+)\s*\)"),
    # W122-A4: the END marker — SysWork_StateStepReset() sets
    # sysStateSteps[0] = NO_VALUE (game.h:506-514) so the next tick
    # runs the switch's DEFAULT clause (the cutscene exit).
    "stepReset": re.compile(r"\bSysWork_StateStepReset\(\s*\)"),
    # W127: THE STATE-STEP JUMP LAW — SysWork_StateStepSet(0, N) /
    # Event_SysStateStepSet(false, N) re-point sysStateSteps[0] at N
    # directly (game.h:474-503): the drivers' case graphs are NOT
    # linear step+1 progressions. The known real case: NURSE2 case 16
    # jumps to 19 (map7_s01_2.c:512) so cases 17/18 NEVER run in the
    # engine — the linear walk ran case 18's SD_Call(19) and cut Lisa's
    # 4662 line 2.195 s early (the W103/W124 REAL-BUT-UNFIXED). The
    # pad-skip pre-switch sites (Pad_ButtonClickedBind(skip) &&
    # steps[0] in [a..b] -> StepSet(0, EventState_Skip)) ride the same
    # extraction (step -2 = pre-switch, the headless replay has no pad).
    "stepSet": re.compile(
        r"\b(?:SysWork_StateStepSet|Event_SysStateStepSet)\(\s*(\w+)\s*,\s*"
        r"([^,)]+?)\s*\)"),
    # W127: THE AUDIO-STREAMING GATES — the drivers' Sd_AudioStreaming-
    # Check() steps (NURSE2 case 14, map7_s01_2.c:500: `if (streaming
    # != None) break;` — the state HOLDS while the CD-XA dialogue
    # streams; the step advances only when the stream is done). The
    # walk's stepInc marker for such a case is the GATED increment
    # (it must not fast-forward). The gate forms in the corpus:
    #   != None -> break            (NURSE2 14, map7_s01_2.c:500)
    #   == None -> advance/else break (AMUSE2 43, map6_s04_2.c:3012;
    #                                   ENDAA 13, map7_s03_3.c:7366;
    #                                   LAST3 36, map7_s03_3.c:6359)
    #   == XaPlaying -> advance    (LAST12 17/18, map7_s03_3.c:5974/:5983;
    #                                 LAST3 32, map7_s03_3.c:6326)
    #   != XaPlaying -> advance    (LAST3 31, map7_s03_3.c:6319)
    "audioGate": re.compile(
        r"Sd_AudioStreamingCheck\(\)\s*([=!])=\s*(AudioStreamingState_\w+)"),
    # W127/F5: THE NPC-SLOT ATTRIBUTION READS — the drivers' own tail
    # blocks map the NPC slots to the DMS tracks they drive (the ENGINE's
    # own law: `Dms_CharacterTransformGet(&NPC_CHARA(0).position, ...,
    # "ARSIA", g_Cutscene_Timer, ...)` map7_s04_2.c:3221 — slot 0 is
    # ALESSA in AMUSE2; HIDDEN1's tail map7_s02_2.c:2069-2072 maps
    # NPC0..3 <- KAU/DARIA/DOC1/DOC2). The engine's NPC_CHARA(n) =
    # g_SysWork.npcs[n] (chara.h:39) — the n-th NPC SLOT, filled by
    # Chara_Spawn's first-free-slot walk (spawn.c:79-101), NOT the DMS
    # roster order. These reads are the driver's own statement of which
    # chara each slot carries (the attribution ground truth).
    "dmsRead": re.compile(
        r"Dms_CharacterTransformGet\(\s*(&NPC_CHARA\(\s*(\d+)\s*\)"
        r"\.position),\s*[^,]+,\s*\"(\w+)\""),
    # W127/F5: THE SLOT FREE — Chara_ModelCharaIdClear(&NPC_CHARA(n),
    # 0, 0) (spawn.c:128-140: chara->model.charaId = Chara_None — the
    # slot is freed for the next spawn; AMUSE2 case 29 clears slot 1
    # before Dahlia's case-45 spawn re-fills it).
    "charaClear": re.compile(
        r"Chara_ModelCharaIdClear\(\s*&NPC_CHARA\(\s*(\d+)\s*\)"),
    # W127/F8: THE AWAIT-ANIM GATES — Event_CharaAnimPlayToEnd(&chara,
    # animState) (events_util.c:715-731: the 2-state sub-machine —
    # SetState then AwaitAnimEnd; the step advances when the chara's
    # playback reaches End) + the bare CharaAnimCmd_AwaitAnimEnd cmd
    # (events_util.c:110-133: Event_SysStateStepIncrement only when
    # charaAnimPlaybackStateGet(chara) == AnimPlaybackState_End —
    # chara_util.c:87-192: the chara's OWN anim-info row for the current
    # status; PlayOnce => End iff keyframeIdx == endKeyframeIdx).
    "playtoend": re.compile(
        r"Event_CharaAnimPlayToEnd\(\s*&?(PLAYER_CHARA\(\)|"
        r"NPC_CHARA\(\s*\d+\s*\)|g_SysWork\.npcs(?:\[\s*\d*\s*\])?)"
        r"\s*,\s*(-?\w+)\s*\)"),
    "awaitAnim": re.compile(
        r"Event_CharaAnimCmdExecute\(\s*CharaAnimCmd_AwaitAnimEnd\s*,"
        r"\s*&?(PLAYER_CHARA\(\)|NPC_CHARA\(\s*\d+\s*\)|"
        r"g_SysWork\.npcs(?:\[\s*\d*\s*\])?)\s*,"),
    # W127/F11: THE DIRECT TIMER WRITE — `g_Cutscene_Timer = Q12(21.0f)`
    # (map7_s01_2.c:296, NURSE1 case 8) / `g_Cutscene_Timer3 =
    # Q12(96.0f)` (map4_s01_2.c:826, AQRM fn2 case 0): the case body's
    # own assignment, NOT a TimerAdvance row — the walk's timer must
    # take it verbatim (the msgs under the step then gate at the RIGHT
    # timer value; ~2 s of drift otherwise).
    "timerSet": re.compile(
        r"\b(g_Cutscene_Timer\w*)\s*=\s*Q12\(\s*([\-\d.]+)f?\s*\)"),
}

CASE_LABEL = re.compile(r"(?:case\s+([-\w]+)|default)\s*:")
SWITCH = re.compile(r"\bswitch\s*\(")


def f32(v):
    """the C float32 literal value (the decomp literals are `f`-suffixed)."""
    return struct.unpack("<f", struct.pack("<f", v))[0]


def q12_of(lit):
    """Q12(x) -> the q19_12 int, C-faithful: TO_FIXED(x, 12) =
    (s32)((x) * (1 << 12)) (fixed_point.h:30-31) — the float32 literal,
    an EXACT power-of-two scale, then the s32 cast TRUNCATES toward zero
    (Q12(0.8f) = 3276, NOT round()=3277; Q12_ANGLE(11.3f) = 128)."""
    return int(f32(lit) * 4096.0)


def split_args(argstr):
    """split a C argument list at top-level commas."""
    out, depth, cur = [], 0, ""
    for ch in argstr:
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def parse_lit(tok):
    """'Q12(130.0f)' / 'Q12(1.0f / 32.0f)' / '3' / '0x1A' / 'Q12_ANGLE(0.0f)'
    -> (float, q12int, raw).  Q12(x) -> round(x*4096) (fixed_point.h);
    a BARE int literal is already in q19_12 units (the engine's own
    convention — Event_WaitTimer(0x7000,...) = 7.0 s, map3_s00_2.c:254),
    so q12 = the int and float = int/4096.  Non-literal expressions
    (PLAYER_CHARA().position.vx, Q8(0.5f), ...) return (None, None, raw)
    — kept verbatim, honest data."""
    raw = tok.strip()
    m = re.match(r"^Q12_ANGLE\(\s*(.+?)\s*\)$", raw)
    if m and re.fullmatch(r"[-\d./f ]+", m.group(1)):
        # Q12_ANGLE(deg) = Q12(deg/360) — q3_12, 360deg == 4096
        # (fixed_point.h:450; 1 degree = 11.377778 units)
        v = eval(m.group(1).replace("f", "")) / 360.0
        return v, q12_of(v), raw
    m = re.match(r"^Q12\(\s*(.+?)\s*\)$", raw)
    if m and re.fullmatch(r"[-\d./f ]+", m.group(1)):
        # Q12(1.0f / 32.0f) and friends — a pure numeric expression
        v = eval(m.group(1).replace("f", ""))
        return v, q12_of(v), raw
    m = re.match(r"^(-?\d+)$", raw)
    if m:
        v = int(m.group(1))
        return v / 4096.0, v, raw
    m = re.match(r"^(0x[0-9A-Fa-f]+)$", raw)
    if m:
        v = int(m.group(1), 16)
        return v / 4096.0, v, raw
    return None, None, raw


# ------------------------------------------------------------ syms --
def parse_sym_file(path):
    """a decomp sym file -> [(va, name, size_bytes_or_None)] sorted."""
    out = []
    if not os.path.isfile(path):
        return out
    for line in open(path):
        m = re.match(r"^(\S+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;"
                     r"(?:\s*//\s*type:\w+\s*(?:size:(0x[0-9A-Fa-f]+))?)?",
                     line.strip())
        if m:
            name, va, sz = m.group(1), int(m.group(2), 16), m.group(3)
            out.append((va, name, int(sz, 16) if sz else None))
    out.sort()
    return out


def sym_lookup(syms, name):
    for va, n, sz in syms:
        if n == name:
            return va, sz
    return None, None


def next_sym_va(syms, va):
    """the next symbol VA strictly above `va` (same sym file)."""
    for sva, n, sz in syms:
        if sva > va:
            return sva
    return None


def jap_gap(jap_sym_lists, name):
    """the JAP0/JAP1/JAP2 gap (bytes) between `name` and the next symbol.

    The decomp's D_XXXXXXXX auto-names are the USA VAs; the JAP builds
    name the same symbol run (proven map7_s01), so the JAP gap bounds
    the USA array length.  All regions must agree (else None = no
    evidence — honest gap).
    """
    gaps = []
    for js in jap_sym_lists:
        va, sz = sym_lookup(js, name)
        if va is None:
            continue
        if sz is not None:                       # a typed size — the truth
            gaps.append(sz)
            continue
        nxt = next_sym_va(js, va)
        if nxt is not None:
            gaps.append(nxt - va)
    if gaps and len(set(gaps)) == 1:
        return gaps[0]
    if gaps:                                     # disagreement — honest
        print("  ! jap-gap disagreement for %s: %s" % (name, gaps))
    return None


# ----------------------------------------------------------- driver --
def find_function(text, fname):
    """locate `void fname(...)`; return [(lineno, line), ...] of its body."""
    pat = re.compile(r"^void\s+%s\s*\(" % re.escape(fname))
    lines = text.splitlines()
    for i, ln in enumerate(lines):
        if pat.match(ln):
            depth, started = 0, False
            body = []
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


STATE_STEP_EXPR = re.compile(
    r"^g_SysWork\.sysStateSteps\[\d+\]$")
SWITCH_CALL = re.compile(r"\bswitch\s*\((.+?)\)")


def parse_enums(text):
    """collect `typedef enum { ... }` bodies in a C file -> {NAME: int}.
    Handles `NAME = expr,` (expr = int / hex / name / name+N) and the
    implicit counter for bare `NAME,` entries (the OPEN driver's local
    e_EventState uses exactly that: EventState_Initialize = 0, ... bare
    after).  Comments are stripped first (a // can eat a brace)."""
    out = {}
    stripped = re.sub(r"//.*", "", text)
    stripped = re.sub(r"/\*.*?\*/", "", stripped, flags=re.S)
    for m in re.finditer(r"typedef\s+enum[^{]*\{(.*?)\}", stripped,
                          re.S):
        body = m.group(1)
        nextval = 0
        for entry in body.split(","):
            entry = entry.strip()
            if not entry:
                continue
            mm = re.match(r"^(\w+)\s*=\s*(.+)$", entry, re.S)
            if not mm:
                if re.match(r"^\w+$", entry):
                    out[entry] = nextval
                    nextval += 1
                continue
            name, expr = mm.group(1), mm.group(2).strip()
            val = eval_enum_expr(expr, out)
            if val is None:
                continue
            out[name] = val
            nextval = val + 1
    return out


def eval_enum_expr(expr, known):
    """'13' / '0x29' / 'Sfx_Base + 3' / 'EventState_12' -> int or None."""
    def val(t):
        if re.match(r"^0x[0-9A-Fa-f]+$", t):
            return int(t, 16)
        if t.isdigit():
            return int(t)
        if t in known:
            return known[t]
        return None
    toks = re.findall(r"\w+|[()+\-*/]", expr)
    if not toks:
        return None
    if len(toks) == 1:
        return val(toks[0])
    # left-to-right for the simple name+int idioms
    acc = val(toks[0])
    if acc is None:
        return None
    i = 1
    while i + 1 < len(toks):
        rhs = val(toks[i + 1])
        if toks[i] not in "+-" or rhs is None:
            return None
        acc = acc + rhs if toks[i] == "+" else acc - rhs
        i += 2
    return acc if i == len(toks) else None


def load_sfx_enum(decomp):
    """include/bodyprog/sound/sfx_ids.h -> {NAME: int} (the e_SfxId enum:
    Sfx_Base = 1280, Name = expr; Sfx_XaAudioNNN = 4096+NNN)."""
    p = os.path.join(decomp, "include", "bodyprog", "sound", "sfx_ids.h")
    if not os.path.isfile(p):
        return {}
    return parse_enums(open(p).read())


def sweep_cases(body, enums=None):
    """walk the function body with a switch/case stack; yield
    (lineno, line, step) where `step` is the active STATE-STEP case label:
    the case label of the INNERMOST open switch that switches on
    g_SysWork.sysStateSteps[n] (the driver machine — the CAFE law: the
    driver re-switches on sysStateSteps[0] INSIDE a fallthrough block,
    map0_s01_events.c:221-246; inner switches on OTHER variables —
    g_MapEventParam etc. — never steal the attribution).  Enum-named
    labels resolve through the file's enums (the OPEN driver's local
    e_EventState).  None = before any state switch; -1 = default.

    W127: also yields (lineno, line, step, guard) — `guard` is the
    innermost enclosing if/else expression text (None at the case's
    top level). The JUMP/AUDIO-GATE extraction needs it: an unguarded
    `SysWork_StateStepSet(0, 19)` (NURSE2 case 16, map7_s01_2.c:512) is
    the case's own action — the walk MUST take it; the guarded forms
    (CAFE case 12's `if (g_Cutscene_Timer == Q12(48.0f) && D_800DE251
    == 2) -> StateStepSet(0, 13)`, map0_s01_events.c:239-243) are
    conditional on engine state the walk may not carry.
    """
    out = []
    depth = 0
    stack = []          # per open switch: [switch_expr, active_case,
                        #                      body_depth]
    pending_expr = None
    guard_stack = []    # W127: [guard_text, depth] of the open if/else blocks
    pending_if = None   # a multi-line `if (...)` not yet at its `{`
    last_guard = None   # the last popped guard (for `else` blocks)
    for lineno, raw in body:
        line = raw.strip()
        opens = line.count("{")
        closes = line.count("}")
        m = SWITCH_CALL.search(line)
        if m and pending_expr is None:
            pending_expr = m.group(1).strip()
        if pending_expr is not None and opens:
            stack.append([pending_expr, None, depth + 1])
            pending_expr = None
        labels = list(CASE_LABEL.finditer(line))
        if labels and stack:
            m = labels[-1]
            tok = m.group(1)
            if tok is None:
                stack[-1][1] = -1                   # default clause
            else:
                try:
                    stack[-1][1] = int(tok, 0)
                except ValueError:
                    v = (enums or {}).get(tok)
                    stack[-1][1] = v if v is not None else -3
        # W127: the if/else guard tracking — the driver bodies are
        # line-regular C (`if (cond)` then `{`, or the condition spans
        # lines until the `{`; `else {` reuses the matching if's text).
        stripped = line.split("//", 1)[0].strip()
        if pending_if is None and stripped.startswith("if"):
            pending_if = stripped
        elif pending_if is not None:
            pending_if += " " + stripped
        if stripped.startswith("else") and pending_if is None:
            pending_if = "else (of %s)" % (last_guard or "?")
        if pending_if is not None and "{" in line:
            # the FULL guard chain (the enclosing ifs AND this one — the
            # AMUSE1 skip nests `Pad(...) && steps >= 2` around
            # `steps != 20 && != 22`, the inner text alone misses the Pad)
            if guard_stack:
                pending_if = "%s && %s" % (guard_stack[-1][0], pending_if)
            guard_stack.append([pending_if, depth + 1])
            pending_if = None
        cur = None
        for entry in stack:                         # innermost state switch
            if STATE_STEP_EXPR.match(entry[0]):
                cur = entry[1]
        guard = guard_stack[-1][0] if guard_stack else None
        out.append((lineno, line, cur, guard))
        depth += opens - closes
        while stack and depth < stack[-1][2]:       # the switch's body closed
            stack.pop()
        while guard_stack and depth < guard_stack[-1][1]:
            last_guard = guard_stack[-1][0]
            guard_stack.pop()
    return out


def step_label(case_val):
    if case_val is None:
        return -2                    # before the switch (init block)
    return case_val


# ------------------------------------------------------ the extraction --
class Overlay(object):
    def __init__(self, key, decomp, rip_root):
        self.key = key                       # e.g. MAP7_S01
        low = key.lower()                    # map7_s01
        self.dir = os.path.join(decomp, "src", "maps", low)
        self.sym_usa = os.path.join(
            decomp, "configs", "USA", "maps", "sym.%s.txt" % low)
        self.syms = parse_sym_file(self.sym_usa)
        self.jap_syms = [parse_sym_file(os.path.join(
            decomp, "configs", reg, "maps", "sym.%s.txt" % low))
            for reg in ("JAP0", "JAP1", "JAP2")]
        bin_path = os.path.join(rip_root, "VIN", "%s.BIN" % key)
        self.bin = (open(bin_path, "rb").read()
                    if os.path.isfile(bin_path) else None)
        self.bin_path = bin_path if self.bin is not None else None
        self.src_cache = {}
        self.inline_arrays = {}              # name -> (values, cite)

    def src(self, fname):
        if fname not in self.src_cache:
            p = os.path.join(self.dir, fname)
            self.src_cache[fname] = (
                open(p).read() if os.path.isfile(p) else None)
        return self.src_cache[fname]

    def scan_inline_arrays(self, fname):
        """u16 ARR[] = { ... } definitions INSIDE the driver file (the
        map2_s01_2.c:171 law — the array content straight from the decomp,
        the strongest ground truth)."""
        text = self.src(fname)
        if text is None:
            return
        for m in re.finditer(
                r"^\s*u16\s+(\w+)\s*\[\s*\]\s*=\s*\{(.*?)\};",
                text, re.S | re.M):
            name, arr_body = m.group(1), m.group(2)
            start_line = text[:m.start()].count("\n") + 1
            vals = []
            for tok in arr_body.split(","):
                tok = tok.strip()
                if not tok:
                    continue
                mm = re.match(r"^0x([0-9A-Fa-f]+)$", tok)
                vals.append(int(mm.group(1), 16) if mm else int(tok))
            self.inline_arrays[name] = (
                vals, "src/maps/%s/%s:%d (in-source u16[] literal)"
                % (self.key.lower(), fname, start_line))

    def read_u16s(self, va, count):
        off = va - OVERLAY_BASE
        if self.bin is None or off < 0 or off + 2 * count > len(self.bin):
            return None
        return list(struct.unpack_from("<%dH" % count, self.bin, off))

    def array_bounds(self, name):
        """(va, [(how, nbytes, cite)]) candidates for the array's length.
        (The in-source u16[] literal is handled in array_len — the
        map2_s01_2.c law wins outright there.)"""
        va, sz = sym_lookup(self.syms, name)
        if va is None and re.match(r"^D_[0-9A-Fa-f]{8}$", name):
            va = int(name[2:], 16)            # the auto-name IS the VA
        if va is None:
            return []
        bounds = []
        if sz is not None:
            bounds.append((
                "sym-size", sz,
                "configs/USA/maps/sym.%s.txt: %s = 0x%X size:0x%X" %
                (self.key.lower(), name, va, sz)))
        gap = jap_gap(self.jap_syms, name)
        if gap is not None:
            bounds.append((
                "jap-gap", gap,
                "JAP sym D_*-run gap 0x%X bytes (the USA auto-name layout; "
                "proven map7_s01 D_800E14E8 -> D_800E1500 = 0x18)" % gap))
        vals = self.read_u16s(va, 256)
        if vals:
            n = 0
            for v in vals:
                if XA_LO <= v <= XA_HI:
                    n += 1
                else:
                    break
            if n:
                bounds.append((
                    "xa-range", 2 * n,
                    "first u16 outside the gSDXATable raw range [4096,"
                    "4822] (sd_dat.c:83 gSDXATable[727]; Sfx_XaAudioNNN = "
                    "4096+NNN)"))
        return va, bounds

    def array_len(self, name):
        """(va, count, how, cite) — by PRECEDENCE (the proven laws):
        1. an in-source u16[] literal (the map2_s01_2.c:171 law);
        2. the USA sym's own size (the g_* arrays carry size:0xN — e.g.
           map4_s01 g_Cutscene_MapMsgAudioCmds = 0x800D5A1C size:0xA8 =
           84 entries: the JAP builds carry size:0x52 = 41 — the regions
           DIFFER, so the USA size is the truth for the USA BIN);
        3. the JAP0/JAP1/JAP2 symbol-run gap (the D_*-run layout — the
           decomp's D_XXXXXXXX auto-names are the USA VAs and the JAP
           builds lay the same run out: map0_s01 g_Cutscene_MapMsgAudio-
           Cmds -> D_800DE124 = +0x58 = 44 entries, matching the USA
           D_800DE124 auto-name exactly; map7_s01 D_800E14E8 ->
           D_800E1500 = +0x18 = 12);
        4. the first u16 outside the gSDXATable raw range — the WEAKEST
           bound (it UNDER-reads when an array ends with a 0/padding
           entry: map0_s01's 44th entry IS 0, map4_s01 g_Cutscene_
           MapMsgAudioCmds0's 4th entry IS 0 — that is why it is last).
        NOT the minimum: the min rule picked the under-read 43/3 for
        those two arrays — the bounds are precedence-ordered evidence,
        not co-equal candidates."""
        if name in self.inline_arrays:
            vals, cite = self.inline_arrays[name]
            va, _sz = sym_lookup(self.syms, name)
            return va, len(vals), "source-literal", cite
        r = self.array_bounds(name)
        if not r:
            return None, None, None, None
        va, bounds = r
        order = {"sym-size": 0, "jap-gap": 1, "xa-range": 2}
        how, nbytes, cite = min(bounds,
                                key=lambda b: order[b[0]])
        return va, nbytes // 2, how, cite


def parse_target(t):
    """'PLAYER_CHARA()' -> ('PLAYER', 0); 'NPC_CHARA(3)' -> ('NPC3', 3).
    W103-A: the storage form too — `g_SysWork.npcs` IS &NPC_CHARA(0)
    (the npcs array's base, npc.h's own typedef; the driver sites use it
    un-ref'd: map7_s02_2.c:468 `g_SysWork.npcs`, map0_s01_events.c:393
    — the sweep dropped those rows whole: NURSE1's s02 twin lost its
    NPC0 18@17, CAFE lost the Cybil NPC0 5@41)."""
    if t.startswith("PLAYER"):
        return "PLAYER", 0
    m = re.match(r"NPC_CHARA\(\s*(\d+)\s*\)", t)
    if m:
        n = int(m.group(1))
        return "NPC%d" % n, n
    m = re.match(r"g_SysWork\.npcs(?:\[\s*(\d*)\s*\])?$", t)
    if m:
        n = int(m.group(1)) if m.group(1) else 0
        return "NPC%d" % n, n
    return t, -1


def sweep_driver(ov, fname, fn, enums, sfx_enum):
    """walk one driver fn; returns (site rows, audioIdx resets, error)."""
    text = ov.src(fname)
    if text is None:
        return None, None, "source file missing: %s" % os.path.join(
            ov.dir, fname)
    body = find_function(text, fn)
    if not body:
        return None, None, "function %s not found in %s" % (fn, fname)
    local = dict(enums)
    local.update(parse_enums(text))      # the fn-local typedefs too
    rows = []
    resets = {}          # audioIdx var -> the `= 0` reset cite
    # W127: the audio-gated steps (a step with an audioGate row) — the
    # stepInc markers found in those cases are GATED increments in the
    # engine (the audio gate owns the advance); the sweep still emits
    # them (the corpus data), the flag lets the consumer suppress them.
    audio_gate_steps = set()
    for lineno, line, case, guard in sweep_cases(body, local):
        step = step_label(case)
        if case == -1:
            stepc = "default"
        elif case is None:
            stepc = "pre-switch"
        elif case == -3:
            stepc = "case <symbolic>"
        else:
            stepc = "case %d" % case
        cite = "src/maps/%s/%s:%d (%s, %s)" % (
            ov.key.lower(), fname, lineno, fn, stepc)

        m = CALL_PATTERNS["msg"].search(line)
        if m:
            idx_lit, ivar, arr = m.group(1).strip(), m.group(2), m.group(3)
            idx = None
            mm = re.match(r"^MAP_MSG\(\s*([\w]+)\s*\)$", idx_lit)
            if mm:                              # USA: identity (law 5)
                try:
                    idx = int(mm.group(1), 0)
                except ValueError:
                    idx = None
            else:
                try:
                    idx = int(idx_lit, 0)
                except ValueError:
                    idx = None
            rows.append({"kind": "msg", "step": step, "msgIdx": idx,
                         "audioIdxVar": ivar, "audioArr": arr,
                         "cite": cite, "fn": fn})
            continue
        m = CALL_PATTERNS["msgPlain"].search(line)
        if m:
            # Event_DisplayMapMsg(hasSelection, mapMsgIdx, ...) — the
            # SAME message gate (events_util.c:185) without the audioCmds
            # walk; emitted as a msgs[] row with audioCmds: [] so every
            # driver's message-gating is in the embed (LOCKER/PARK's
            # CybilDeath carry these).
            idx_lit = m.group(2).strip()
            idx = None
            mm = re.match(r"^MAP_MSG\(\s*([\w]+)\s*\)$", idx_lit)
            if mm:
                try:
                    idx = int(mm.group(1), 0)
                except ValueError:
                    idx = None
            else:
                try:
                    idx = int(idx_lit, 0)
                except ValueError:
                    idx = None
            rows.append({"kind": "msgPlain", "step": step,
                         "msgIdx": idx, "audioIdxVar": None,
                         "audioArr": None, "plain": True,
                         "cite": cite, "fn": fn})
            continue
        m = CALL_PATTERNS["setstate"].search(line)
        if m:
            tgt, state = m.group(1), m.group(2)
            tname, _ = parse_target(tgt)
            try:
                state = int(state, 0)
            except ValueError:
                pass
            rows.append({"kind": "charaState", "step": step,
                         "target": tname, "state": state, "cite": cite,
                         "fn": fn})
            continue
        m = CALL_PATTERNS["spawn"].search(line)
        if m:
            args = split_args(m.group(1))
            row = {"kind": "spawn", "step": step, "cite": cite, "fn": fn}
            keys = ["chara", "spawnFlags", "x", "z", "angle", "stateStep"]
            for k, a in zip(keys, args):
                v, q, raw = parse_lit(a)
                if k in ("x", "z", "angle"):
                    # q19_12 / q3_12 quantities — the Q12 int (fixed_point.h)
                    row[k] = q if q is not None else raw
                    row[k + "Raw"] = raw
                elif k in ("spawnFlags", "stateStep"):
                    # plain ints (not fixed-point)
                    row[k] = q if q is not None else raw
                else:
                    row[k] = a
            rows.append(row)
            continue
        m = CALL_PATTERNS["load"].search(line)
        if m:
            args = split_args(m.group(1))
            row = {"kind": "load", "step": step, "cite": cite, "fn": fn}
            keys = ["modelIdx", "chara", "boneCoords", "forceFree",
                    "lmHdr", "tex"]
            for k, a in zip(keys, args):
                v, q, raw = parse_lit(a)
                row[k] = v if v is not None else raw
            rows.append(row)
            continue
        m = CALL_PATTERNS["fsimg"].search(line)
        if m:
            args = split_args(m.group(1))
            rows.append({"kind": "fsimage", "step": step,
                         "chara": args[1] if len(args) > 1 else None,
                         "modelIdx": args[2] if len(args) > 2 else None,
                         "cite": cite, "fn": fn})
            continue
        m = CALL_PATTERNS["wait"].search(line)
        if m:
            lit, incsub = m.group(1), m.group(2)
            v, q, raw = parse_lit(lit)
            rows.append({"kind": "wait", "step": step,
                         "seconds": q if q is not None else raw,
                         "secondsF": v, "incSubStep": incsub == "true",
                         "raw": raw, "cite": cite, "fn": fn})
            continue
        m = CALL_PATTERNS["sd"].search(line)
        if m:
            tok = m.group(1)
            sfx, enum = None, None
            mm = re.match(r"^Sfx_XaAudio(\d+)$", tok)
            if mm:
                sfx = 4096 + int(mm.group(1))      # sfx_ids.h law
                enum = tok
            elif tok in sfx_enum:
                sfx = sfx_enum[tok]
                enum = tok
            else:
                try:
                    sfx = int(tok, 0)
                except ValueError:
                    sfx = tok
            rows.append({"kind": "sfxCall", "step": step, "sfxId": sfx,
                         "sfxEnum": enum, "cite": cite, "fn": fn})
            continue
        # W122-A4: the timer row — Event_CutsceneTimerAdvance(&timer,
        # rate, from, cap, clampToEnd, autoAdvance) with the verbatim
        # bools (Event_CutsceneTimerAdvance.h:17-43). rate/from/cap are
        # Q12 literals; the bools are the C literals.
        m = CALL_PATTERNS["timer"].search(line)
        if m:
            v1, q1, r1 = parse_lit(m.group(1))
            v2, q2, r2 = parse_lit(m.group(2))
            v3, q3, r3 = parse_lit(m.group(3))
            rows.append({"kind": "timer", "step": step,
                         "rateQ12": q1 if q1 is not None else r1,
                         "rateF": v1,
                         "fromQ12": q2 if q2 is not None else r2,
                         "fromF": v2,
                         "capQ12": q3 if q3 is not None else r3,
                         "capF": v3,
                         "clampToEnd": m.group(4) == "true",
                         "autoAdvance": m.group(5) == "true",
                         "cite": cite, "fn": fn})
            continue
        m = CALL_PATTERNS["inc"].search(line)
        if m and case is not None:
            # the immediate fall-through marker (SysWork_StateStep_
            # Increment(0) — the case ends with the increment and the
            # switch falls into the next case within the same tick).
            rows.append({"kind": "stepInc", "step": step,
                         "guard": guard, "cite": cite, "fn": fn})
            continue
        m = CALL_PATTERNS["fade"].search(line)
        if m:
            v4, q4, r4 = parse_lit(m.group(4))
            try:
                ftype = int(m.group(3).strip(), 0)
            except ValueError:
                ftype = None
            # W128-C: THE TIMER-GUARDED FADE — ENDC case 12's fade arms
            # only once the timeline passes Q12(375.0f) (map7_s03_3.c:
            # 7965-7971 `Event_CutsceneTimerAdvance(... 400.0f); if
            # (g_Cutscene_Timer > Q12(375.0f)) { Event_ScreenFadeCmd(
            # ScreenFadeCmd_Auto, true, 0, Q12(0.3f), false); }` — the
            # ONLY guarded fade site in the 43 overlays): capture the
            # guard's Q12 so the walks hold the case until the timer
            # passes it (the engine's own mid-case fade arm — the fade's
            # Wait completion then advances the MAIN step, events_util.c:
            # 276-291).
            tg = None
            if guard and "g_Cutscene_Timer" in guard:
                mt = re.search(r"g_Cutscene_Timer\s*>\s*Q12\(([\d.]+)", guard)
                if mt:
                    tg = int(round(float(mt.group(1)) * 4096.0))
            row = {"kind": "fade", "step": step,
                   "cmd": m.group(1),
                   "fadeOut": m.group(2) == "true",
                   "fadeType": ftype,
                   "fadeTimestepQ12": q4 if q4 is not None else r4,
                   "fadeTimestepF": v4,
                   "incSubStep": m.group(5) == "true",
                   "cite": cite, "fn": fn}
            if tg is not None:
                row["timerGuardQ12"] = tg
            rows.append(row)
            continue
        m = CALL_PATTERNS["crossfade"].search(line)
        if m:
            # the BGM crossfade gate — the sub-machine advances the MAIN
            # step at its case-3 (bgm_utils.c:49-57); the practical
            # duration is the crossfade fade itself.
            rows.append({"kind": "crossfade", "step": step,
                         "bgm": m.group(1), "cite": cite, "fn": fn})
            continue
        m = CALL_PATTERNS["stepReset"].search(line)
        if m and case is not None:
            rows.append({"kind": "stepReset", "step": step,
                         "cite": cite, "fn": fn})
            continue
        # W127: THE STATE-STEP JUMP — SysWork_StateStepSet(0, N) /
        # Event_SysStateStepSet(false, N) (the MAIN-step form only: arg1
        # 0/false). The target resolves through int / NO_VALUE / the
        # file's enums. `cond` classes the guard text so the walk can
        # take the unconditional jumps verbatim and document the rest:
        #   pad-skip  — Pad_ButtonClickedBind(skip) (the headless replay
        #               has no controller; the engine's own skip path)
        #   savegame  — Savegame_EventFlagGet/Set (the engine's actual
        #               branch depends on the player's savegame — the
        #               fresh-game default is NOT derivable locally)
        #   audio     — Sd_AudioStreamingCheck (the audio-gate class)
        #   timer/counter — g_Cutscene_Timer / D_* local conditions
        m = CALL_PATTERNS["stepSet"].search(line)
        if m and m.group(1) in ("0", "false"):
            tgt = m.group(2).strip()
            try:
                target = int(tgt, 0)
            except ValueError:
                if tgt == "NO_VALUE":
                    target = -1
                else:
                    target = local.get(tgt)
            if target is not None and guard is not None:
                cond = "pad-skip" if "Pad_Button" in guard else \
                       "savegame" if "Savegame_EventFlag" in guard else \
                       "audio" if "Sd_AudioStreamingCheck" in guard else \
                       "timer" if "g_Cutscene_Timer" in guard else "counter"
            else:
                cond = "unconditional"
            rows.append({"kind": "stepSet", "step": step,
                         "target": target, "cond": cond,
                         "guard": guard, "targetRaw": tgt,
                         "cite": cite, "fn": fn})
            continue
        # W127: THE AUDIO-STREAMING GATE — Sd_AudioStreamingCheck() cmp
        # AudioStreamingState_X (the CD-XA drive state; sd_call.c). The
        # two engine classes: `none` (the step advances when NO line is
        # streaming — NURSE2 case 14's hold-while-playing) and
        # `playing` (the step advances when a line IS streaming — the
        # LAST12 17/18 wait-for-start). XaLoadPending never appears in
        # the driver corpus (verified by this sweep). The class derives
        # from the compare + WHERE the advance sits (the class pass at
        # the loop's end resolves the guard-form ambiguity).
        m = CALL_PATTERNS["audioGate"].search(line)
        if m and case is not None:
            cmp_, state = m.group(1), m.group(2)
            op = cmp_ + "="              # the full operator ("==" / "!=")
            rows.append({"kind": "audioGate", "step": step,
                         "class": None, "cmp": op, "state": state,
                         "guard": guard, "cite": cite, "fn": fn})
            if case is not None:
                audio_gate_steps.add(step)
            continue
        # W127/F5: the driver's OWN DMS read sites — the NPC-slot
        # attribution (NPC_CHARA(n) <- the "NAME" DMS track; the tail
        # block's per-tick position read is the driver's own statement
        # of the slot's chara — AMUSE2's NPC0 <- "ARSIA" (Alessa),
        # HIDDEN1's NPC0..3 <- KAU/DARIA/DOC1/DOC2).
        m = CALL_PATTERNS["dmsRead"].search(line)
        if m:
            rows.append({"kind": "dmsRead", "step": step,
                         "npc": int(m.group(2)), "name": m.group(3),
                         "cite": cite, "fn": fn})
            continue
        # W127/F5: the slot free (Chara_ModelCharaIdClear) — the spawn
        # timeline's free event (AMUSE2 case 29 frees slot 1).
        m = CALL_PATTERNS["charaClear"].search(line)
        if m and case is not None:
            rows.append({"kind": "charaClear", "step": step,
                         "npc": int(m.group(1)), "cite": cite, "fn": fn})
            continue
        # W127/F8: Event_CharaAnimPlayToEnd(&chara, animState) — the
        # SetState + await-End sub-machine (events_util.c:715-731).
        m = CALL_PATTERNS["playtoend"].search(line)
        if m and case is not None:
            tgt, state = m.group(1), m.group(2)
            tname, _ = parse_target(tgt)
            try:
                state = int(state, 0)
            except ValueError:
                pass
            rows.append({"kind": "awaitAnim", "step": step,
                         "target": tname, "state": state,
                         "form": "playtoend",
                         "guard": guard, "cite": cite, "fn": fn})
            continue
        # W127/F8: the bare AwaitAnimEnd cmd (events_util.c:110-133).
        m = CALL_PATTERNS["awaitAnim"].search(line)
        if m and case is not None:
            tgt = m.group(1)
            tname, _ = parse_target(tgt)
            rows.append({"kind": "awaitAnim", "step": step,
                         "target": tname, "state": None, "form": "await",
                         "guard": guard, "cite": cite, "fn": fn})
            continue
        # W127/F11: the DIRECT timer write (g_Cutscene_Timer = Q12(x)) —
        # the case body's own assignment (NURSE1 case 8's 21.0f). The
        # NO_VALUE re-assignment class stays the cap-clamp law (the
        # W118 re-assignment comment; not extracted here).
        m = CALL_PATTERNS["timerSet"].search(line)
        if m and case is not None and guard is None:
            var, lit = m.group(1), m.group(2)
            q = q12_of(float(lit.rstrip("f")))   # TO_FIXED(x,12) truncation
            rows.append({"kind": "timerSet", "step": step, "var": var,
                         "valueQ12": q, "valueF": float(lit),
                         "cite": cite, "fn": fn})
            continue
        # the audioIdx reset (the driver's `VAR = 0;` write — the audio
        # walk starts at 0 for each cutscene, e.g. map7_s01_2.c:233)
        m = re.match(r"^(\w+)\s*=\s*0\s*;\s*$", line)
        if m and case is not None:
            resets[m.group(1)] = cite
    # W127: the audio-gated cases' stepInc markers are GATED increments in
    # the engine (`if (Sd_AudioStreamingCheck() != None) break;
    # SysWork_StateStepIncrement(0);` — NURSE2 case 14, map7_s01_2.c:
    # 500-505): the marker row carries the flag so the walk treats the
    # GATE as the step's advance (never the immediate fall-through).
    for r in rows:
        if r["kind"] == "stepInc" and r["step"] in audio_gate_steps:
            r["gated"] = True
    # W127: the audio-gate class pass — where the ADVANCE sits decides
    # the class (the same compare maps both ways in the corpus):
    #   inside the compare's block -> the advance fires when the compare
    #   holds (LAST12 17/18: `== XaPlaying { increment }` -> playing;
    #   LAST3 31: `!= XaPlaying { increment }` -> none)
    #   after the block (the break form) -> the advance fires when the
    #   compare FAILS (NURSE2 14: `!= None { break } increment` -> none;
    #   LAST3 32: `!= XaPlaying { timer; break } increment` -> playing)
    # active-is-advance = (state is XaPlaying) and (inside == (op == '='))
    for r in rows:
        if r["kind"] != "audioGate":
            continue
        inside = any(x["kind"] == "stepInc" and x["step"] == r["step"]
                     and x.get("guard") and "Sd_AudioStreamingCheck" in
                     x["guard"] for x in rows)
        stateIsPlaying = r["state"] == "AudioStreamingState_XaPlaying"
        r["class"] = "playing" if (stateIsPlaying and
                                    (inside == (r["cmp"] == "=="))) \
                      else "none"
    return rows, resets, None


def map_messages(ov):
    """the overlay's MAP_MESSAGES: (va, [ptrs], cite) or None."""
    va, sz = sym_lookup(ov.syms, "MAP_MESSAGES")
    if va is None:
        return None
    if sz:
        count = sz // 4
        ptrs = list(struct.unpack_from("<%dI" % count, ov.bin,
                                       va - OVERLAY_BASE))
        return va, ptrs, "configs/USA/maps/sym.%s.txt: MAP_MESSAGES = " \
                         "0x%X size:0x%X" % (ov.key.lower(), va, sz)
    # size unknown: walk pointers while they stay inside the overlay image
    ptrs = []
    vals = ov.read_u16s(va, 2 * 2048) or []
    for i in range(0, len(vals) - 1, 2):
        p = vals[i] | (vals[i + 1] << 16)
        if not (OVERLAY_BASE <= p < OVERLAY_BASE + len(ov.bin)):
            break
        ptrs.append(p)
    return va, ptrs, "configs/USA/maps/sym.%s.txt: MAP_MESSAGES = 0x%X " \
                     "(no size — pointer-range bound)" % (ov.key.lower(),
                                                           va)


def cstring(ov, va):
    off = va - OVERLAY_BASE
    if ov.bin is None or off < 0 or off >= len(ov.bin):
        return None
    end = ov.bin.index(b"\x00", off)
    return ov.bin[off:end].decode("latin-1")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--decomp", default=os.environ.get(
        "SH1_DECOMP", os.path.join(os.path.dirname(ROOT),
                                   "silent-hill-decomp")))
    ap.add_argument("--rip-root", default="/home/z/my-project/sh1_assets")
    ap.add_argument("--out", default=OUT)
    args = ap.parse_args()

    table = json.load(open(CUT_TABLE))
    sfx_enum = load_sfx_enum(args.decomp)
    file_enums = {}                     # fname -> {NAME: int}
    overlays = {}
    drivers = {}   # dms base -> {overlays, fns[(key,file,fn,driverSteps)]}
    errors = []
    for key, rows in table["overlays"].items():
        for row in rows:
            base = row["dms"][:-4]
            if key not in overlays:
                overlays[key] = Overlay(key, args.decomp, args.rip_root)
            dspec = row.get("driver") or ""
            last_file = None
            for part in re.split(r"\s*\+\s*", dspec):
                m = re.match(r"^([\w.]+):([\w]+)$", part.strip())
                if not m and last_file and re.match(r"^[\w]+$",
                                                   part.strip()):
                    # the LAST5 finale form "file:fnA + fnB" — the second
                    # fn inherits the same file
                    m = re.match(r"^([\w.]+):([\w]+)$",
                                 "%s:%s" % (last_file, part.strip()))
                if not m:
                    errors.append("bad driver spec %r (%s/%s)" %
                                  (part, key, base))
                    continue
                fname, fn = m.group(1), m.group(2)
                last_file = fname
                if fname not in file_enums:
                    t = overlays[key].src(fname)
                    file_enums[fname] = parse_enums(t) if t else {}
                d = drivers.setdefault(base, {"overlays": [], "fns": []})
                if key not in d["overlays"]:
                    d["overlays"].append(key)
                # W128-C: the per-DMS step ranges — ONE driver fn can drive
                # TWO DMS files sequentially (the D_800F4806 interleaved
                # chains: func_800E787C drives ENDAA steps 0-16/20-22/31-35
                # then ENDAB steps 17-19/23-30, func_800E86BC drives ENDBA
                # cases 0-3+8-11 then ENDBB cases 4-7, func_800E3EF4 drives
                # AMUSE2 cases 0-44 then AMUSE2B cases 45+ — the case-45
                # Dms_HeaderFixOffsets(FS_BUFFER_14) re-fix,
                # map6_s04_2.c:3035). room_cutscene_table.json's
                # driverSteps splits the fn's graph per DMS; the rows at
                # cases OUTSIDE this DMS's ranges are the OTHER file's.
                d["fns"].append((key, fname, fn, row.get("driverSteps")))
                overlays[key].scan_inline_arrays(fname)

    sem = {}
    census = []
    for base in sorted(drivers):
        entry = {"overlays": drivers[base]["overlays"],
                 "driverFns": ["%s:%s" % (f, n) for _, f, n, _s in
                               drivers[base]["fns"]],
                 "msgs": [], "sfxCalls": [], "charaStates": [],
                 "spawns": [], "waits": [], "arrays": {}, "texts": {},
                 "timerSteps": [], "stepInc": [], "fades": [],
                 "crossfades": [], "stepReset": [], "gaps": [],
                 "stepSet": [], "audioGates": [],
                 "dmsReads": [], "charaClears": [], "awaitAnims": [],
                 "timerSets": [], "fnGroups": []}
        # W128-C: the per-DMS step ranges (the interleaved fn chains) —
        # carried verbatim into the JSON (the gate's own sweep reads it;
        # the first range's low end is the entry's START step: the engine
        # does NOT reset sysStateSteps[0] at a mid-fn DMS swap — the
        # counter continues across the swap; SysWork_StateStepSet zeroes
        # it only at a driver-FN boundary, game.h:476-503).
        _dsteps = [s for _k, _f, _n, s in drivers[base]["fns"] if s]
        if _dsteps:
            entry["driverSteps"] = _dsteps[0]
            entry["startStep"] = _dsteps[0][0][0]
        # W127/F3: per-fn row groups — the sequential sub-drivers (AQRM
        # 2 fns, LAST5 2, PARK 4) carry SEPARATE switch(sysStateSteps[0])
        # graphs in the same DMS: the flat step space frankensteins them
        # (fn1's row at step N shadows fn2's row at step N). The twin
        # overlays (NURSE1@S01/S02, DRIVR, NURSE2) compile the SAME
        # driver body twice — their row CONTENT is identical (minus the
        # overlay-specific symbol names/msg indices and the provenance)
        # — content-equal groups collapse to one (the twin-dedupe law).
        # THE TWIN RULE: two fns in DIFFERENT overlays whose (kind, step,
        # value)-multisets match are the same driver body compiled twice
        # (the S02 twin's msg 111 IS S01's msg 17 — the same string, the
        # overlay's own table numbering); same-overlay fns are always
        # SEQUENTIAL sub-drivers, never collapsed.
        def twin_key(r):
            k = r["kind"]
            if k in ("msg", "msgPlain"):
                return (k, r["step"], bool(r.get("plain")))
            if k == "charaState":
                return (k, r["step"], r["target"], r["state"])
            if k in ("spawn", "load", "fsimage"):
                return (k, r["step"], r.get("chara"))
            if k == "wait":
                return (k, r["step"], r["seconds"])
            if k == "sfxCall":
                return (k, r["step"], r["sfxId"])
            if k == "timer":
                return (k, r["step"], r["rateQ12"], r["fromQ12"],
                        r["capQ12"], r["clampToEnd"], r["autoAdvance"])
            if k == "fade":
                return (k, r["step"], r["fadeOut"], r["fadeTimestepF"])
            if k == "crossfade":
                return (k, r["step"], r["bgm"])
            if k == "stepInc":
                return (k, r["step"])
            if k == "stepReset":
                return (k, r["step"])
            if k == "stepSet":
                return (k, r["step"], r["target"], r["cond"])
            if k == "audioGate":
                return (k, r["step"], r["class"], r["cmp"], r["state"])
            if k == "dmsRead":
                return (k, r["step"], r["npc"], r["name"])
            if k == "charaClear":
                return (k, r["step"], r["npc"])
            if k == "awaitAnim":
                return (k, r["step"], r["target"], r["state"],
                        r["form"])
            if k == "timerSet":
                return (k, r["step"], r["valueQ12"])
            return (k, r["step"])
        fn_sigs = {}          # canonical content sig -> group idx
        fn_twin_sigs = {}     # (overlay, twin sig) -> group idx
        for okey, fname, fn, dsteps in drivers[base]["fns"]:
            ov = overlays[okey]
            rows, resets, err = sweep_driver(
                ov, fname, fn, file_enums.get(fname, {}), sfx_enum)
            if rows is None:
                entry["gaps"].append("%s: %s" % (fn, err))
                errors.append("%s/%s: %s" % (okey, base, err))
                continue
            if dsteps:
                # W128-C: the interleaved-fn per-DMS attribution — keep
                # only this DMS's case ranges (step < 0 rows are fn-level:
                # the pre-switch guards + the default-clause END markers
                # belong to every file the fn drives).
                rows = [r for r in rows if r["step"] < 0 or
                        any(lo <= r["step"] <= hi for lo, hi in dsteps)]
            sig_rows = []
            for r in rows:
                r2 = {k: v for k, v in r.items()
                      if k not in ("cite", "fn", "overlay", "pages",
                                   "audioCmds", "audioIdxReset",
                                   "audioAdjacent", "text", "guard")}
                sig_rows.append(json.dumps(r2, sort_keys=True))
            # the CONTENT sig alone (twin overlays carry different fn/file
            # names for the SAME driver body — NURSE1's func_800D725C @
            # map7_s01_2.c vs func_800DA248 @ map7_s02_2.c; the tuple
            # itself is the dict key — content EQUALITY, no hashing)
            sig = tuple(sig_rows)
            twin_sig = tuple(sorted(twin_key(r) for r in rows))
            gidx = fn_sigs.get(sig)
            if gidx is None:
                # the TWIN RULE: a fn in a DIFFERENT overlay whose
                # (kind, step, value) multiset matches an existing
                # group is the same driver body (the S02 twin) — its
                # rows ride the FIRST group's step space; the loader's
                # per-row dedupe keeps the first overlay's rows armed.
                for (ovk, tsig), g in fn_twin_sigs.items():
                    if tsig == twin_sig and ovk != okey:
                        gidx = g
                        break
            if gidx is None:
                gidx = len(entry["fnGroups"])
                entry["fnGroups"].append(
                    {"fn": "%s:%s" % (fname, fn), "overlay": okey})
                fn_twin_sigs[(okey, twin_sig)] = gidx
            fn_sigs[sig] = gidx
            for r in rows:
                r["fnGroup"] = gidx
            for r in rows:
                k = r["kind"]
                r["overlay"] = okey
                if k in ("msg", "msgPlain"):
                    if k == "msgPlain":
                        # the audio-less message gate: audioCmds: []
                        r["audioCmds"] = []
                        entry["msgs"].append(r)
                        continue
                    arr = r["audioArr"]
                    if arr not in entry["arrays"]:
                        va, count, how, acite = ov.array_len(arr)
                        if va is None:
                            entry["gaps"].append(
                                "%s: array %s has no VA (sym + auto-name "
                                "both miss)" % (fn, arr))
                            vals = []
                        else:
                            vals = ov.read_u16s(va, count)
                            if vals is None:
                                entry["gaps"].append(
                                    "%s: array %s unreadable in BIN" %
                                    (fn, arr))
                                vals = []
                        # W127/F9: THE READ-PAST TAIL — the engine's u8
                        # audioIdx cursor reads PAST the array when the
                        # page-finishes exceed the array length (the u16s
                        # BEYOND the array are the adjacent .data —
                        # NURSE1's 13th page-finish fires audioCmds[12] =
                        # 4665 = D_800E1500's first entry, map7_s01 .data).
                        # The 16-entry window is the honest bound (the
                        # engine's own byte stream; only the values in it
                        # are reachable before the walk's END).
                        adj = (ov.read_u16s(va + 2 * len(vals), 16)
                               if va is not None and vals else None)
                        entry["arrays"][arr] = {
                            "va": va, "count": len(vals), "how": how,
                            "overlay": okey, "cite": acite,
                            "values": vals,
                            "adjacent": adj or []}
                    r["audioCmds"] = list(entry["arrays"][arr]["values"])
                    r["audioAdjacent"] = list(
                        entry["arrays"][arr]["adjacent"])
                    iv = r.get("audioIdxVar")
                    if iv in resets:            # the `= 0` reset cite
                        r["audioIdxReset"] = resets[iv]
                    entry["msgs"].append(r)
                elif k == "sfxCall":
                    entry["sfxCalls"].append(r)
                elif k == "charaState":
                    entry["charaStates"].append(r)
                elif k in ("spawn", "load", "fsimage"):
                    entry["spawns"].append(r)
                elif k == "wait":
                    entry["waits"].append(r)
                elif k == "timer":
                    entry["timerSteps"].append(r)
                elif k == "stepInc":
                    entry["stepInc"].append(r)
                elif k == "fade":
                    entry["fades"].append(r)
                elif k == "crossfade":
                    entry["crossfades"].append(r)
                elif k == "stepReset":
                    entry["stepReset"].append(r)
                elif k == "stepSet":
                    entry["stepSet"].append(r)
                elif k == "audioGate":
                    entry["audioGates"].append(r)
                elif k == "dmsRead":
                    entry["dmsReads"].append(r)
                elif k == "charaClear":
                    entry["charaClears"].append(r)
                elif k == "awaitAnim":
                    entry["awaitAnims"].append(r)
                elif k == "timerSet":
                    entry["timerSets"].append(r)
        # message texts for the referenced indices (per overlay) + the
        # FULL page lists (the message = consecutive strings until the
        # ~E page; map_msg.c's g_MapMsg_CurrentIdx++ walk, text_draw.h's
        # MAP_MSG_CODE_END 'E' law) — the pages fire one audioCmd each
        # (Event_DisplayMapMsgWithAudio's Finish return per page).
        need = {}
        for r in entry["msgs"]:
            if r.get("msgIdx") is not None:
                need.setdefault(r["overlay"], set()).add(r["msgIdx"])
        for okey, idxs in need.items():
            ov = overlays[okey]
            mm = map_messages(ov)
            if mm is None:
                entry["gaps"].append("%s: no MAP_MESSAGES sym" % okey)
                continue
            va, ptrs, mmcite = mm
            entry["texts"]["%s|MAP_MESSAGES" % okey] = {
                "va": va, "count": len(ptrs), "cite": mmcite}
            for i in sorted(idxs):
                if i >= len(ptrs):
                    entry["gaps"].append("%s: msgIdx %d >= table len %d"
                                         % (okey, i, len(ptrs)))
                    continue
                s = cstring(ov, ptrs[i])
                if s is None:
                    entry["gaps"].append("%s: string @%d unreadable"
                                          % (okey, i))
                    continue
                entry["texts"]["%s|%d" % (okey, i)] = s
        # the pages[] per msg row: walk from msgIdx until the ~E page
        # (inclusive; a missing ~E caps at 64 pages — the honest bound,
        # a gap is recorded). W127/F4: the engine's page chain is
        # UNBOUNDED (map_msg.c:229-283 g_MapMsg_CurrentIdx++ — no cap;
        # the old 8-page bound truncated 17 msg rows: SIP 37/52/63x2,
        # AQSH1 50/61/76, CAFE 25, HIDDEN1 47, HP1F03 23, HSPTL4 16,
        # HSPTL5 70, HSPTL6 16, LAST12 35, POOL1 19, AMUSE2/2B 62).
        PAGE_BOUND = 64
        for r in entry["msgs"]:
            r["pages"] = []
            i = r.get("msgIdx")
            ov = overlays.get(r["overlay"])
            if i is None or ov is None:
                continue
            mm = map_messages(ov)
            if mm is None:
                continue
            _, ptrs, _ = mm
            n = 0
            while i is not None and 0 <= i < len(ptrs) and n < PAGE_BOUND:
                s = cstring(ov, ptrs[i])
                if s is None:
                    break
                r["pages"].append(s)
                n += 1
                if "~E" in s:
                    break
                i += 1
            if n >= PAGE_BOUND and r["pages"] and "~E" not in r["pages"][-1]:
                entry["gaps"].append(
                    "%s: msgIdx %d page run hit the 64-page bound with no "
                    "~E (the walk stopped early)" % (r["overlay"],
                                                        r.get("msgIdx")))
        # W127/F5: THE SHARED MAP-OBJECTS ATTRIBUTION — the map7_s03
        # finale drivers (LAST3/4/5/12, ENDAA/AB/BA/BB/C) have NO dmsRead
        # sites of their own: their NPC slots are driven by the SHARED
        # Map_CutsceneObjectsUpdate tail (map7_s03_3.c:5187-5246 —
        # NPC0 <- SIBYL/LITL, NPC1 <- DARIA, NPC2 <- ARSIA/BOS,
        # NPC3 <- KAU, NPC4 <- MAR, NPC5 <- BAR, the engine's own slot
        # statement). Attach that fn's reads to every driver of the same
        # overlay FILE whose own dmsReads list is empty (the fallback
        # chain: own reads > shared map reads > the DMS roster order).
        if not entry["dmsReads"]:
            okey0, fname0, _fn0 = drivers[base]["fns"][0][:3]
            ov0 = overlays[okey0]
            text0 = ov0.src(fname0)
            if text0 and "Map_CutsceneObjectsUpdate" in text0:
                body0 = find_function(text0, "Map_CutsceneObjectsUpdate")
                if body0:
                    for lineno, line, case, guard in sweep_cases(
                            body0, file_enums.get(fname0, {})):
                        m = CALL_PATTERNS["dmsRead"].search(line)
                        if not m:
                            continue
                        entry["dmsReads"].append({
                            "kind": "dmsRead", "step": -2,
                            "npc": int(m.group(2)), "name": m.group(3),
                            "cite": "src/maps/%s/%s:%d "
                                    "(Map_CutsceneObjectsUpdate — the "
                                    "shared tail)" % (ov0.key.lower(),
                                                      fname0, lineno),
                            "fn": "Map_CutsceneObjectsUpdate",
                            "overlay": okey0})
                    if entry["dmsReads"]:
                        # NOTE the shared table's slot 0 carries TWO names
                        # (SIBYL then LITL — the boss-chain Cybil and the
                        # endings' Lisa; each read is gated by its own
                        # g_Cutscene_Update* flag in the engine). The walk
                        # takes the FIRST read per slot; the doc carries
                        # both rows so a future wave can gate them by the
                        # per-ending flags.
                        pass
        sem[base] = entry
        census.append({
            "dms": base, "overlays": entry["overlays"],
            "driverFns": len(entry["driverFns"]),
            "msgs": len(entry["msgs"]),
            "audioArrays": len(entry["arrays"]),
            "audioCmdsUnique": sum(len(a["values"]) for a in
                                   entry["arrays"].values()),
            "sfxCalls": len(entry["sfxCalls"]),
            "charaStates": len(entry["charaStates"]),
            "spawns": len(entry["spawns"]),
            "waits": len(entry["waits"]),
            "timerSteps": len(entry["timerSteps"]),
            "stepInc": len(entry["stepInc"]),
            "fades": len(entry["fades"]),
            "crossfades": len(entry["crossfades"]),
            "stepReset": len(entry["stepReset"]),
            "stepSet": len(entry["stepSet"]),
            "audioGates": len(entry["audioGates"]),
            "dmsReads": len(entry["dmsReads"]),
            "charaClears": len(entry["charaClears"]),
            "awaitAnims": len(entry["awaitAnims"]),
            "timerSets": len(entry["timerSets"]),
            "fnGroups": len(entry["fnGroups"]),
            "gaps": len(entry["gaps"]),
        })
    doc = {
        "schema": "SH1X-DRIVERSEMANTICS",
        "version": 2,
        "source": ("silent-hill-decomp sweep of the 51 driver functions "
                   "in tools/room_cutscene_table.json + the overlay BIN "
                   "reads (audioCmds u16 arrays + MAP_MESSAGES strings at "
                   "VA-0x800C9578, the W120 overlay-base law). Every row "
                   "carries a cite. steps: the driver case number; -1 = "
                   "the default clause; -2 = pre-switch. waits seconds = "
                   "the raw Q12 int (secondsF = the float twin). Direct "
                   "SD_Call sites are sfxCalls[] (NOT msgs[]) — msgs[] "
                   "stays strictly the Event_DisplayMapMsgWithAudio "
                   "sites; the emission choice is documented here and in "
                   "tools/glb_dms_embed.py's law text. W127: stepSet[] "
                   "= every SysWork_StateStepSet(0,N)/Event_SysStateStepSet"
                   "(false,N) MAIN-step re-point (the JUMP law — the case "
                   "graphs are NOT linear step+1; target -1/NO_VALUE = the "
                   "END); `cond` classes the guard (unconditional / pad-skip "
                   "/ savegame / audio / timer / counter) and `guard` "
                   "carries the verbatim C condition. audioGates[] = the "
                   "Sd_AudioStreamingCheck() steps (`class` none = advance "
                   "when no XA line streams, playing = advance when one "
                   "does); a stepSet/stepInc row inside such a case carries "
                   "the gate's guard. W127/F3: fnGroups[] = the ordered "
                   "content-deduped driver-fn groups (the sequential sub- "
                   "drivers AQRM 2 / LAST5 2 / PARK 4 — twin overlays "
                   "collapse); every row carries fnGroup = its group. "
                   "W127/F5: dmsReads[] = the drivers' own "
                   "Dms_CharacterTransformGet(&NPC_CHARA(n), ..., \"NAME\") "
                   "slot attributions (+ the shared Map_CutsceneObjects-"
                   "Update reads for the map7_s03 finale drivers) + "
                   "charaClears[] = the Chara_ModelCharaIdClear slot "
                   "frees. W127/F8: awaitAnims[] = the Event_CharaAnim-"
                   "PlayToEnd / AwaitAnimEnd gates (the step holds until "
                   "the chara's playback reaches End). W127/F9: every "
                   "audio array carries `adjacent` = the next 16 BIN "
                   "u16s past its end (the engine's u8-cursor read-past "
                   "window). W127/F11: timerSets[] = the direct "
                   "g_Cutscene_Timer = Q12(x) case-body writes. W128-C: "
                   "driverSteps[] = the per-DMS case ranges of the "
                   "INTERLEAVED fn chains (one fn driving TWO DMS files "
                   "in sequence — the D_800F4806 index flips + the "
                   "mid-fn Dms_HeaderFixOffsets re-fixes: ENDAA/ENDAB, "
                   "ENDBA/ENDBB, AMUSE2/AMUSE2B); startStep = the first "
                   "range's low end (the engine never resets "
                   "sysStateSteps[0] at a mid-fn swap — game.h:476-503 "
                   "zeroes it only at a fn boundary)."),
        "decomp": args.decomp,
        "ripRoot": args.rip_root,
        "counts": {
            "dms": len(sem),
            "driverFns": sum(len(v["fns"]) for v in drivers.values()),
            "errors": len(errors),
        },
        "drivers": sem,
    }
    json.dump(doc, open(args.out, "w"), indent=1, sort_keys=True)
    if errors:
        print("ERRORS (%d):" % len(errors))
        for e in errors[:40]:
            print("  " + e)
    tot = lambda k: sum(c[k] for c in census)
    print("gen_driver_semantics.py: %d DMS files, %d driver fns: "
          "%d msg sites, %d audio arrays (%d cmds), %d sfxCalls, "
          "%d charaStates, %d spawns, %d waits, %d timerSteps, "
          "%d stepInc, %d fades, %d crossfades, %d stepSet, %d "
          "audioGates, %d dmsReads, %d charaClears, %d awaitAnims, "
          "%d timerSets, %d fnGroups, %d gaps -> %s"
          % (len(sem), doc["counts"]["driverFns"], tot("msgs"),
             sum(c["audioArrays"] for c in census),
             tot("audioCmdsUnique"), tot("sfxCalls"), tot("charaStates"),
             tot("spawns"), tot("waits"), tot("timerSteps"),
             tot("stepInc"), tot("fades"), tot("crossfades"),
             tot("stepSet"), tot("audioGates"), tot("dmsReads"),
             tot("charaClears"), tot("awaitAnims"), tot("timerSets"),
             tot("fnGroups"), tot("gaps"), args.out))
    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main())
