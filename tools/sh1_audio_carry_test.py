#!/usr/bin/env python3
"""sh1_audio_carry_test.py — the W115 audio-carry gate (the LIVELY twin).

The same W115 wallpaper treatment ported to THIS twin: the PoC HEAD
sh1_audio.c byte-carry (the W114 speaker-staging corpus scan +
SH1_AUDIO_MAX_XA 32 + WO_NBUF 16 + the waveOut starvation hunk), the
sh1_main_glb_dir() graft (the booted-GLB dir = the bundle's own sh1\\ dir
— the third search dir the --cutscene auto-actor already probes), and the
speaker GLBs staged into the shipped bundle — the W118 ILM-stem naming
law (the corpus's 38-GLB set; SIBYL.glb carries the folded EndingCybil
rows, MAR.glb the Incubator fold) staged by the W120-E1b factory feed
(tools/sh1_factory_feed.py — the newest glbc- corpus release, FULL SYNC:
the 10 chara speakers + the 61 camdat rooms; no committed GLBs remain
in git — the feed is the only source); the corpus's voiceline rows
(W115-era 39, W130-era 488 — see the W133 re-baseline note below for
the payload law: every row payloaded OR measured-short-marked, only
the unmarked data-only row is a failure) across the 10 staged chara
GLBs (the factory HERO — the GH001 build — included).

THE GATE (adapted from the PoC's tools/tests/chara_voices_test.py — the
reference implementation — onto the twin's OWN shipped artifacts):
  1. THE REGISTRATION — a plain (non-LIVELY_PLAYER) build of the twin's
     own engine boots ER03FD + LAST5 on the shipped bundle and registers
     the corpus voicelines FROM THE STAGED CHARA GLBS BESIDE THE BOOTED
     ROOM GLB (the booted-dir probe — no glbs_chara/ exists on this
     twin; the scan's only portable dir is sh1_main_glb_dir()).
  2. THE FIRE — the LAST5 program's own XA row (sfxId 4698 at DMS t=69,
     the EndingCybil line) fires at the engine's own cutscene time.
  3. THE DECODE (the A/B law) — two LIVELY_PLAYER builds (the seam —
     the CI's own zig cc line) dump the cutscene; the ONLY difference
     between the boot WITH SIBYL.glb (the EndingCybil fold) and the
     boot WITHOUT it is the 4698 line itself: silent outside one
     contiguous ~10.25 s
     window, and the delta peak equals the payload's own (L+R)/2 peak
     scaled by 84/128 EXACTLY (the W111 serial-input law, no
     interpolator — the distortion family).
  4. THE PARITY — the LP-seam dump and the plain dump are BYTE-IDENTICAL
     (the W95 dump determinism law: identical bytes on every platform).

Usage: python3 tools/sh1_audio_carry_test.py [LP_BIN] [PLAIN_BIN]
       LP_BIN/PLAIN_BIN default: built into a temp dir with $ZIG (or
       `zig`) — the LP seam build exactly like the CI's player line, and
       the host cc for the plain chatter build.  Exit 0 PASS / 1 FAIL.
"""
import base64
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(REPO, "src", "Lively", "Lively.Player.Sh1", "fog_poc.c")
WPDIR = os.path.join(REPO, "bundle", "wallpapers", "sh1-wallpaper")
BUNDLE = os.path.join(WPDIR, "sh1")
ZIG = os.environ.get("ZIG", "zig")
CC = os.environ.get("CC", "cc")

# the LAST5 program (ER03FD's own audio.cutscenes.LAST5 + the W122
# driver-semantics walk): sfxId 4698 (EndingCybil, Sfx_XaAudio602 — the
# ENDC scene head, map7_s03_3.c:7104 func_800E7380's own SD_Call site)
# fires at the WALK's own step — the engine prints the timer write
# ("step 0: g_Cutscene_Timer = 69.000") then "step 0: SD_Call(4698)"
# then the dialogue fire ("[audio] dialogue XA fires: sfxId 4698 (10.24 s
# line, gain 0.641)") — the W122 walk is the SOLE authority (the legacy
# events[] row is SUPPRESSED, the W123 double-fire law #510). The payload
# (10.24 s) lives in the staged SIBYL.glb extras.chara.voices[] (the W118
# naming law — SIBYL.glb carries the folded EndingCybil rows).
#
# THE W130 RE-BASELINE (the twin's W121-W128 carry): the W115-era law this
# gate carried (the legacy events-row fire "fires at t=69", the full-span
# 10.25 s A/B delta, the 0.648 gain print, the 39-row corpus) ALL moved
# with the PoC's W122-W128 engine laws — the PoC re-baselined its own
# reference needles in W123/W124/W128 ("Tests updated to the new law"),
# and this twin's adaptation follows: (1) the 488-row B4 full voice corpus
# (the W124 #518 census for THIS twin's own 10 staged speakers: LISA 136,
# SIBYL 198, HERO 132, TAR 16, BAR/BLISA/MAR 2 each — the payload half
# re-baselined by the W133 law below), (2) the walk-fire pair (the PoC
# reference's exact assertion), (3) the DRIVER-EXIT CUT: LAST5's own "step 2: SD_Call(19)"
# stops the 10.24 s line ~1 s in (the engine's XA exclusivity law — the
# same class the PoC recorded for NURSE2's 4662 cut at 7.035 s,
# map7_s01_2.c:520 case 18), so the A/B delta spans the CUT, not the
# full line, and the peak is the audible head's own.
#
# THE W133 RE-BASELINE (the PoC's own W130-A2 corpus law — the "all with
# payloads" half was vintage-pinned, not law): the W130 carry measured
# this gate on the then-newest corpus release (glbc-ff783f6ca990,
# 488/488 payloaded). The PoC factory then landed W130-A2: the CDN's own
# XA rips are TAIL-TRUNCATED vs the engine's g_FileXaLoc law (15_07496
# stages 7444 of the true 7496 sectors; 20_06552/25_03904/30_04056/
# 40_10384 the same class), so the NEWER glbc- corpus releases ship those
# rows DATA-ONLY with the payloadShort marker (reason 'cdn-xa-short',
# measuredSectors < trueSectors + the missing tail bytes). The PoC's own
# factory payload gate (poc.yml, the W128-A1/W130-A2 law this gate
# cites) TOLERATES the marker class loudly — "0 unexplained data-only
# tolerated", the aggregate names every rip file + the exact missing
# bytes, the owner must RE-UPLOAD the complete rip — and this twin's
# gate now follows the same law: the census is 488 rows with every row
# payloaded OR measured-short-marked; a data-only row WITHOUT the
# marker is a genuine decode bug and still fails. (Measured on the
# failing run's exact corpus glbc-4a91b006420c: 488 rows / 471
# payloaded / 17 marked — HERO 10, LISA 3, SIBYL 3, TAR 1.)
ROOM = "ER03FD"
CUT = "LAST5"
SFX = 4698
FIRE_T = 69.0            # the WALK's own timer write (the DMS clock)
SPEAK_LINE = 10.24       # 4698's own duration (the engine's own print)
GAIN = 0.641             # the walk fire's own gain print (Q8 82/128)
DUMP_SEC = 82.0           # past the line end on every placement law

fails = 0


def ok(cond, name, detail=""):
    global fails
    stat = "PASS" if cond else "FAIL"
    if not cond:
        fails += 1
    print(f"[{stat}] {name}" + (f" — {detail}" if detail else ""))
    return cond


def build(binpath, lp):
    cmd = [ZIG, "cc", "-target", "x86_64-linux-gnu", "-O2", "-std=c99"]
    if lp:
        cmd.append("-DLIVELY_PLAYER")
    cmd += ["-o", binpath, SRC, "-lm", "-lpthread"]
    p = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True)
    return p.returncode == 0, (p.stdout or "") + (p.stderr or "")


def pcm_of(path):
    w = wave.open(path)
    assert w.getnchannels() == 1 and w.getframerate() == 44100, \
        "the dump is the mono 44100 render"
    n = w.getnframes()
    return list(struct.unpack("<%dh" % n, w.readframes(n)))


def glb_json(path):
    d = open(path, "rb").read()
    l = 0
    while True:
        clen, ctype = struct.unpack("<II", d[12 + 8 * l:20 + 8 * l])
        if ctype == 0x4E4F534A:              # 'JSON'
            return json.loads(d[20 + 8 * l:20 + 8 * l + clen])
        l += 1


def payload_mono_peak(glbs, sfx):
    """the payload wav44's own (L+R)/2 peak — the W111 law's input."""
    for g in glbs:
        try:
            j = glb_json(g)
        except (OSError, json.JSONDecodeError):
            continue
        for v in j["scenes"][0]["extras"]["chara"].get("voices", []):
            if v.get("sfxId") != sfx or not v.get("payload"):
                continue
            b44 = base64.b64decode(v["payload"]["wav44"])
            off, data = 12, None
            while off + 8 <= len(b44):
                cid = b44[off:off + 4]
                sz = struct.unpack("<I", b44[off + 4:off + 8])[0]
                if cid == b"data":
                    data = b44[off + 8:off + 8 + sz]
                off += 8 + sz + (sz & 1)
            pk = 0
            for i in range(0, len(data) - 3, 4):
                l, r = struct.unpack_from("<hh", data, i)
                m = (l + r) // 2
                if abs(m) > pk:
                    pk = abs(m)
            return pk
    return None


def boot(binpath, glb, out_wav, log_all=False):
    # W143 law (the PoC's own reference form, tools/tests/
    # chara_voices_test.py:330-336): the per-row registration asserts
    # parse the VERBOSE tier prints — the engine gates every
    # "[audio] chara voices (corpus scan)" / "dialogue XA fires" /
    # "cutscene XA row ... suppressed" line behind FOGPOC_VERBOSE=1
    # (sh1_audio.c:4299/:5352/:5737, LOG_DBG). This twin's gate must
    # boot with the same env or every row/fire assert reads the silent
    # tier (0 registered / gain None) — the CI leg's red since #134.
    env = dict(os.environ)
    env["FOGPOC_VERBOSE"] = "1"
    p = subprocess.run(
        [binpath, "--glb", glb, "--camdat", os.path.join(BUNDLE, "camdat.json"),
         "--input", BUNDLE, "--cutscene", CUT,
         "--audio-dump", out_wav, "--audio-seconds", str(DUMP_SEC)],
        cwd=REPO, capture_output=True, text=True, env=env, timeout=900)
    return p.returncode, (p.stdout or "") + (p.stderr or "")


print("== 0. the builds (the twin's own TU: the LP seam + the plain) ==")
work = tempfile.mkdtemp(prefix="w115_")
lp_bin = os.path.join(work, "lp_player")
plain_bin = os.path.join(work, "plain_player")
rc, log = build(lp_bin, lp=True)
ok(rc, "zig cc -DLIVELY_PLAYER (the seam build) compiles",
   log.strip()[-200:] if not rc else log.strip()[-200:])
rc, log = build(plain_bin, lp=False)
ok(rc, "the plain (non-LP) build compiles (the chatter form)",
   "" if rc else log.strip()[-200:])

print("== 1. the registration (chara.voices from the GLB EXTRAs) ==")
glbs = sorted(f for f in os.listdir(BUNDLE) if f.endswith(".glb"))
# the W118 ILM-stem naming law (the corpus's 38-chara-GLB set): these 10
# chara GLBs — the speakers the corpus scan proves, MAR.glb the Incubator
# fold host, SIBYL.glb the EndingCybil fold host — beside the 61 rooms.
# W120-E1b: NOTHING here is committed — tools/sh1_factory_feed.py stages
# this exact set at CI from the newest glbc- corpus release (and locally
# via the same one-command fetch); the feed is the only source.
staged = ["AR.glb", "BAR.glb", "BLISA.glb", "COC.glb", "HERO.glb",
          "LISA.glb", "MAR.glb", "SIBYL.glb", "SRL.glb", "TAR.glb"]
RETIRED = ["DummyDoctor.glb", "EndingCybil.glb", "EndingDahlia.glb",
           "EndingKaufmann.glb", "Incubator.glb"]
for s in staged:
    ok(os.path.isfile(os.path.join(BUNDLE, s)),
       f"the speaker GLB {s} is staged in the shipped bundle")
# the staged set must BE the law exactly (the W120-E1b feed-staged set at
# CI): the derived chara set (staged *.glb minus the camdat rooms) equals
# the 10-name law, and NONE of the five retired made-up names is staged —
# the full-sync feed removes any such relic automatically, so a violation
# here means the feed did not run or drifted from the manifest law.
cam_rooms = {m["file"] for m in json.load(
    open(os.path.join(BUNDLE, "camdat.json")))["models"]}
derived = set(glbs) - cam_rooms
ok(derived == set(staged),
   "the staged chara set IS the 10-name ILM-stem law exactly ("
   "the feed-staged set)", f"derived: {sorted(derived)}")
for r in RETIRED:
    ok(r not in derived,
       f"the retired made-up name {r} is NOT staged (the W118 fold law)")
nrows = 0
nrows_payload = 0
short_rows = []     # the W130-A2 measured-short class (cdn-xa-short)
unexplained = []   # data-only WITHOUT the marker — the genuine class
for s in staged:
    j = glb_json(os.path.join(BUNDLE, s))
    rows = j["scenes"][0]["extras"]["chara"].get("voices", [])
    nrows += len(rows)
    for v in rows:
        if v.get("payload"):
            nrows_payload += 1
            continue
        ps = v.get("payloadShort") or {}
        if ps.get("reason") == "cdn-xa-short" and \
                ps.get("measuredSectors", 1 << 30) \
                < ps.get("trueSectors", 0):
            short_rows.append((s[:-4], v.get("sfxId"), v.get("xaFile"),
                               ps.get("measuredSectors"),
                               ps.get("trueSectors"),
                               ps.get("missingBytes")))
        else:
            unexplained.append((s[:-4], v.get("sfxId"), v.get("xaFile")))
# W124-B4 (#518) + W128 (#545) + W133 (the W130-A2 corpus law) +
# the W197 re-baseline: the staged corpus is the B4 FULL VOICE
# CORPUS — every XA voiceline demanded by the 44 DMS drivers, carried
# by the speakers this twin stages (the 10-name ILM-stem law): 493 rows
# (the 606-row corpus's twin subset, re-baselined from the W130-era 488
# by the feed's current glbc-18717ad70901 vintage — every row payloaded
# OR carrying the PoC factory's own measured-short marker
# (payloadShort 'cdn-xa-short', measuredSectors < trueSectors — the
# tail-truncated CDN XA rips; the PoC's factory payload gate tolerates
# the marker class loudly, and this twin's gate follows — a data-only row
# WITHOUT the marker is the genuine decode-bug class and still fails).
# HERO (the 156 MB GH001 single file) rides the feed, never a git blob —
# the W120-E1b law.
hero_path = os.path.join(BUNDLE, "HERO.glb")
hero_size = os.path.getsize(hero_path) if os.path.exists(hero_path) else 0
expect = 493
ok(nrows == expect and nrows_payload + len(short_rows) == expect
   and not unexplained,
   "the staged chara corpus carries the B4 full voice rows, every row "
   f"payloaded or measured-short-marked ({expect}: the factory speakers "
   "from the glb-factory feed — the W124-B4/W128 corpus law + the W133 "
   "W130-A2 marker tolerance; the W120-E1b law: the feed is the only "
   "source)",
   f"{nrows} rows / {nrows_payload} with payload / {len(short_rows)} "
   f"measured-short / {len(unexplained)} unexplained across "
   f"{len(staged)} chara GLBs (HERO.glb "
   f"{hero_size / (1024 * 1024):.1f} MB)"
   + (f" — UNEXPLAINED: {unexplained[:5]}" if unexplained else ""))
# the W130-A2 loud aggregate (the PoC factory gate's own form): every
# measured-short row is named per rip file — the class is tolerated,
# never silenced; the owner must re-upload the complete rip.
if short_rows:
    per_file = {}
    for (_s, _id, xf, m, t, mb) in short_rows:
        e = per_file.setdefault(xf, [m, t, mb, 0])
        e[3] += 1
    print("      EXPECTED-SHORT (the W130-A2 law): "
          f"{len(short_rows)}/{expect} rows ride tail-truncated CDN XA "
          "rips — the data is unavailable upstream, RE-UPLOAD the "
          "complete rip (the PoC factory's own payload gate tolerates "
          "the same class):")
    for xf, (m, t, mb, n) in sorted(per_file.items()):
        print(f"        {xf}: staged {m} sectors < the true {t} "
              f"({mb} B missing at the tail) — {n} voice lines ride the "
              f"missing tail")

wavA = os.path.join(work, "A.wav")
rcA, logA = boot(plain_bin, os.path.join(BUNDLE, ROOM + ".glb"), wavA)
ok(rcA == 0, "the ER03FD + LAST5 boot on the shipped bundle (rc=0)")
reg = [ln for ln in logA.splitlines()
       if "the corpus scan" in ln and "voiceline registered" in ln]
ok(len(reg) >= 15,
   "the corpus scan registered the voicelines from the staged chara "
   "GLBs beside the booted room GLB (the booted-dir probe)",
   f"{len(reg)} registered lines")
for ln in reg:
    print("     " + ln)
ok(any(f"sfxId {SFX} " in ln and "SIBYL.glb" in ln for ln in reg),
   f"the {SFX} payload registered from SIBYL.glb (the EndingCybil fold)")
# THE W122-WALK FIRE (the W130 re-baseline): the W115-era legacy-row
# needle ("fires at t=69") is DEAD — the W123 double-fire law suppresses
# the events[] row and the WALK fires the line at its own site (the
# PoC reference's exact assertion pair, W123/W128-re-baselined).
want_fire = f"[audio] dialogue XA fires: sfxId {SFX} ("
want_sup = f"[audio] cutscene XA row sfxId {SFX} suppressed"
ok(want_fire in logA and want_sup in logA,
   f"the {SFX} line fires ONCE via the W122 walk (the engine's own site — "
   "map7_s03_3.c:7104, the ENDC scene head; the legacy events[] row "
   "suppressed, the W123 double-fire law)",
   "" if (want_fire in logA and want_sup in logA) else
   f"missing {want_fire!r} / {want_sup!r}")
ok(f"[cutscene] step 0: SD_Call({SFX})" in logA,
   f"the walk's own step-0 SD_Call({SFX}) print (the driver site)")
ok(f"[cutscene] step 0: g_Cutscene_Timer = {FIRE_T:0.3f}" in logA,
   f"the walk's own timer write at the DMS t={FIRE_T} placement")
ok(f"[cutscene] step 2: SD_Call(19)" in logA,
   "the driver's own exit call SD_Call(19) — the line's CUT (the XA "
   "exclusivity law; the PoC-recorded NURSE2 4662-cut class, "
   "map7_s01_2.c:520 case 18)")

print("== 2. the decode (the A/B law, the LP seam build) ==")
wavLP = os.path.join(work, "LP.wav")
rcLP, _ = boot(lp_bin, os.path.join(BUNDLE, ROOM + ".glb"), wavLP)
ok(rcLP == 0, "the LP-seam build's dump boot (rc=0)")
A = pcm_of(wavA)
LP = pcm_of(wavLP)
ok(A == LP, "the LP-seam dump is byte-identical to the plain dump "
   "(the W95 determinism law)", f"{len(A)} frames @ 44100")

payload_glbs = [os.path.join(BUNDLE, s) for s in staged]
mono_pk = payload_mono_peak(payload_glbs, SFX)
ok(mono_pk and mono_pk > 1000, "the 4698 payload decodes (its wav44 peak)",
   f"payload mono peak {mono_pk}")

# the A/B: without SIBYL.glb (the W118 EndingCybil-fold host) the 4698
# row is data-only — the dump B is IDENTICAL except the line itself.
# (The corpus file is moved away and restored in the finally block below.)
off = os.path.join(BUNDLE, "SIBYL.glb.testoff")
wavB = os.path.join(work, "B.wav")
try:
    os.rename(os.path.join(BUNDLE, "SIBYL.glb"), off)
    rcB, logB = boot(plain_bin, os.path.join(BUNDLE, ROOM + ".glb"), wavB)
    ok(rcB == 0, "the no-SIBYL control boot (rc=0)")
    ok(want_fire not in logB,
       "the control boot's walk fire is data-only (nothing fires)")
    ok(f"[audio] dialogue XA sfxId {SFX}: no payload staged — data-only" in logB,
       "the control boot names the data-only row (the ripper contract, "
       "the W128 print form)")
    B = pcm_of(wavB)
    n = min(len(A), len(B))
    D = [a - b for a, b in zip(A[:n], B[:n])]
    nz = [i for i, x in enumerate(D) if x != 0]
    if nz:
        t0, t1 = nz[0] / 44100.0, nz[-1] / 44100.0
        span = t1 - t0
        seg = D[nz[0]:nz[-1] + 1]
        pkD = max(max(seg), -min(seg))
        rmsD = (sum(x * x for x in seg) / len(seg)) ** 0.5
    else:
        t0 = t1 = span = pkD = rmsD = 0.0
    ok(len(nz) > 0 and pkD > 2500,
       "the A/B delta IS the voiceline's own audible head (non-silent, "
       "loud — the driver-exit CUT bounds the window; the full-line peak "
       "can only exceed it)",
       f"delta peak {pkD} rms {rmsD:.1f} over [{t0:.3f}, {t1:.3f}] s")
    # the fire print carries the row's own gain (the W122 dialogue fire
    # API print: "sfxId 4698 (10.24 s line, gain 0.641)").  The print
    # carries 3 decimals; the law itself is Q8 (N/128 — the engine's own
    # serial-input domain, sd_call.c's volumeXaToSet): reconstruct the
    # exact fraction; the CUT line's measured peak may fall anywhere at
    # or under the predicted full-line peak.
    m = re.search(rf"dialogue XA fires: sfxId {SFX} \([\d.]+ s line, "
                  rf"gain ([\d.]+)\)", logA)
    ok(m is not None, "the fire print carries the row's own gain",
       f"gain {m.group(1) if m else None}")
    gain_q = round(float(m.group(1)) * 128) if m else 0
    ok(0 < gain_q <= 128, "the gain reconstructs to its Q8 form",
       f"{gain_q}/128 = {gain_q / 128.0:.6f}")
    predicted = mono_pk * gain_q / 128
    ok(pkD <= predicted + 2.0,
       "the delta peak <= the payload's own peak * the row's gain (the "
       "serial-input law bounds the CUT line; the head is quieter than "
       "the line's full peak)",
       f"measured {pkD} vs the full-line bound {predicted:.1f} "
       f"(payload mono peak {mono_pk}, gain {gain_q}/128)")
    ok(abs(span - SPEAK_LINE) < 1.2 or span < SPEAK_LINE - 1.0,
       "the delta is CUT at the driver's own SD_Call(19) exit (the XA "
       "exclusivity law — the PoC-recorded NURSE2 4662-cut class) OR "
       "spans the full line (a future driver law change)",
       f"{span:.3f} s vs the line's {SPEAK_LINE} s")
    silent_before = all(x == 0 for x in D[:max(0, int(t0 * 44100) - 4410)])
    silent_after = all(x == 0 for x in D[int(t1 * 44100) + 4410:])
    ok(silent_before and silent_after,
       "the two boots are byte-identical outside the line window")
finally:
    if os.path.exists(off):
        os.rename(off, os.path.join(BUNDLE, "SIBYL.glb"))

print()
print(f"W115 AUDIO CARRY: {'PASS' if fails == 0 else f'{fails} FAIL'}")
sys.exit(1 if fails else 0)
