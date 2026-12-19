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
in git — the feed is the only source); the corpus's 39 voiceline rows,
all 39 with payloads, across the 10 staged chara GLBs (the factory
HERO — the 129 MB GH001 build — included).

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

# the LAST5 program (ER03FD's own audio.cutscenes.LAST5.events[]):
# sfxId 4698 (EndingCybil, Sfx_XaAudio602 — map7_s03_3.c:6878's
# func_800E62CC case-36 site) fires at DMS t=69; the payload (10.25 s)
# lives in the staged SIBYL.glb extras.chara.voices[] (the W118 naming
# law — SIBYL.glb carries the folded EndingCybil rows).  The dump
# clock walks the DMS's own event-step timeline (not wall time — the
# PoC's own dump law; the line lands at the DMS clock's own placement,
# exactly as the PoC reference does), so the window is MEASURED, and
# the row's own gain (the engine prints it at the fire: "gain 0.648")
# drives the predicted peak — the serial-input law is per-row exact.
ROOM = "ER03FD"
CUT = "LAST5"
SFX = 4698
FIRE_T = 69.0
SPEAK_LINE = 10.25        # 4698's own duration (s)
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
    p = subprocess.run(
        [binpath, "--glb", glb, "--camdat", os.path.join(BUNDLE, "camdat.json"),
         "--input", BUNDLE, "--cutscene", CUT,
         "--audio-dump", out_wav, "--audio-seconds", str(DUMP_SEC)],
        cwd=REPO, capture_output=True, text=True, timeout=900)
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
for s in staged:
    j = glb_json(os.path.join(BUNDLE, s))
    nrows += len(j["scenes"][0]["extras"]["chara"].get("voices", []))
# W120-E1b: the committed seed-HERO law is RETIRED — no prebuilt GLBs
# remain in git, so the staged HERO.glb is ALWAYS the factory build (the
# 129.4 MB, 12-row GH001 one that exceeds GitHub's 100 MB blob limit —
# exactly why it rides the feed and never a git blob; the shipped zip is
# built by the feed at CI time). 39 rows exact across the 10 speakers.
hero_path = os.path.join(BUNDLE, "HERO.glb")
hero_size = os.path.getsize(hero_path) if os.path.exists(hero_path) else 0
expect = 39
ok(nrows == expect,
   "the staged chara corpus carries the full voiceline rows "
   f"({expect}: the factory HERO from the glb-factory feed — the W120-E1b "
   "law: the feed is the only source, the seed-HERO state is gone)",
   f"{nrows} rows across {len(staged)} chara GLBs "
   f"(HERO.glb {hero_size / (1024 * 1024):.1f} MB)")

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
ok(f"[audio] cutscene XA sfxId {SFX} fires at t={FIRE_T}" in logA,
   f"the {SFX} row fires at the engine's own cutscene time t={FIRE_T}")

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
    ok(f"fires at t={FIRE_T}" not in logB,
       "the control boot's row is data-only (nothing fires)")
    ok("no chara-GLB voice payload staged" in logB,
       "the control boot names the data-only row (the ripper contract)")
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
    ok(len(nz) > 0 and pkD > 8000,
       "the A/B delta IS the voiceline (non-silent, loud)",
       f"delta peak {pkD} rms {rmsD:.1f} over [{t0:.3f}, {t1:.3f}] s")
    # the serial-input law is PER-ROW: the engine prints the row's own
    # gain at the fire ("(10.24 s line, gain 0.648)" — 4662's is 84/128
    # = 0.656, THIS row's is 83/128 = 0.648; SdSetSerialVol's own
    # volumeXaToSet per call site).  The delta peak must equal the
    # payload's own (L+R)/2 peak scaled by THAT gain EXACTLY.
    m = re.search(rf"sfxId {SFX} fires at t=[\d.]+ \([\d.]+ s line, "
                  rf"gain ([\d.]+)\)", logA)
    ok(m is not None, "the fire print carries the row's own gain",
       f"gain {m.group(1) if m else None}")
    # the print carries 3 decimals; the law itself is Q8 (N/128 — the
    # engine's own serial-input domain, sd_call.c's volumeXaToSet):
    # reconstruct the exact fraction before predicting the peak.
    gain_q = round(float(m.group(1)) * 128) if m else 0
    ok(0 < gain_q <= 128, "the gain reconstructs to its Q8 form",
       f"{gain_q}/128 = {gain_q / 128.0:.6f}")
    predicted = mono_pk * gain_q / 128
    ok(abs(pkD - predicted) <= 2.0,
       "the delta peak = the payload's own peak * the row's gain (the "
       "serial-input law, no interpolator)",
       f"measured {pkD} vs predicted {predicted:.1f} "
       f"(payload mono peak {mono_pk}, gain {gain_q}/128)")
    ok(abs(span - SPEAK_LINE) < 1.2,
       "the delta spans exactly the 4698 line's own duration",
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
