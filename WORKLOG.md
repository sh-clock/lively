# WORKLOG — the Lively twin (sh-clock/lively, the SH1 fog-engine wallpaper port)

The session records of THIS twin's own carries. The PoC's authoritative
WORKLOG lives in sh-clock/PoC (the wave records every carry below cites);
this file records the twin-side view: what landed here, against which PoC
HEAD, with which proofs.

## SESSION W130 RECORD (2026-12-20) — THE 8-WAVE TWIN CARRY (W121–W128, the PoC main 6892c76) + THE 2.zip/HERO >100MB STRUCTURAL FIX

THE MANDATE (Twin_Agent_w130_lively): the twin was 8 waves behind — the
W120 twin (91533d4, the #57 merge) was the last sync to the PoC's engine;
the W128 PoC record claimed "lively #62 … merged" and the claim looked
false at the default branch (core-separation's last merge is #57/W120).
THE TRUTH FOUND (the audit's own law: check the offending lines and the
surrounding context before believing a false-positive): PRs #58–#62 WERE
merged — into the `main` branch, NOT `core-separation` (the default/CI
branch) — so the W122–W128 carries existed stranded on `main` while the
working branch the CI builds and SH1_PORT.md describes stayed at W120.
The debt is real either way: core-separation (this branch) carried NONE
of it, and `main`'s own carry was 5 TUs stale (bgm/env/gte.h/hud/
lens_flare pre-W119/W113 vintages) plus the PoC's post-W128 W130
delivery fix on top.

THE CARRY (verified from first principles, not trusted from the working
tree that carried it): the twin's engine dir vs the PoC HEAD 6892c76:
- 61 of the 63 shared engine files BYTE-COPIED PoC-identical (md5-equal,
  file-for-file) — every non-seam TU: the W122 driver-semantics walk
  (`sh1_dms.c`) + the dialogue XA fire/exclusivity API (`sh1_audio.c`);
  the W123 double-fire law + the NPC-controller port (`sh1_npc_state_map.h`
  NEW, `sh1_anm.c`); the W124-B4 raw XA-ADPCM decode + cap 640 + the A5/F1
  42-chara registry (`sh1_anm_npc_infos.h` NEW); the W125/W126 accuracy
  wave (#522–#535: the raster_tri packet-order core vertex, the gouraud
  color DDA, the BGM stop fade 3.0/s, the flare UV spans, the HUD
  preset/native-row/pair-cite laws, the gte.h SZ3 note); the W127
  animations-field law consumers (`sh1_anm.c`, `sh1_playback_selfview.c`);
  the W128 wave (#540–#556: the fnGroup walk completion, the D3-F1/F2
  renderer laws (`sh1_raster.c`/`sh1_render.c`), the LIM_UP engine side
  (`sh1_vcam.c`), the perf stall table (`sh1_perf.c`/`sh1_perf.h` NEW,
  FOGPOC_STALLTAB), the mapmsg ~C color runs + the m→half clear, the fire
  packed-s32 corners, the water-quad per-GPU-triangle UV) + the PoC's own
  W130 delivery fix (sh1_perf.c's QueryPerformanceCounter clock law under
  _WIN32).
- THE TWO SEAM FILES three-way grafted (base = the PoC 8765548 the W120
  twin mirrored — recovered from the twin's own git history, "W119 twin
  carry to PoC HEAD 8765548"; ours = the twin; theirs = the PoC HEAD):
  `sh1_main.c` — the graft's patch is BYTE-IDENTICAL to the PoC's own
  ancestor→HEAD patch, hunk-for-hunk (verified: the two diffs compare
  equal modulo path headers and the seam-block line offsets), and the
  resulting twin file differs from the PoC HEAD by EXACTLY the seam
  blocks (the ONLY PoC content absent is the one `#if defined(_WIN32)`
  dispatch line the seam's own `#ifdef LIVELY_PLAYER / #elif` rewrites) —
  the W111 precedent's acceptance gate, reproduced. `fog_poc.c` — the
  D5-1 printf-silencer prelude re-grafted ahead of every engine component
  include + the FOGPOC_STALLTAB comment.

THE PARITY PROOF: the plain `gcc -O2 -std=c99 -Wall -Wextra
-Wno-unused-parameter` build (no -DLIVELY_PLAYER) is md5-IDENTICAL to
the PoC HEAD build REBUILT FROM A CLEAN `git archive` of 6892c76:
`5cfd15fcf89b4e8de5a3ff4d80793615` both sides, 0 warnings both sides.
The LIVELY_PLAYER LP_POSIX_STUB build compiles clean (35 warnings of the
pre-existing silencer-induced unused-var family — the W120 twin had 31
of the same class; the count grew with the W128 perf/dialogue
diagnostics).

THE GATES (all run on this host against the staged corpus — the factory
feed's own staging from the newest glbc-ff783f6ca990 release; the gcc
zig-shim, the W104 method, stands in for `zig cc` on this host):
- ipc16 end-to-end PASS — the full panel contract: handshake → scene
  switch (SU0203) → fog off → pristine re-copy → {"Type":16} → revert
  (THRF9FE + defaults reloaded) → suspend/resume → close: 3 scene
  switches, 0 Category:1 errors, clean exit 0.
- type16-logic PASS, nested-props PASS, yaml PASS.
- the regression trio ALL PASS: gate1 render non-black 0.2865 / gate2
  SU0203 motion 38778 px / gate3 SUFFFE water 959 px (off the W111-era
  0.2866/38790/971 records by the W125–W128 render/water laws — the
  twin binary is md5-identical to the PoC HEAD build, so the gates
  measure the PoC HEAD's own law; the records were the W111 vintage).
- THE CUTSCENE/DIALOGUE GATE (tools/sh1_audio_carry_test.py, the W115
  adaptation of the PoC's chara_voices reference) — RE-BASELINED to the
  W128-era law and PASS. The W115-era needles were DEAD (8 FAILs on the
  carried engine): the 4698 line no longer fires via the legacy events[]
  row ("fires at t=69") — the W122 walk fires it at its own site
  ("step 0: SD_Call(4698)" after the walk's own "g_Cutscene_Timer =
  69.000" timer write, the "[audio] dialogue XA fires: sfxId 4698
  (10.24 s line, gain 0.641)" print) with the legacy row SUPPRESSED (the
  W123 double-fire law, #510); the A/B delta no longer spans the line's
  full 10.24 s — the driver's own exit SD_Call(19) CUTS it ~1 s in (the
  XA exclusivity law — the same class the PoC recorded for NURSE2's 4662
  cut at 7.035 s, map7_s01_2.c:520 case 18); the corpus is no longer 39
  rows — the B4 full voice corpus carries 488 rows across the twin's own
  10 staged speakers, ALL with payloads (the W124 #518 census subset +
  the W128 #545 payload fix). The PoC re-baselined its own reference
  needles in W123/W124/W128 ("Tests updated to the new law"); this twin's
  adaptation now follows: the walk-fire pair (the PoC reference's exact
  assertion), the timer-write + SD_Call(19)-cut prints, the 488-row
  corpus law, the LP/plain dump byte-identity — ALL PASS.

THE 2.zip/HERO >100MB STRUCTURAL FIX (the W128 record's REMAINS item):
the twin's CI gate that trips on >100MB blobs is the factory feed's
GIT-LAWS step (BLOB_LIMIT = GitHub's 100 MB GH001 limit), and it only
checked HEAD (committed blobs) — a dead letter for the actual failure
class, because GitHub's push-time GH001 rejection kills the branch
BEFORE CI ever runs. THE FIX (tools/sh1_factory_feed.py, the gate
refactored into git_laws_gate()): the git path is now proven at ALL
THREE layers — (c) HEAD (committed blobs, the W120-E1b check), (a) the
INDEX (any staged blob >100 MB under ANY name — the `git add -f`/GUI
auto-stage class; git cat-file sizes of the ls-files -s shas), (b) the
untracked NON-IGNORED working tree (one `git add` away from the
rejection) — so a >100 MB single file is caught LOUDLY at the next feed
run (the local one-command fetch runs before any push) instead of as
the cryptic remote rejection, while the >100 MB artifacts themselves
keep riding the feed/release asset, NEVER a git blob — SH1_PORT.md's
own W120-E1b law, cited verbatim in the gate: "the 129 MB factory HERO
and the ~300 MB shipped zip ride the feed/release asset, never a git
blob". THE MEASURED FACT that settles the design (the multi-volume
alternative considered and rejected on evidence): the factory HERO
deflates to 104.2 MB — over GitHub's limit even as a lone zip member —
so a ≤100 MB volume split of the shipped bundle is IMPOSSIBLE while
HERO rides whole; the law's own resolution (the feed/release asset,
never a git blob) is the only sound structure, and the gate now ENFORCES
it at the three git layers + reports the blessed >100 MB artifacts by
name every run. VERIFIED by a 5-case battery: the real repo (clean,
PASS, the law report printed); a scratch repo with a staged >100 MB
blob (dies: the INDEX catch); an untracked non-ignored >100 MB file
(dies: the tree catch); an IGNORED >100 MB artifact (passes — the
blessed feed class); a committed >100 MB blob (dies: the HEAD catch,
the precise message). The workflow comment + SH1_PORT.md's CI section
carry the same law.

THE FEED LAW UNTOUCHED (the task's own constraint): the engine's data
contract still consumes the PoC CI factory's glbc- corpus releases
exactly as before — the feed logic (fetch/verify/stage/E-7/git-laws) is
byte-preserved apart from the gate's own three-layer hardening; no
tracked GLB/zip bytes exist; nothing in the CI flow changed shape.

THE DEBT AUDIT (what this carry does NOT claim): `main` @ 0226f59 (the
stranded W122–W128 carries) is superseded by this branch — 51 of its 63
engine files were already at the PoC HEAD parity, 5 were stale vintages
(bgm W119 / env W113 / gte.h / hud / lens_flare), now refreshed; the
PoC's tools-side changes (the W130-A2 XA completeness law's
gen_chara_voice_table/decode_voice_line, the W128 stager/ripper tools)
live in the PoC's tools/ and are consumed by the twin only through the
factory corpus the feed stages — no twin-side port required (the W111
xa_adpcm.py precedent: "the twin tracks no PoC tools/").

REMAINS (the honest tail): the twin's own `main` branch (0226f59) now
drifts behind this branch — the owner may retire or fast-forward it;
the CI-side Windows build (zig/dotnet) not runnable on this Linux host
(the LP_POSIX_STUB + the plain parity build stand in — the CI runs the
real one); the audio-carry gate's 4698 needle is now measured at the
W128 corpus vintage (the corpus refresh moves fire spans/peaks — the
gate's thresholds carry margins); the twin's tools/tests never carried
the PoC's W122–W128 gate suite itself (cutscene_clock_gate, adsr_test,
chara_voices, audio_fidelity) — the twin's own gate set above is the
ported core; the corpus regeneration rides the PoC's CI factory (the
feed stages the fresh release every run, verified by the audio-carry
gate's 488-row census).
