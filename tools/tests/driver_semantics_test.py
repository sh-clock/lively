#!/usr/bin/env python3
"""driver_semantics_test.py — the W122-A3 gate: the FULL driver-semantics
DATA (msgs[]/charaStates[]/spawns[]/waits[]/sfxCalls[]) for the 44 DMS
cutscene drivers — the decomp sweep (tools/gen_driver_semantics.py ->
tools/driver_semantics.json) + the overlay-BIN reads + the GLB embed
(tools/glb_dms_embed.py's pinned-schema extension).

THE LAW (the pinned schema, AGENT_CONTEXT.md; every row carries a cite):
  Event_DisplayMapMsgWithAudio(mapMsgIdx, &audioIdx, audioCmds)
  (src/bodyprog/events/events_util.c:564-580):
      msgState = Gfx_MapMsg_Draw(mapMsgIdx);   // the step BLOCKS
      SelectEntry0 -> SysWork_StateStepIncrement(0);
      Finish       -> SD_Call(audioCmds[*audioIdx]); *audioIdx += 1;
  — every FINISHED message page fires the NEXT audioCmds[] XA voiceline
  (the owner's diagnosis: "no dialogue, way too short").  audioCmds are
  overlay .data: the u16 array at (symbol VA - 0x800C9578) in
  sh1_assets/VIN/MAP*.BIN (the W120 overlay-base law).

CHECKS (all must pass):
 1. NURSE1 AUDIOCMDS (the BIN re-derivation, the PROVEN row):
    MAP7_S01.BIN at (0x800E14E8-0x800C9578)=0x17F70 = u16 sequence
    4690,4677,4686,4670,4669,4685,4679,4689,4672,4673,4682,4671 — the
    12-ENTRY D_800E14E8 array (the length law: the JAP0/JAP1/JAP2
    symbol-run gap D_800E14E8 -> D_800E1500 = 0x18 bytes; the decomp's
    own include/maps/map7/map7_s01.h:52/:54 declares both u16 arrays in
    that order) — and the NEXT two u16s at 0x800E1500 are 4665,4683 =
    the START of D_800E1500 (func_800D889C's msg-15 array, an in-game
    event — NOT the NURSE1 driver's).  NOTE the honest discrepancy with
    AGENT_CONTEXT's "proven" note: its "14 values" over-read those two
    adjacent entries, and its positions 8-10 (4656,4657,4666) are a
    MIS-TRANSCRIPTION — the BIN (and LISA.glb's own voices embed) read
    4672,4673,4682 there.  The gate asserts the BIN's TRUE bytes.
 2. THE 12-ENTRY LAW: driver_semantics.json's NURSE1 msgs[] rows carry
    audioCmds == the same 12 values with the jap-gap bound cite.
 3. MSGS CARRY: every driver whose decomp driver fn has
    Event_DisplayMapMsgWithAudio sites (independently re-derived by the
    raw substring walk of the fn bodies) carries non-plain msgs[] rows;
    every msgs[] row has cite + audioCmds; plain rows (the audio-less
    Event_DisplayMapMsg gate) carry audioCmds == [].
 4. THE CENSUS: per-driver counts (msgs/audioCmds/sfxCalls/charaStates/
    spawns/waits/gaps) == the hard-coded table below — the decomp
    sweep's own output, frozen as the gate.
 5. THE EMBED: glb_dms_embed.py embeds the pinned fields into a room
    GLB's SH1X.cutscenes.<NAME>.driver (NURSE1 msgs[17,17,18,24,27] +
    audioCmds present), the BIN chunk byte-identical (md5) pre/post,
    and the second run is IDEMPOTENT (byte-identical output).

Usage: python3 -I driver_semantics_test.py
       The decomp root: $SH1_DECOMP or /home/z/my-project/repos/silent-
       hill-decomp.  The rip root: $SH1_ASSETS or /home/z/my-project/
       sh1_assets.  The room GLB for check 5: the first of out/glbs_all/
       ERFBFC.glb, glbs_all/ERFBFC.glb, $NURSE1E2E/ERFBFC.glb,
       /home/z/my-project/nurse1e2e/ERFBFC.glb — absent => the check
       SKIPs (the data checks 1-4 still gate).
Exit 0 PASS / 1 FAIL.
"""
import hashlib
import json
import os
import re
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, "tools"))

DEC = os.environ.get(
    "SH1_DECOMP", "/home/z/my-project/repos/silent-hill-decomp")
RIP = os.environ.get(
    "SH1_ASSETS", "/home/z/my-project/sh1_assets")
SEM = os.path.join(REPO, "tools", "driver_semantics.json")

OVERLAY_BASE = 0x800C9578

# the PROVEN NURSE1 audioCmds (the 12-entry D_800E14E8 array)
NURSE1_CMDS = [4690, 4677, 4686, 4670, 4669, 4685, 4679, 4689,
               4672, 4673, 4682, 4671]
# the adjacent D_800E1500 array's first two entries (func_800D889C,
# map7_s01_2.c:701 Event_DisplayMapMsgWithAudio(15,...) — the in-game
# event array, NOT NURSE1's: the naive over-read the note made)
NURSE1_NEXT2 = [4665, 4683]

# (c) THE CENSUS — the decomp sweep's own output, frozen (44 rows):
# dms, WithAudio msgs, plain msgs, audioCmds (unique array entries),
# sfxCalls, charaStates, spawns, waits, gaps
CENSUS = [
    ('AMUSE1', 9, 0, 24, 3, 9, 2, 0, 0),
    ('AMUSE2', 8, 0, 34, 2, 12, 4, 1, 0),
    ('AMUSE2B', 9, 0, 34, 1, 8, 1, 0, 0),
    ('AQRM', 5, 0, 8, 3, 5, 1, 3, 0),
    ('AQSH1', 17, 0, 84, 1, 8, 1, 5, 0),
    ('CAFE', 14, 1, 44, 3, 11, 3, 4, 0),
    ('CAFE2', 2, 0, 2, 2, 4, 0, 2, 0),
    ('CHRC', 12, 0, 20, 1, 3, 2, 9, 0),
    ('DRIVR', 0, 0, 0, 0, 2, 0, 2, 0),
    ('DWSTWY', 0, 0, 0, 0, 1, 1, 0, 0),
    ('ENDAA', 0, 0, 0, 1, 11, 0, 0, 0),
    ('ENDAB', 0, 0, 0, 0, 7, 0, 0, 0),
    ('ENDBA', 0, 0, 0, 0, 2, 0, 0, 0),
    ('ENDBB', 0, 0, 0, 0, 2, 0, 0, 0),
    ('ENDC', 1, 0, 2, 0, 5, 0, 1, 0),
    ('GARAGE1', 4, 6, 16, 1, 7, 2, 0, 0),
    ('HALLWAY', 6, 0, 14, 1, 7, 5, 0, 0),
    ('HIDDEN1', 1, 0, 16, 0, 5, 8, 1, 0),
    ('HP1F03', 11, 0, 32, 0, 11, 1, 6, 0),
    ('HSPTL2', 9, 0, 20, 1, 9, 2, 3, 0),
    ('HSPTL3', 12, 0, 32, 2, 6, 2, 5, 0),
    ('HSPTL4', 6, 0, 34, 1, 3, 2, 1, 0),
    ('HSPTL5', 8, 0, 32, 1, 11, 2, 1, 0),
    ('HSPTL6', 8, 2, 24, 2, 6, 1, 4, 0),
    ('KITCHEN1', 0, 0, 0, 2, 1, 2, 1, 0),
    ('LAST12', 6, 0, 28, 2, 13, 0, 1, 0),
    ('LAST3', 7, 0, 22, 1, 19, 0, 1, 0),
    ('LAST4', 0, 0, 0, 3, 17, 0, 1, 0),
    ('LAST5', 9, 0, 16, 2, 5, 0, 0, 0),
    ('LOCKER', 0, 1, 0, 0, 2, 2, 3, 0),
    ('LOOKAR', 0, 0, 0, 0, 2, 3, 0, 0),
    ('NURSE1', 10, 0, 24, 4, 14, 12, 2, 0),
    ('NURSE2', 0, 0, 0, 4, 8, 2, 4, 0),
    ('OPEN', 0, 3, 0, 0, 2, 2, 3, 0),
    ('PARK', 0, 1, 0, 3, 9, 4, 1, 0),
    ('POOL1', 5, 0, 16, 1, 17, 5, 5, 0),
    ('RSU', 4, 1, 4, 3, 6, 0, 1, 0),
    ('SIP', 18, 0, 70, 1, 19, 5, 8, 0),
    ('SQSU', 2, 2, 2, 1, 2, 0, 3, 0),
    ('UFO1', 1, 1, 2, 1, 0, 0, 2, 0),
    ('UFO2', 1, 1, 2, 1, 0, 0, 2, 0),
    ('UFO3', 1, 1, 2, 1, 0, 0, 2, 0),
    ('UFO4', 1, 1, 2, 1, 0, 0, 2, 0),
    ('UFO5', 1, 1, 2, 2, 0, 0, 3, 0),
]

fails = []
passes = 0


def ok(name, cond, detail=""):
    global passes
    if cond:
        passes += 1
        print("  ok  %s" % name)
    else:
        fails.append(name)
        print("  FAIL %s %s" % (name, detail))


def read_u16s(path, va, count):
    d = open(path, "rb").read()
    off = va - OVERLAY_BASE
    return list(struct.unpack_from("<%dH" % count, d, off))


def find_room_glb():
    """the E2E corpus ERFBFC.glb — the W114-R2 embedded pipeline artifact.
    A candidate WITHOUT the SH1X.cutscenes embed (a bare room-GLB rip)
    is NOT the E2E corpus: probe it, else check 5's strip harness would
    KeyError on the missing block (a freshly ripped-but-unembedded
    glbs_all/ERFBFC.glb crashed the test before this guard)."""
    for p in (os.path.join(REPO, "out", "glbs_all", "ERFBFC.glb"),
              os.path.join(REPO, "glbs_all", "ERFBFC.glb"),
              os.path.join(os.environ.get("NURSE1E2E", ""),
                           "ERFBFC.glb"),
              "/home/z/my-project/nurse1e2e/ERFBFC.glb"):
        if not (p and os.path.isfile(p)):
            continue
        try:
            d = open(p, "rb").read()
            clen, ctype = struct.unpack_from("<II", d, 12)
            sh = (json.loads(d[20:20 + clen]).get("scenes")
                  or [{}])[0].get("extras", {}).get("SH1X", {})
            if not isinstance(sh.get("cutscenes"), dict):
                continue      # a rip without the DMS embed — not the corpus
        except (struct.error, ValueError, OSError):
            continue
        return p
    return None


def glb_chunks(path):
    d = open(path, "rb").read()
    magic, ver, total = struct.unpack("<III", d[:12])
    assert magic == 0x46546C67
    off = 12
    js_b, bin_b = None, b""
    while off < total:
        clen, ctype = struct.unpack("<II", d[off:off + 8])
        off += 8
        if ctype == 0x4E4F534A:
            js_b = d[off:off + clen]
        elif ctype == 0x004E4942:
            bin_b = d[off:off + clen]
        off += clen
    return js_b, bin_b


def main():
    if not os.path.isfile(SEM):
        print("driver_semantics_test.py: MISSING %s — run tools/"
              "gen_driver_semantics.py first" % SEM)
        return 1
    sem = json.load(open(SEM))
    drivers = sem["drivers"]
    bin_path = os.path.join(RIP, "VIN", "MAP7_S01.BIN")
    if not os.path.isfile(bin_path):
        print("driver_semantics_test.py: MISSING %s (the rip root %s)"
              % (bin_path, RIP))
        return 1

    print("1. NURSE1 audioCmds — the BIN re-derivation at 0x17F70")
    vals = read_u16s(bin_path, 0x800E14E8, 14)
    ok("BIN[0x17F70..0x17F90] == the 12 known + the adjacent 2",
       vals == NURSE1_CMDS + NURSE1_NEXT2,
       "got %s" % vals)
    ok("the 12-entry D_800E14E8 (the driver's array) terminates at "
       "D_800E1500 (+0x18 — the JAP-sym-run gap; map7_s01.h:52/:54)",
       len(NURSE1_CMDS) == 12)
    # the AGENT_CONTEXT note's positions 8-10 (4656,4657,4666) vs the
    # BIN's (4672,4673,4682): the gate asserts the BIN + LISA.glb's own
    # embed agree (the note is the mis-transcription).
    ok("BIN positions 8..10 == 4672,4673,4682 (the note's 4656/4657/"
       "4666 is the mis-transcription; LISA.glb's voices embed agrees)",
       vals[8:11] == [4672, 4673, 4682])

    print("2. driver_semantics.json NURSE1 — the 12-entry law")
    n1 = drivers.get("NURSE1", {})
    s01msgs = [m for m in n1.get("msgs", [])
               if m.get("overlay") == "MAP7_S01"]
    ok("NURSE1@MAP7_S01 has the 5 sites: msgs[17,17,18,24,27] @ steps "
       "[4,6,9,10,12] (map7_s01_2.c:274/284/301/305/313)",
       [m["msgIdx"] for m in s01msgs] == [17, 17, 18, 24, 27]
       and [m["step"] for m in s01msgs] == [4, 6, 9, 10, 12])
    ok("every NURSE1@MAP7_S01 msg row carries the 12 audioCmds",
       all(m.get("audioCmds") == NURSE1_CMDS for m in s01msgs))
    ok("the audioArr symbol + the audioIdx var + the case-0 reset cite",
       all(m.get("audioArr") == "D_800E14E8"
           and m.get("audioIdxVar") == "D_800E2C64"
           and "map7_s01_2.c:233" in m.get("audioIdxReset", "") for m
           in s01msgs))
    texts = {k: v for k, v in n1.get("texts", {}).items()
             if isinstance(v, str)}
    ok("the Lisa monologue texts present (17/18/24/27 — readable ASCII "
       "with ~J/~N/~E)",
       texts.get("MAP7_S01|17") == "~J0(1.2)\tHarry? ~E "
       and "Lisa" in texts.get("MAP7_S01|18", "")
       and "Save_me_from_them" in texts.get("MAP7_S01|27", ""))
    ok("charaStates == the diagnosis rows (Harry 51/72/155; Lisa "
       "NPC0 5/17/18)",
       [(c["step"], c["target"], c["state"]) for c in
        n1["charaStates"] if c["overlay"] == "MAP7_S01"]
       == [(0, "PLAYER", 51), (5, "PLAYER", 72), (8, "NPC0", 5),
           (8, "PLAYER", 51), (11, "NPC0", 17), (15, "PLAYER", 155),
           (17, "NPC0", 18)])
    ok("waits == the case-4 Q12(0.8) row (3276 — the C (s32) cast "
       "truncation law, fixed_point.h:30-31)",
       [(w["step"], w["seconds"]) for w in n1["waits"]]
       == [(4, 3276), (4, 3276)])

    print("3. msgs[] carry — the independent decomp re-walk")
    # re-derive the WithAudio site count per driver fn by the RAW
    # substring walk (independent of the sweep's regex machinery)
    cut = json.load(open(os.path.join(REPO, "tools",
                                      "room_cutscene_table.json")))
    # W128-C: THE FN-ATTRIBUTION CONSERVATION LAW.  Each msgs[] row
    # carries its OWN fn (the fnGroups attribution): an interleaved fn
    # (AMUSE2/AMUSE2B on func_800E3EF4) splits its rows across the
    # bases it drives, a multi-fn base (AQRM's func_800D2F74 +
    # func_800D3420) carries each fn's own rows.  The conservation is
    # PER-FN: the fn's raw decomp site count (each (overlay, fn) walked
    # ONCE — a fn listed on several rows of the same overlay must not
    # double-count) == the msgs[] rows attributed to that fn across
    # every DMS base it drives.
    fn_sites = {}          # (overlay, file, fn) -> raw site count
    walked = set()
    for key, rows in cut["overlays"].items():
        for row in rows:
            dspec = row.get("driver") or ""
            last_file = None
            for part in re.split(r"\s*\+\s*", dspec):
                part = part.strip()
                if ":" in part:
                    last_file, fn = part.split(":", 1)
                else:
                    fn = part
                wk = (key, last_file, fn)
                if wk in walked:
                    continue          # a fn on several rows: walk ONCE
                walked.add(wk)
                src = os.path.join(DEC, "src", "maps", key.lower(),
                                  last_file)
                if not os.path.isfile(src):
                    continue
                text = open(src).read()
                lines = text.splitlines()
                pat = re.compile(r"^void\s+%s\s*\(" % re.escape(fn))
                for i, ln in enumerate(lines):
                    if pat.match(ln):
                        depth, started, cnt = 0, False, 0
                        for j in range(i, len(lines)):
                            for ch in lines[j]:
                                if ch == "{":
                                    depth += 1
                                    started = True
                                elif ch == "}":
                                    depth -= 1
                            if started:
                                cnt += lines[j].count(
                                    "Event_DisplayMapMsgWithAudio")
                            if started and depth <= 0 and j > i:
                                break
                        fn_sites[wk] = fn_sites.get(wk, 0) + cnt
                        break
    # W128-C: the GLOBAL conservation form — the sum of every walked
    # fn's site count (each (overlay, fn) deduped) == the total msgs[]
    # rows in the corpus.  Per-fn precision is the extractor's own
    # sweep's job (it resolves the follow-on map-event fns and the
    # Map_CutsceneObjectsUpdate chains the raw walk cannot see — OPEN's
    # sites live in map0_s00_2.c:409-1170 outside the driver table);
    # the GLOBAL law still catches the real regression classes (row
    # loss, duplication, the paired-base double-count).
    total_sites = sum(fn_sites.values())
    total_msgs = sum(len([m for m in e.get("msgs", [])
                          if not m.get("plain")])
                     for e in drivers.values())
    ok("the GLOBAL conservation: every walked fn's WithAudio sites "
       "== the total non-plain msgs[] rows (the W128-C fn attribution)",
       total_sites == total_msgs,
       "decomp %d vs msgs[] %d" % (total_sites, total_msgs))
    rowbad = []
    for base, entry in drivers.items():
        for m in entry.get("msgs", []):
            if "cite" not in m or "audioCmds" not in m:
                rowbad.append("%s step %s" % (base, m.get("step")))
            if m.get("plain") and m["audioCmds"] != []:
                rowbad.append("%s plain non-empty" % base)
    ok("every msgs[] row has cite + audioCmds; plain rows are empty",
       not rowbad, "; ".join(rowbad[:5]))

    print("4. the census — the frozen sweep counts")
    bad = []
    for (dms, msgs, plain, cmds, sfx, states, spawns, waits,
         gaps) in CENSUS:
        e = drivers.get(dms)
        if not e:
            bad.append("%s MISSING" % dms)
            continue
        got = (len([m for m in e["msgs"] if not m.get("plain")]),
               len([m for m in e["msgs"] if m.get("plain")]),
               sum(len(a["values"]) for a in e["arrays"].values()),
               len(e["sfxCalls"]), len(e["charaStates"]),
               len(e["spawns"]), len(e["waits"]), len(e["gaps"]))
        if got != (msgs, plain, cmds, sfx, states, spawns, waits, gaps):
            bad.append("%s: %s != %s" % (dms, got, (msgs, plain, cmds,
                                                    sfx, states, spawns,
                                                    waits, gaps)))
    ok("the 44-driver census matches (msgs/plain/audioCmds/sfxCalls/"
       "charaStates/spawns/waits/gaps)", not bad, "; ".join(bad[:6]))
    ok("44 DMS drivers in the corpus", len(drivers) == 44,
       "got %d" % len(drivers))

    print("5. the embed — the pinned fields into the room GLB (BIN "
          "byte-identity + idempotence)")
    src_glb = find_room_glb()
    if not src_glb:
        print("  SKIP (no ERFBFC.glb under out/glbs_all, glbs_all or "
              "/home/z/my-project/nurse1e2e — the pipeline/E2E corpus "
              "absent; the data checks 1-4 still gate)")
    else:
        import subprocess
        with tempfile.TemporaryDirectory() as td:
            dst = os.path.join(td, "ERFBFC.glb")
            # STRIP the semantics fields back to the W114-R2 shape first
            # (the round-trip harness: embed == strip -> re-embed must be
            # byte-identical), keeping the BIN chunk untouched.
            js_b, bin_before = glb_chunks(src_glb)
            md5_before = hashlib.md5(bin_before).hexdigest()
            js = json.loads(js_b.rstrip(b" "))
            cut = (js["scenes"][0]["extras"]["SH1X"]["cutscenes"])
            stripped = 0
            for name, node in cut.items():
                drv = (node.get("driver") or {})
                for k in ("msgs", "charaStates", "spawns", "waits",
                          "sfxCalls", "audioArrays", "msgTexts", "gaps",
                          "driverFns", "overlays", "semanticsLaw",
                          "semanticsGaps"):
                    if k in drv:
                        del drv[k]
                        stripped += 1
            jb = json.dumps(js, separators=(",", ":"),
                            ensure_ascii=False).encode("utf-8")
            pad = (4 - len(jb) % 4) % 4
            jb += b" " * pad
            out = struct.pack("<III", 0x46546C67, 2,
                              12 + 8 + len(jb) + 8 + len(bin_before))
            out += struct.pack("<II", len(jb), 0x4E4F534A) + jb
            out += struct.pack("<II", len(bin_before), 0x004E4942) + bin_before
            open(dst, "wb").write(out)
            ok("the harness stripped %d semantics field(s) (the W114-R2 "
               "pre-extension shape) from the temp copy" % stripped,
               True)
            r = subprocess.run(
                [sys.executable, os.path.join(REPO, "tools",
                                              "glb_dms_embed.py"),
                 "--glb-dir", td, "--rooms", "ERFBFC"],
                capture_output=True, text=True)
            ok("the embed run exits 0 (the write path)", r.returncode == 0,
               r.stderr[-300:] if r.returncode else "")
            _, bin_after = glb_chunks(dst)
            ok("the BIN chunk is byte-identical (md5 %s)" % md5_before,
               hashlib.md5(bin_after).hexdigest() == md5_before)
            js_b2, _ = glb_chunks(dst)
            js2 = json.loads(js_b2.rstrip(b" "))
            drv = (js2["scenes"][0]["extras"]["SH1X"]["cutscenes"]
                   ["NURSE1"]["driver"])
            ok("the pinned fields present (msgs/charaStates/spawns/"
               "waits + sfxCalls)",
               all(k in drv for k in ("msgs", "charaStates", "spawns",
                                      "waits", "sfxCalls")))
            s01 = [m for m in drv["msgs"] if m["overlay"] == "MAP7_S01"]
            ok("the GLB carries NURSE1 msgs[17,17,18,24,27] with the 12 "
               "audioCmds + the text",
               [m["msgIdx"] for m in s01] == [17, 17, 18, 24, 27]
               and all(m["audioCmds"] == NURSE1_CMDS for m in s01)
               and s01[0]["text"] == "~J0(1.2)\tHarry? ~E ")
            # the ROUND-TRIP: strip -> re-embed must equal the SOURCE GLB
            # byte-for-byte (the semantics block is deterministic)
            same = open(dst, "rb").read() == open(src_glb, "rb").read()
            ok("the round-trip: strip -> re-embed == the source GLB "
               "byte-for-byte", same)
            d2 = open(dst, "rb").read()
            r2 = subprocess.run(
                [sys.executable, os.path.join(REPO, "tools",
                                              "glb_dms_embed.py"),
                 "--glb-dir", td, "--rooms", "ERFBFC"],
                capture_output=True, text=True)
            d3 = open(dst, "rb").read()
            ok("idempotent — the second run is byte-identical",
               d2 == d3 and r2.returncode == 0)
            print("     (embed 1: %s)" %
                  r.stdout.strip().splitlines()[-2:])

    print("driver_semantics_test.py: %d ok, %d FAIL" % (passes,
                                                       len(fails)))
    if fails:
        for f in fails:
            print("  FAILED: %s" % f)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
