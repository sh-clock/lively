#!/usr/bin/env python3
"""glb_dms_embed.py — W114-R2: the DMS bytes + the DMS driver tables INTO
the room GLBs (the owner's law, verbatim):

    "the DMS bytes into the room GLBs (the room GLB = the only file for
     its cutscenes — the law's room half)"  +  "The DMS cutscene driver
     tables as GLB extras."

For every room that owns DMS cutscenes (the 44-file input/anim/*.DMS
corpus -> the authored rooms), this post-processor embeds into that
room's GLB (scenes[0].extras.SH1X):

  SH1X.cutscenes.<NAME>.dmsBytes  — base64 of the byte-exact
                                     input/anim/<NAME>.DMS rip copy
        .dmsSize                   — the payload byte count
        .dmsSha256                 — the payload digest (embed-time
                                     integrity; the C loader checks
                                     dmsSize, the test re-checks sha)
        .law                       — the decomp citation of the engine's
                                     own DMS load path (the row's boot
                                     site: Fs_QueueStartRead(FILE_ANIM_
                                     <NAME>_DMS, FS_BUFFER_n) + Dms_
                                     HeaderFixOffsets, dms.c:16)
  SH1X.cutscenes.<NAME>.driver    — the driver table rows for the
                                     cutscene from the gen_cutscene_
                                     drivers output (what it emits:
                                     src/sh1_dms_dr_tab.h — the
                                     decomp-proven per-step timer laws
                                     of tools/room_cutscene_table.json,
                                     the anim-status rows of tools/
                                     cutscene_anim_status.json, and the
                                     map-ANM name/base): rows[]
                                     {fromQ12,rateQ12,capQ12} in
                                     state-machine order (consecutive
                                     duplicates collapsed), anims[]
                                     {atQ12,status} timer-sorted
                                     (-1 = UNRESOLVED), mapAnm {name,
                                     baseKf}. A fresh consumer can
                                     drive the cutscene with ONLY the
                                     GLB (the PoC player reads it
                                     GLB-first in sh1_dms.c; the
                                     compiled table is the fallback).

The DMS -> ROOM mapping is the W93-D law package_release.sh derives at
package time (the RUN_CUTSCENES rule): the overlay -> the dominant area
tag of its bound rooms (tools/room_env_table.json); the DMS's own
camera POSITION extent midpoint -> the 40 m cell (terrain.h CHUNK_SIZE /
world_map.c ConvertHexToS8); room = tag + cell hex. OPEN.DMS ->
THRFF03 (MapEvent_CutsceneOpening's map0_s00 cell (-1,3)), CAFE.DMS ->
THR0006, ... 28 rooms over the 44 files.

The BIN chunk is NEVER touched (the write recomputes only the GLB
lengths + the JSON chunk; BIN byte-identical, md5-proven). The write is
temp+rename and validates AFTER the swap: re-parse, walk-diff the JSON
(only /scenes[0]/extras/SH1X/cutscenes paths may differ), md5 the BIN,
and re-decode every dmsBytes against the rip file. Idempotent: a second
run replaces the block with byte-identical output.

Usage:
  python3 tools/glb_dms_embed.py                 # the whole 28-room corpus
  python3 tools/glb_dms_embed.py --rooms THRFF03,THR0006
  python3 tools/glb_dms_embed.py --dry-run       # report, no write
  python3 tools/glb_dms_embed.py --glb-dir glbs_all   (default)
Exit 0 = all rooms embedded + verified; 1 = any refusal.
"""
import base64
import collections
import hashlib
import json
import math
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# twin seam: the rip corpus — the PoC layout keeps input/anim/; this
# repo ships the same 44 .DMS files inside the bundled wallpaper
# (bundle/wallpapers/sh1-wallpaper/sh1/, md5-identical to the PoC
# corpus) — probe both, the PoC layout first.
ANIM = None
for _anim_cand in (os.path.join(ROOT, "input", "anim"),
                   os.path.join(ROOT, "bundle", "wallpapers",
                                "sh1-wallpaper", "sh1")):
    if os.path.isdir(_anim_cand):
        ANIM = _anim_cand
        break
CUT_TABLE = os.path.join(ROOT, "tools", "room_cutscene_table.json")
ENV_TABLE = os.path.join(ROOT, "tools", "room_env_table.json")
# twin seam: the engine C sources live at src/Lively/Lively.Player.Sh1/
# (the PoC layout is src/) — the byte-copied sh1_dms_dr_tab.h rides there
DR_TAB_H = os.path.join(ROOT, "src", "Lively", "Lively.Player.Sh1",
                         "sh1_dms_dr_tab.h")
SEM_JSON = os.path.join(ROOT, "tools", "driver_semantics.json")

GLTF_MAGIC = 0x46546C67           # b'glTF'
CHUNK_JSON = 0x4E4F534A           # b'JSON'
CHUNK_BIN = 0x004E4942            # b'BIN\0'

LAW_TMPL = ("the room GLB is the only file for its cutscenes (the owner's "
            "W113/W114 law). The engine loads this DMS from the disc ANIM "
            "folder into the driver's own buffer at {boot} (file index "
            "FILE_ANIM_{NAME}_DMS = {fileIdx}, include/main/file_enum.USA"
            ".inc), then relocates it in place with Dms_HeaderFixOffsets "
            "(src/bodyprog/chara/dms.c:16); the PoC embeds the byte-exact "
            "rip copy of input/anim/{NAME}.DMS here and src/sh1_dms.c "
            "reads it GLB-FIRST (the loose copy is the fallback only).")
DRIVER_LAW = ("the DMS cutscene driver table as GLB extras (W114-R2). "
              "rows = the tools/gen_cutscene_drivers.py output for this "
              "file (src/sh1_dms_dr_tab.h): the decomp-proven per-step "
              "timer laws of tools/room_cutscene_table.json "
              "(Event_CutsceneTimerAdvance + the inline MIN/add idioms, "
              "consecutive duplicates collapsed, Q12; the walk: floor "
              "clamp-up, advance, cap, autoAdvance on the next tick). "
              "anims = the SetState anim-status schedule (tools/"
              "cutscene_anim_status.json; status -1 = UNRESOLVED, the "
              "engine's no-row-matching write-nothing law). mapAnm = the "
              "file's headerless map ANM name/baseKf. A fresh consumer "
              "drives the cutscene with only the GLB; the PoC player "
              "reads this GLB-first (sh1_dms_driver_attach), the "
              "compiled k_dmsTabFiles is the fallback.")
OPEN_DRIVER_LAW = DRIVER_LAW + (" OPEN keeps the PoC player's own "
                                "compiled full driver (sh1_dms.c's "
                                "s_openDriver: the W99 map-message "
                                "sub-machine + the terminal holds — the "
                                "driver's own CODE, not table data); the "
                                "rows embedded here are the same rate "
                                "law for a fresh consumer.")

# W122-A3: the driver-SEMANTICS law text (the pinned schema extension's
# provenance — carried into every GLB so a fresh consumer knows exactly
# what each row means and where it came from).
SEM_LAW = ("the W122 driver-semantics data (tools/gen_driver_semantics."
            "py -> tools/driver_semantics.json; the decomp sweep of this "
            "file's driver function(s) + the overlay-BIN reads). LAW: "
            "Event_DisplayMapMsgWithAudio(msgIdx, &audioIdx, audioCmds) "
            "displays the message and BLOCKS the state step (events_util."
            "c:564-580); every FINISHED message page fires the NEXT "
            "audioCmds[] XA voice-line (SD_Call(audioCmds[audioIdx]), "
            "audioIdx += 1) and the audioIdx starts at 0 (the driver's "
            "case-0 reset — e.g. map7_s01_2.c:233); a SelectEntry0 "
            "advances the step. audioCmds = the overlay BIN's u16 array "
            "at (symbol VA - 0x800C9578) (the W120 overlay-base law; the "
            "length by the precedence law: in-source literal > USA sym "
            "size > JAP sym gap > the gSDXATable range). msg text = the "
            "overlay's MAP_MESSAGES table read from the same BIN. "
            "charaStates = Event_CharaAnimCmdExecute(SetState, ...). "
            "spawns = Chara_Spawn/Chara_Load/Chara_FsImageCalc rows "
            "(x/z/angle in q19_12/q3_12 ints, C-faithful Q12). waits = "
            "Event_WaitTimer rows (seconds = the raw Q12 int; secondsF = "
            "the float twin). EMISSION CHOICE for the direct SD_Call "
            "sites: they are the dedicated sfxCalls[] rows (step/sfxId/"
            "sfxEnum/cite) — NOT msgs[] rows — so msgs[] stays strictly "
            "the Event_DisplayMapMsgWithAudio sites (a sfxCall is a ONE-"
            "shot at that step, not a message-gated audioCmds walk). "
            "steps: the driver case number; -1 = the default clause; -2 = "
            "before the switch. The plain Event_DisplayMapMsg sites (no "
            "audio) ride as msgs[] rows with audioCmds: [] + plain: true. "
            "W127: fnGroups[] = the content-deduped driver-fn groups "
            "(the sequential sub-drivers AQRM/LAST5/PARK; twin overlays "
            "collapse) — every row carries fnGroup, the walk keys "
            "(fnGroup, step). msgs[].audioAdjacent = the u16s past the "
            "array end (the engine's u8-cursor read-past window, "
            "events_util.c:577-578). dmsReads[] = the drivers' own "
            "Dms_CharacterTransformGet(&NPC_CHARA(n), ..., \"NAME\") "
            "slot attributions (chara.h:39 + spawn.c:79-101 — the slot "
            "timeline, NOT the DMS roster order); charaClears[] = the "
            "ModelCharaIdClear slot frees. awaitAnims[] = the "
            "PlayToEnd/AwaitAnimEnd gates (events_util.c:110-133). "
            "timerSets[] = the direct g_Cutscene_Timer = Q12(x) writes. "
            "stepInc/stepReset/crossfades carry the per-row fnGroup.")

# OPEN's driver rows: the compiled Sh1DmsDriver literals (sh1_dms.c
# s_openDriver — the table form). The rates are the same rows tools/
# room_cutscene_table.json carries for MAP0_S00; the anim statuses are
# the resolved SetState rows (map0_s00_2.c:53/74 chains).
OPEN_RATES = [(0.0, 10.0, 22.0), (22.0, 8.0, 26.0), (26.0, 4.0, 72.0)]
OPEN_ANIMS = [(0.0, 4), (22.0, 104)]
OPEN_MAPANM = ("HB_M0S00.ANM", 676)


# ---------------------------------------------------------------- io --
def read_glb(path):
    """the glbs_extras_refresh.py read (verbatim): the JSON + BIN chunks."""
    d = open(path, "rb").read()
    magic, ver, total = struct.unpack("<III", d[:12])
    if magic != GLTF_MAGIC:
        raise SystemExit(f"{path}: not a GLB")
    off = 12
    js_b = None
    bin_b = b""
    while off < total:
        clen, ctype = struct.unpack("<II", d[off:off + 8])
        off += 8
        if ctype == CHUNK_JSON:
            js_b = d[off:off + clen]
        elif ctype == CHUNK_BIN:
            bin_b = d[off:off + clen]
        off += clen
    if js_b is None:
        raise SystemExit(f"{path}: no JSON chunk")
    return js_b, bin_b


def serialize_json(js):
    """the ripper's own GLB JSON serialization (write_glb, verbatim)."""
    jb = json.dumps(js, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    padj = (4 - len(jb) % 4) % 4
    return jb + b" " * padj


def walk_diff(a, b, path="", out=None):
    """the glbs_extras_refresh.py deep diff (verbatim shape)."""
    if out is None:
        out = []
    if type(a) != type(b):
        out.append((path, "TYPE", a, b))
        return out
    if isinstance(a, dict):
        for k in sorted(set(a) | set(b)):
            if k not in a:
                out.append((path + "/" + k, "ADDED", None, b[k]))
            elif k not in b:
                out.append((path + "/" + k, "REMOVED", a[k], None))
            else:
                walk_diff(a[k], b[k], path + "/" + k, out)
    elif isinstance(a, list):
        if len(a) != len(b):
            out.append((path, "LEN", a, b))
        for i, (x, y) in enumerate(zip(a, b)):
            walk_diff(x, y, path + f"[{i}]", out)
    elif a != b:
        out.append((path, "VAL", a, b))
    return out


# ------------------------------------------------------- the mapping --
def dms_room_map():
    """the W93-D law (package_release.sh's RUN_CUTSCENES derivation,
    verbatim): DMS name -> the authored room (<TAG><CX><CZ>).

    Returns (pairs, by_room): pairs = [(dmsBase, room)] in sorted order;
    by_room = {room: [dmsBase,...]}.
    """
    cut = json.load(open(CUT_TABLE))
    env = json.load(open(ENV_TABLE))
    if not os.path.isdir(ANIM):
        raise SystemExit(f"{ANIM}: the DMS corpus is missing")
    ov_tags = collections.defaultdict(collections.Counter)
    for room, row in env.items():
        if isinstance(row, dict) and "overlay" in row and len(room) >= 6:
            ov_tags[row["overlay"]][room[:-4]] += 1
    dms_ov = {}
    for ov, rows in cut.get("overlays", {}).items():
        for row in rows:
            key = str(row.get("dms", "")).upper()
            if key.endswith(".DMS"):
                key = key[:-4]
            dms_ov.setdefault(key, ov)
    real = set(env.keys())
    for d in ("glbs_all", "glbs"):
        p = os.path.join(ROOT, d)
        if os.path.isdir(p):
            real |= {f[:-4] for f in os.listdir(p) if f.endswith(".glb")}
    pairs = []
    for f in sorted(os.listdir(ANIM)):
        name = f.upper()
        if not name.endswith(".DMS"):
            continue
        name = name[:-4]
        ov = dms_ov.get(name)
        tags = ov_tags.get(ov)
        if not ov or not tags:
            continue          # not a tabled cutscene — no authored room
        d = open(os.path.join(ANIM, f), "rb").read()
        ox, oy, oz = struct.unpack_from("<iii", d, 12)   # s_DmsHeader.origin
        k, = struct.unpack_from("<h", d, 28)             # cameraEntry.kfCount
        ko, = struct.unpack_from("<I", d, 40)            # cameraEntry.kfOffset
        xs, zs = [], []
        for i in range(k):                                 # 8 x Q8 fields/row
            kf = struct.unpack_from("<8h", d, ko + 16 * i)
            xs.append((kf[0] + ox) / 256.0)                # pos x, Q8 -> m
            zs.append((kf[2] + oz) / 256.0)                # pos z, Q8 -> m
        cx = math.floor((min(xs) + max(xs)) / 2 / 40.0)
        cz = math.floor((min(zs) + max(zs)) / 2 / 40.0)
        tag = tags.most_common(1)[0][0]
        room = "%s%02X%02X" % (tag, cx & 0xFF, cz & 0xFF)
        if room not in real:
            continue          # not a room the game/census knows
        pairs.append((name, room))
    by_room = collections.defaultdict(list)
    for n, r in pairs:
        by_room[r].append(n)
    return pairs, by_room


# -------------------------------------------------- the driver table --
def parse_dr_tab_h():
    """src/sh1_dms_dr_tab.h — the gen_cutscene_drivers output — parsed
    into {name: {rows, anims, mapAnm, baseKf}} (the EXACT rows the PoC
    player's compiled fallback walks; the embed must carry the same
    data so the GLB-first and the fallback walks are identical)."""
    txt = open(DR_TAB_H).read()
    rows = []
    body = txt[txt.index("k_dmsTabRows[] = {"):]
    body = body[:body.index("};")]
    for line in body.splitlines():
        line = line.strip()
        if line.startswith("{"):
            a, b, c = [int(x.strip()) for x in line.strip("{ },").split(",")]
            rows.append((a, b, c))
    anims = []
    body = txt[txt.index("k_dmsTabAnims[] = {"):]
    body = body[:body.index("};")]
    for line in body.splitlines():
        line = line.strip()
        if line.startswith("{"):
            a, b = [int(x.strip()) for x in line.strip("{ },").split(",")]
            anims.append((a, b))
    files = {}
    body = txt[txt.index("k_dmsTabFiles[] = {"):]
    body = body[:body.index("};")]
    for line in body.splitlines():
        line = line.strip()
        if not line.startswith("{"):
            continue
        # { "NAME", first, count, animFirst, animCount, "MAPANM"|NULL, base },
        parts = [p.strip() for p in line.strip("{ },").split(",")]
        name = parts[0].strip('"')
        if name == "NULL":
            continue                   # the terminator row
        first, count = int(parts[1]), int(parts[2])
        afirst, acount = int(parts[3]), int(parts[4])
        anm = None if parts[5] == "NULL" else parts[5].strip('"')
        base = int(parts[6])
        files[name] = {
            "rows": rows[first:first + count],
            "anims": anims[afirst:afirst + acount],
            "mapAnm": anm,
            "baseKf": base,
        }
    return files


def q12(v):
    # the source literals are q19_12: round(v * 4096) (fixed_point.h Q12())
    return int(round(v * 4096.0))


def open_driver_rows():
    """OPEN's rows — not in the generated table (it has its own full
    sub-machine driver in sh1_dms.c); the table form of sh1_dms.c's
    compiled s_openDriver (the same rate laws room_cutscene_table.json
    carries for MAP0_S00 + the resolved SetState statuses)."""
    return {
        "rows": [(q12(a), q12(b), q12(c)) for a, b, c in OPEN_RATES],
        "anims": [(q12(a), b) for a, b in OPEN_ANIMS],
        "mapAnm": OPEN_MAPANM[0],
        "baseKf": OPEN_MAPANM[1],
    }


def boot_sites():
    """the per-DMS boot-site citation (room_cutscene_table.json: the
    Fs_QueueStartRead line that queues the file) + the file index."""
    cut = json.load(open(CUT_TABLE))
    out = {}
    for ov, rows in cut.get("overlays", {}).items():
        for row in rows:
            key = str(row.get("dms", "")).upper()
            if key.endswith(".DMS"):
                key = key[:-4]
            boot = (row.get("boot") or {}).get("site") or ""
            out.setdefault(key, (boot, row.get("fileIdx")))
    return out


# ------------------------------------------------------------ embed --
def load_driver_semantics():
    """tools/driver_semantics.json — the gen_driver_semantics.py output
    (absent => the empty corpus: the embed degrades to the W114-R2 shape
    and says so in each driver node's gaps note)."""
    if not os.path.isfile(SEM_JSON):
        return {"drivers": {}}
    return json.load(open(SEM_JSON))


def semantics_fields(name, sem):
    """the W122 pinned-schema extension fields for one DMS: msgs[],
    charaStates[], spawns[], waits[] (+ sfxCalls[], audioArrays[],
    msgTexts{}, gaps[] — the documented additive provenance).

    The PINNED SHAPE (AGENT_CONTEXT.md):
      msgs[]        : { "step", "msgIdx", "audioCmds": [...],
                        "audioArr": "D_800E14E8", "text": "...",
                        "cite": "...", "fn": "...", "overlay": "...",
                        "audioIdxVar": "...", "audioIdxReset": "...",
                        "plain": true }   (plain = the audio-less
                        Event_DisplayMapMsg gate; audioCmds: [])
      charaStates[] : { "step", "target": "PLAYER"|"NPC0"|...,
                        "state": <s16>, "cite" }
      spawns[]      : { "step", "chara", "x": Q12m, "z": Q12m,
                        "angle", "cite", "kind" }
      waits[]       : { "step", "seconds": Q12 }
    plus the additive: sfxCalls[] (the direct SD_Call sites — the
    documented emission choice), audioArrays{} (the per-symbol BIN
    provenance: va/count/how/cite), msgTexts{} (the raw MAP_MESSAGES
    strings + the table rows) and gaps[] (the honest extraction gaps).
    """
    entry = (sem.get("drivers") or {}).get(name)
    if not entry:
        return None
    msgs = []
    for m in entry.get("msgs", []):
        row = {
            "step": m["step"],
            "msgIdx": m.get("msgIdx"),
            "audioCmds": list(m.get("audioCmds") or []),
            "audioArr": m.get("audioArr"),
            "cite": m["cite"],
            "fn": m["fn"],
            "overlay": m["overlay"],
            # W127/F3: the row's driver-fn group (the sequential
            # sub-drivers AQRM/LAST5/PARK — the walk keys (fnGroup,
            # step), never a flat step space)
            "fnGroup": m.get("fnGroup", 0),
            # W127/F9: the READ-PAST TAIL — the u16s past the array's
            # end in the overlay .data (the engine's u8 audioIdx cursor
            # keeps reading: NURSE1's 13th page-finish fires 4665 =
            # D_800E1500's first entry — the adjacent array)
            "audioAdjacent": list(m.get("audioAdjacent") or []),
        }
        if m.get("audioIdxVar"):
            row["audioIdxVar"] = m["audioIdxVar"]
        if m.get("audioIdxReset"):
            row["audioIdxReset"] = m["audioIdxReset"]
        if m.get("plain"):
            row["plain"] = True
            row["audioArr"] = None
        # the message TEXT (bytes verbatim from the overlay BIN's
        # MAP_MESSAGES table, JSON-escaped — the ~J/~N/~E language)
        text = entry.get("texts", {}).get(
            "%s|%s" % (m["overlay"], m.get("msgIdx")))
        if text is not None and not isinstance(text, dict):
            row["text"] = text
        # W122-A4: the FULL page list — the message's consecutive
        # strings until the ~E page (map_msg.c's g_MapMsg_CurrentIdx++
        # walk; ONE audioCmd fires per page Finish — the monologue law).
        # W127/F4: the engine's chain is UNBOUNDED (map_msg.c:229-283) —
        # the extractor's 64-page honest bound (was 8; 17 rows were
        # truncated).
        pages = m.get("pages") or []
        if pages:
            row["pages"] = list(pages)
            if pages and "~E" not in pages[-1] and len(pages) >= 64:
                row["pagesTruncated"] = True
        msgs.append(row)
    fields = {
        # W127/F3: THE FN GROUPS — the ordered content-deduped driver-fn
        # list (the sequential sub-drivers walk fn1's graph then hand off
        # to fn2's step 0; the twin overlays collapse to one group).
        "fnGroups": [{"fn": g["fn"], "overlay": g["overlay"]}
                     for g in entry.get("fnGroups", [])],
        "msgs": msgs,
        "charaStates": [{"step": c["step"], "target": c["target"],
                         "state": c["state"], "cite": c["cite"],
                         "fn": c["fn"], "overlay": c["overlay"],
                         "fnGroup": c.get("fnGroup", 0)}
                        for c in entry.get("charaStates", [])],
        "spawns": [dict(s) for s in entry.get("spawns", [])],
        "waits": [{"step": w["step"], "seconds": w["seconds"],
                   "secondsF": w.get("secondsF"),
                   "incSubStep": w.get("incSubStep"),
                   "raw": w.get("raw"), "cite": w["cite"],
                   "fn": w["fn"], "overlay": w["overlay"],
                   "fnGroup": w.get("fnGroup", 0)}
                  for w in entry.get("waits", [])],
        "sfxCalls": [dict(s) for s in entry.get("sfxCalls", [])],
        # W122-A4: the player-walk gate fields — the timer rows with the
        # VERBATIM bools, the immediate fall-through markers, the fade /
        # crossfade gates and the END (stepReset) markers.
        "timerSteps": [{"step": t["step"], "fromQ12": t["fromQ12"],
                         "rateQ12": t["rateQ12"], "capQ12": t["capQ12"],
                         "clampToEnd": t.get("clampToEnd"),
                         "autoAdvance": t.get("autoAdvance"),
                         "cite": t["cite"], "fn": t["fn"],
                         "overlay": t["overlay"],
                         "fnGroup": t.get("fnGroup", 0)}
                        for t in entry.get("timerSteps", [])],
        # W127/F3: the flat step lists carry the fn group per row (the
        # walk keys (fnGroup, step)); the legacy INT form stays as the
        # backward-compat twin (a pre-W127 embed reads the same)
        "stepInc": [{"step": s["step"],
                     "fnGroup": s.get("fnGroup", 0),
                     "gated": s.get("gated", False)}
                    for s in entry.get("stepInc", [])],
        "fades": [{"step": f["step"], "cmd": f.get("cmd"),
                   "fadeOut": f.get("fadeOut"),
                   "fadeType": f.get("fadeType"),
                   "fadeTimestepQ12": f.get("fadeTimestepQ12"),
                   "fadeTimestepF": f.get("fadeTimestepF"),
                   "incSubStep": f.get("incSubStep"),
                   "cite": f["cite"], "fn": f["fn"],
                   "overlay": f["overlay"],
                   "fnGroup": f.get("fnGroup", 0)}
                  for f in entry.get("fades", [])],
        "crossfades": [{"step": c["step"],
                        "fnGroup": c.get("fnGroup", 0)}
                       for c in entry.get("crossfades", [])],
        "stepReset": [{"step": s["step"],
                       "fnGroup": s.get("fnGroup", 0)}
                      for s in entry.get("stepReset", [])],
        # W127: THE JUMP LAW — every SysWork_StateStepSet(0,N) MAIN-step
        # re-point, `cond`-classed (unconditional/pad-skip/savegame/audio/
        # timer/counter) + the verbatim guard; target -1/NO_VALUE = the
        # END. And the AUDIO-STREAMING GATES (class none = the step
        # advances when no XA line streams; playing = advances when one
        # does). The walk consults both; the gated stepInc markers carry
        # `gated` so the gate owns the advance.
        "stepSet": [{"step": s["step"], "target": s.get("target"),
                     "cond": s.get("cond"), "guard": s.get("guard"),
                     "targetRaw": s.get("targetRaw"),
                     "cite": s["cite"], "fn": s["fn"],
                     "overlay": s["overlay"],
                     "fnGroup": s.get("fnGroup", 0)}
                    for s in entry.get("stepSet", [])],
        "audioGates": [{"step": g["step"], "class": g.get("class"),
                        "cmp": g.get("cmp"), "state": g.get("state"),
                        "cite": g["cite"], "fn": g["fn"],
                        "overlay": g["overlay"],
                        "fnGroup": g.get("fnGroup", 0)}
                       for g in entry.get("audioGates", [])],
        # W127/F5: THE NPC-SLOT ATTRIBUTION — the drivers' own
        # Dms_CharacterTransformGet(&NPC_CHARA(n), ..., "NAME") reads
        # (the engine's own statement of which chara each slot carries)
        # + the Chara_ModelCharaIdClear slot frees (the spawn timeline).
        "dmsReads": [{"step": r["step"], "npc": r["npc"],
                      "name": r["name"], "cite": r["cite"],
                      "fn": r["fn"], "overlay": r["overlay"],
                      "fnGroup": r.get("fnGroup", 0)}
                     for r in entry.get("dmsReads", [])],
        "charaClears": [{"step": r["step"], "npc": r["npc"],
                         "cite": r["cite"], "fn": r["fn"],
                         "overlay": r["overlay"],
                         "fnGroup": r.get("fnGroup", 0)}
                        for r in entry.get("charaClears", [])],
        # W127/F8: THE AWAIT-ANIM GATES — Event_CharaAnimPlayToEnd /
        # CharaAnimCmd_AwaitAnimEnd (the step holds until the chara's
        # playback reaches End, events_util.c:110-133/:715-731).
        "awaitAnims": [{"step": r["step"], "target": r["target"],
                        "state": r.get("state"), "form": r.get("form"),
                        "cite": r["cite"], "fn": r["fn"],
                        "overlay": r["overlay"],
                        "fnGroup": r.get("fnGroup", 0)}
                       for r in entry.get("awaitAnims", [])],
        # W127/F11: THE DIRECT TIMER WRITES — g_Cutscene_Timer = Q12(x)
        # (the case body's own assignment, map7_s01_2.c:296 NURSE1
        # case 8's 21.0f).
        "timerSets": [{"step": r["step"], "var": r["var"],
                       "valueQ12": r["valueQ12"],
                       "valueF": r.get("valueF"),
                       "cite": r["cite"], "fn": r["fn"],
                       "overlay": r["overlay"],
                       "fnGroup": r.get("fnGroup", 0)}
                      for r in entry.get("timerSets", [])],
        "audioArrays": {k: dict(v) for k, v in
                        entry.get("arrays", {}).items()},
        "msgTexts": {k: (v if isinstance(v, str) else dict(v))
                    for k, v in entry.get("texts", {}).items()},
        "gaps": list(entry.get("gaps", [])),
        "driverFns": list(entry.get("driverFns", [])),
        "overlays": list(entry.get("overlays", [])),
        "semanticsLaw": SEM_LAW,
    }
    if not entry.get("gaps"):
        fields["gaps"] = []
    if name == "OPEN":
        fields["gaps"] = fields["gaps"] + [
            "OPEN: the driver fn (MapEvent_CutsceneOpening, map0_s00_2.c:"
            "72-234) is the DMS boot + walk only — the intro's message/"
            "audio sites live in the FOLLOW-ON map-event fns (MapEvent_"
            "CutsceneCherylSpotted etc., map0_s00_2.c:409-1170), outside "
            "the table's driver corpus; the PoC player's compiled s_openDriver "
            "(sh1_dms.c) walks them (the OPEN_DRIVER_LAW)."]
    return fields


def build_cutscenes_block(by_room_subset):
    """the SH1X.cutscenes object for the given rooms' DMS files."""
    drtab = parse_dr_tab_h()
    opens = open_driver_rows()
    boots = boot_sites()
    sem = load_driver_semantics()
    block = {}
    for room in sorted(by_room_subset):
        for name in sorted(by_room_subset[room]):
            src = os.path.join(ANIM, name + ".DMS")
            raw = open(src, "rb").read()
            boot, fileIdx = boots.get(name, ("", None))
            node = {
                "dmsBytes": base64.b64encode(raw).decode("ascii"),
                "dmsSize": len(raw),
                "dmsSha256": hashlib.sha256(raw).hexdigest(),
                "law": LAW_TMPL.format(boot=boot or "(the table's boot site)",
                                       NAME=name,
                                       fileIdx=fileIdx if fileIdx is not None
                                       else "?"),
            }
            if name == "OPEN":
                d = opens
                node["driver"] = {
                    "rows": [{"fromQ12": a, "rateQ12": b, "capQ12": c}
                             for a, b, c in d["rows"]],
                    "anims": [{"atQ12": a, "status": s} for a, s in d["anims"]],
                    "mapAnm": {"name": d["mapAnm"], "baseKf": d["baseKf"]},
                    "law": OPEN_DRIVER_LAW,
                }
            else:
                d = drtab.get(name)
                if d is None:
                    # the three not-yet-extracted files (HIDDEN1/KITCHEN1/
                    # LAST12 per gen_cutscene_drivers' fallback law): the
                    # driver node carries the empty schedule — a fresh
                    # consumer rides the single-rate fallback, exactly the
                    # compiled-table contract.
                    node["driver"] = {
                        "rows": [], "anims": [],
                        "mapAnm": None, "baseKf": 0,
                        "law": DRIVER_LAW + (" This file has no extracted "
                                             "rows yet (the gen_cutscene_"
                                             "drivers fallback law)."),
                    }
                else:
                    node["driver"] = {
                        "rows": [{"fromQ12": a, "rateQ12": b, "capQ12": c}
                                 for a, b, c in d["rows"]],
                        "anims": [{"atQ12": a, "status": s}
                                  for a, s in d["anims"]],
                        "mapAnm": ({"name": d["mapAnm"],
                                    "baseKf": d["baseKf"]}
                                   if d["mapAnm"] else None),
                        "law": DRIVER_LAW,
                    }
            # W122-A3: the pinned driver-semantics extension — msgs[]/
            # charaStates[]/spawns[]/waits[] (+ sfxCalls[] and the
            # provenance) merge into the SAME driver node; rows[]/anims[]/
            # mapAnm stay exactly as-is above.
            semf = semantics_fields(name, sem)
            if semf is not None:
                node["driver"].update(semf)
            else:
                node["driver"]["semanticsGaps"] = [
                    "no tools/driver_semantics.json entry for %s (the "
                    "gen_driver_semantics sweep did not cover it)" % name]
            block[name] = node
    return block


def embed_room(glb_path, names, write=True):
    """embed one room GLB; returns (old_size, new_size, changed, report[])."""
    js_b, bin_b = read_glb(glb_path)
    js = json.loads(js_b.rstrip(b" "))
    old_size = os.path.getsize(glb_path)
    bin_md5 = hashlib.md5(bin_b).hexdigest()
    sh = (js.get("scenes") or [{}])[0].get("extras", {})
    shx = sh.get("SH1X")
    if not isinstance(shx, dict):
        raise SystemExit(f"{glb_path}: no scenes[0].extras.SH1X to extend")
    shx["cutscenes"] = build_cutscenes_block({os.path.basename(glb_path)[:-4]:
                                              names})
    new_js_b = serialize_json(js)
    # the walk gate: ONLY /scenes[0]/extras/SH1X/cutscenes may differ
    d = walk_diff(json.loads(js_b.rstrip(b" ")), js)
    bad = [x for x in d if not x[0].startswith(
        "/scenes[0]/extras/SH1X/cutscenes")]
    if bad:
        for x in d:
            print("   DIFF", x[0], x[1], str(x[2])[:40], "->", str(x[3])[:40])
        raise SystemExit(f"{glb_path}: UNEXPECTED differences - refusing to write")
    if not d:
        return old_size, old_size, False, ["already current"]
    if not write:
        return old_size, old_size, True, ["(dry-run) would embed %d cutscene(s)"
                                          % len(names)]
    total = 12 + 8 + len(new_js_b) + (8 + len(bin_b) if bin_b else 0)
    out = struct.pack("<III", GLTF_MAGIC, 2, total)
    out += struct.pack("<II", len(new_js_b), CHUNK_JSON) + new_js_b
    if bin_b:
        out += struct.pack("<II", len(bin_b), CHUNK_BIN) + bin_b
    tmp = glb_path + ".w114r2.tmp"
    with open(tmp, "wb") as f:
        f.write(out)
    os.replace(tmp, glb_path)
    # ---- validate AFTER the swap: re-parse, BIN md5, the payload round-trip
    js2_b, bin2 = read_glb(glb_path)
    js2 = json.loads(js2_b.rstrip(b" "))
    if hashlib.md5(bin2).hexdigest() != bin_md5:
        raise SystemExit(f"{glb_path}: BIN chunk changed - CORRUPT WRITE")
    cs2 = (((js2.get("scenes") or [{}])[0].get("extras", {})
            .get("SH1X") or {}).get("cutscenes") or {})
    if set(cs2.keys()) != set(names):
        raise SystemExit(f"{glb_path}: the embedded cutscene set is wrong")
    for name in names:
        node = cs2[name]
        raw2 = base64.b64decode(node["dmsBytes"])
        src = open(os.path.join(ANIM, name + ".DMS"), "rb").read()
        if raw2 != src:
            raise SystemExit(f"{glb_path}: {name}.dmsBytes round-trip differs "
                             "from the rip file")
        if node["dmsSize"] != len(src):
            raise SystemExit(f"{glb_path}: {name}.dmsSize is wrong")
    new_size = os.path.getsize(glb_path)
    return old_size, new_size, True, [f"embedded {len(names)} cutscene(s): "
                                      f"{', '.join(sorted(names))}"]


def main():
    args = sys.argv[1:]
    dry = "--dry-run" in args
    only = None
    if "--rooms" in args:
        only = set(args[args.index("--rooms") + 1].split(","))
    glb_dir = os.path.join(ROOT, "glbs_all")
    if "--glb-dir" in args:
        glb_dir = os.path.join(ROOT, args[args.index("--glb-dir") + 1])
    pairs, by_room = dms_room_map()
    rooms = sorted(by_room)
    if only:
        unknown = only - set(rooms)
        if unknown:
            raise SystemExit("--rooms unknown: %s (the corpus rooms are %s)"
                             % (",".join(sorted(unknown)), ",".join(rooms)))
        rooms = [r for r in rooms if r in only]
    if not rooms:
        raise SystemExit("no rooms with DMS cutscenes (the DMS corpus is "
                         "absent or the tables are missing)")
    print("glb_dms_embed.py (W114-R2): %d DMS file(s) -> %d room(s), "
          "glb dir %s%s" % (len(pairs), len(rooms), glb_dir,
                            " (DRY RUN)" if dry else ""))
    grand_old = grand_new = 0
    for room in rooms:
        path = os.path.join(glb_dir, room + ".glb")
        if not os.path.isfile(path):
            print(f"  {room}: GLB MISSING at {path} - SKIPPED (the "
                  f"RUN_CUTSCENES degradation contract)")
            continue
        old, new, changed, report = embed_room(path, by_room[room],
                                                write=not dry)
        grand_old += old
        grand_new += new
        delta = new - old
        print("  %s: %s" % (room, "; ".join(report)))
        if changed:
            if dry:
                print("    (dry-run: %d B, %d cutscene(s) would be embedded)"
                      % (old, len(by_room[room])))
            else:
                print("    %d B -> %d B (delta %+d B, BIN md5 verified, "
                      "payload round-trip verified)" % (old, new, delta))
    print("TOTAL: %d B -> %d B across the touched GLBs (delta %+d B)"
          % (grand_old, grand_new, grand_new - grand_old))
    return 0


if __name__ == "__main__":
    sys.exit(main())
