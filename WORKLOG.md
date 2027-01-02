# WORKLOG — the Lively twin (sh-clock/lively, the SH1 fog-engine wallpaper port)

The session records of THIS twin's own carries. The PoC's authoritative
WORKLOG lives in sh-clock/PoC (the wave records every carry below cites);
this file records the twin-side view: what landed here, against which PoC
HEAD, with which proofs.

## SESSION W133 RECORD (2026-12-20) — THE CI AUDIO-CARRY CORPUS RE-BASELINE (the PoC's W130-A2 measured-short law)

THE MANDATE (Lively_Agent_w133_ci): CI run 50625196694 (sh1-app-ci on
8047494, the #63 W130 twin-carry merge) went RED at the ipc16-gate job's
last step — the W115 audio-carry gate — while the two prior runs were
green. The verbatim failure:

  [FAIL] the staged chara corpus carries the B4 full voice rows, all with
  payloads (488: ...) — 488 rows / 471 with payload across 10 chara GLBs
  (HERO.glb 156.5 MB)
  W115 AUDIO CARRY: 1 FAIL    ##[error]Process completed with exit code 1.

THE ROOT CAUSE (a vintage-pinned needle, not a carry bug): the W130 carry
re-baselined this gate's census to "488 rows, ALL WITH PAYLOADS" measured
on the THEN-newest corpus release glbc-ff783f6ca990 (488/488 payloaded).
The PoC factory subsequently landed W130-A2 — the CDN's own XA rips are
TAIL-TRUNCATED vs the engine's g_FileXaLoc law (15_07496 stages 7444 of
the true 7496 sectors; 20_06552/25_03904/30_04056/40_10384 the same
class) — and its NEWER glbc- corpus releases (96cf06a527b5, then the
failing run's 4a91b006420c, the newest the feed law pulls) ship those
rows DATA-ONLY with the payloadShort marker (reason 'cdn-xa-short',
measuredSectors < trueSectors). The PoC's OWN factory payload gate
(poc.yml, the W128-A1/W130-A2 law this twin's gate cites) TOLERATES the
marker class loudly — "0 unexplained data-only tolerated", the aggregate
names every rip file + the exact missing bytes, the owner must RE-UPLOAD
the complete rip. Measured on the failing run's exact corpus (downloaded
and inspected first-hand): 488 rows / 471 payloaded / 17 marked — HERO
10 (25_03904 2, 30_04056 3, 40_10384 5), LISA 3 (20_06552 1, 30_04056
2), SIBYL 3 (15_07496 1, 25_03904 2), TAR 1 (40_10384). The twin's gate
was stricter than the PoC law it cites — the census's payload half had
to move with the corpus, exactly the class the W130 record itself
recorded for the earlier needles ("the corpus refresh moves needles").

THE FIX (tools/sh1_audio_carry_test.py, the census block only — the
W133 re-baseline): the gate now follows the PoC factory gate's own law:
488 rows, every row payloaded OR measured-short-marked; a data-only row
WITHOUT the marker is the genuine decode-bug class and STILL fails (the
gate's teeth kept); the tolerated set is printed LOUDLY per rip file in
the PoC gate's own aggregate form (staged vs true sectors, the missing
bytes, the row count — never silenced). The feed, the engine, and the
staged-set law are untouched: the failure was the needle, not the bytes.

THE PROOF (this host, the failing run's exact corpus re-staged by the
feed itself — `POC_PAT=... python3 tools/sh1_factory_feed.py --no-zip`
pulling release glbc-4a91b006420c, 71 GLBs, HERO 156.5 MB — the same
staging the failing CI logged): factory feed PASS; the ipc16 gate PASS
(3 scene switches, 0 Category:1 errors, clean exit — as it already had
in the failing run); the W115 audio-carry gate ALL PASS — the census now
reads "488 rows / 471 with payload / 17 measured-short / 0 unexplained"
with the per-file EXPECTED-SHORT aggregate printed, the 4698 walk-fire /
timer-write / SD_Call(19)-cut / A/B-decode / LP-plain byte-identity
assertions all unchanged and green; and the build job's regression trio
re-run on the new corpus (the gcc zig-shim build, the W130 session's own
method): gate1 non-black 0.2865 / gate2 motion 38778 px / gate3 water
959 px — ALL PASS, identical to the W130 records (the corpus drift is
chara-payload-side; the room renders are unchanged).

REMAINS (the honest tail): the 17 rows' bytes are genuinely missing
upstream — the CDN XA rips' tails; the owner must re-upload the complete
rip, after which the PoC factory publishes a payloaded corpus and this
census returns to 488/488 (the gate law already accepts that state —
0 short rows, 0 unexplained); the Windows-side build job
(dotnet/zig-cross packaging, the layout audit, the real-user IPC tests)
runs only after the merge — the workflow's push filter is
[core-separation, sh1-port], so the PR branch itself carries no CI (the
local gates above are the pre-merge proof); the PoC's own HEAD (3a09e94)
has moved past the twin's 6892c76 carry — the next twin wave is the
W131+ debt, unchanged by this fix.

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

## SESSION W155 RECORD (2026-12-25) — THE W155 TWIN CARRY WAVE (PoC #759/#774/#776 — the lazy voice load, the AnimFlag draw gate, the camera glide)

Three independent engine twin branches off core-separation (the T2-B
twin carries; byte-identity is this twin's own established check — the
PoC md5 tables below; the C# side is untouched, the engine TUs are
data-only to the bundle build):

- **w155/twin-lazyvoice (PoC #759, merge 60cf198f):** the targeted
  corpus scan — `cs_xa_corpus_scan(want, nWant)` opens only the NAMED
  chara GLBs (sh1_audio.c:3887); the id→GLB mapping rides the
  voice_index.json sidecar (the PoC's tools/ilm2gltf.py emission + the
  new tools/gen_voice_index.py regenerator — NOT carried here: the
  lively twin tracks no PoC tools/, the W111 xa_adpcm precedent; the
  sidecar is staged by the feed beside the GLBs).
  md5 == PoC main: sh1_audio.c `c4a146f29bd62def3a071fedc1d60531`,
  sh1_audio_sfx.h `bd5eb0c5713267d5df5ed2da13155f87`, sh1_main.c
  `ec4a8f68cc5e61d995e45de96c7cb6d4` (pre-states matched the PoC
  pre-#759 exactly: e7e75988/dc19d181/c710e5a6).
- **w155/twin-animflag-visible (PoC #774, merge 6994f141):** the
  AnimFlag_Visible DRAW gate (model.h:109-118; game_sys_states.c:173-179
  player / npc_main.c:362-365 NPC) — HALLWAY hides the player at step 1,
  SIP hides NPC1 at 26 + the player at 42; `sem_animflag_fire` + the
  8-row animFlags table (dr_tab.h regenerated).
  md5 == PoC 6994f141 (post-#774): sh1_anm.c `5cae4522615f60af81176493971631f1`,
  sh1_dms.c `74154ef8d6b74cdce26f3c679738ec31`, sh1_dms_dr_tab.h
  `1b039f92ce29345b2677d3a69ac724a0`, sh1_water.c
  `f7be983a1a519187ebdd81eb80bd566c` (pre-states matched the PoC
  pre-#774 exactly: 38a009fa/c689a77c/8ce11a88/276a9155). NOTE: the
  PoC-main FINAL dr_tab.h (76700e10) additionally carries the W157 sfx
  regen — deliberately NOT carried here (the W157/W158 twins are their
  own line; this branch stays the chronological #774 mirror).
- **w155/twin-cam-glide (PoC #776, merge 05996278):** the dynamics path
  routes through sh1_dms_camera_targets (the W151-A1 feed-gate form —
  the raw dms_camera_targets_get bypass skipped the camSet/camShift/
  DMS-off law) + vcam_cutscene_tick takes the warp flag PER SOURCE
  (semCamWarp consumed — warp==0 the scripted-blend GLIDE family,
  events_util.c:582-713 + vc_main.c:2575-2589).
  md5 == PoC main: sh1_playback_selfview.c
  `88eae6644c939c63067bdddb8fce4034`, sh1_vcam.c
  `4a0ea744b215b00d4ea3d0588ca2d95a` (pre-states matched the PoC
  pre-#776 exactly: ee9c0569/b19822d1).

NOT carried on the lively side (the tools-only PoC PRs — the lively
twin tracks no PoC tools/): #762 (gen_driver_semantics/json),
#772 (the tools log law), #773 (the dms corpus gate harnesses — the
twin's own tools/tests set is the ported core, per the W128 record's
law). Full per-PR detail: the wallpaper twin's CUSTOM.md W155 twin
addenda.

## SESSION W166 RECORD (2026-12-25) — THE W166 AGGREGATE TWIN CARRY (PoC main 1f4a22f8 — the FINAL PoC-main states of every shared engine TU)

The T3-B aggregate, in ONE wave: 20 engine TUs + `sh1_log.h` (NEW —
the #769 canonical log law header, included by 17 of the carried TUs)
carried byte-identical from PoC main `1f4a22f8`. Every twin pre-carry
state was verified to BE a pure PoC-main vintage first (md5-matched
against the PoC blob history per file) — the diff vs PoC main IS the
carry list.

PoC-main waves folded in: the driver-law family (#737/#739/#754/#757 —
falls/jumps/guard laws + the regen'd `sh1_dms_dr_tab.h`), the
W152/W153/W155 jump-graph family (tick-boundary law, stepInc-move,
chain-segment filter, guarded savegame-else rows), #775 the cutscene
tick-domain law (MapEvent interval=1 grid, 68 Q12 @ 60 Hz), #777 the
positional Sfx_WithFlagsPlay family (28 rows + the cam-attenuation
constant fix), #778 the NURSE2 HERO block (HBM7_SLS.ANM), #760 the
hand-written MIN-clamp timer advances (19 handMin rows, timerSteps
324→343), #769 the canonical log law (~700 sites), #795 the W166
Sd_AudioStreamingCheck twin, plus the post-#765/#770 table regens
(the twin's dr_tab vintages — b817d46b here — verified advanced).

md5 == PoC main `1f4a22f8` (pre-carry twin → PoC main):
`sh1_anm.c` `5cae4522…`→`af5d8a2c…`, `sh1_audio.c`
`c4a146f2…`→`6be462b4…`, `sh1_audio_sfx.h` `bd5eb0c5…`→`e211ba50…`,
`sh1_bgm.c` `99564cfc…`→`62481eaf…`, `sh1_camdat.c`
`6425a424…`→`8776ea3e…`, `sh1_dms.c` `74154ef8…`→`2cb10a66…`,
`sh1_dms_dr_tab.h` `1b039f92…`→`c687040e…`, `sh1_glyph.c`
`488ca9c8…`→`3bad19b7…`, `sh1_hud.c` `f44a4591…`→`bed742dc…`,
`sh1_main.c` `ec4a8f68…`→`11ace0f6…`, `sh1_mapmsg.c`
`afb94ac2…`→`f69268a5…`, `sh1_playback_selfview.c`
`88eae664…`→`fbf9e5ae…`, `sh1_preview.c` `943e4b96…`→`cffadddd…`,
`sh1_raster.c` `4997d2f4…`→`e00f76ca…`, `sh1_render.c`
`e8a88451…`→`71033479…`, `sh1_scene.c` `9c0d0b81…`→`b34ebf7d…`,
`sh1_sh1x_ot.c` `67b3bf8d…`→`a07bd34f…`, `sh1_tim_viewer.c`
`031b4f73…`→`66e4c921…`, `sh1_vcam.c` `4a0ea744…`→`5fbcc219…`,
`sh1_worldobj.c` `9fd09bc5…`→`140d889b…`; `sh1_log.h` NEW (md5
`81a011417d2cb927b113f6efa95c764a`). Full table in the PR body.

DIVERGED — NOT carried (reported, never force-carried):
- `sh1_inflate.c`: the twin rides the PoC
  `audit/w154-inflate-repeat-overrun` BRANCH state (the repeat-overrun
  REJECTION law), which never merged to PoC main — a verbatim carry
  would silently revert the twin's stricter law (same standing
  divergence as the wallpaper twin; see its CUSTOM.md).
- `fog_poc.c`: the twin's own LIVELY_PLAYER printf-silencer graft
  (the clean-wire JSON IPC law, D5-1/W97/V46-F7) — the underlying
  vintage is ALREADY PoC-main-current; the only delta is the twin
  seam, so nothing to carry.
- (wallpaper-side only) `tools/gen_driver_semantics.py` +
  `tools/gen_map_anim_infos.py` — the lively twin tracks no PoC
  tools/.

Checks: byte-identity md5 verification — all 21 carried files
md5-identical to PoC main `1f4a22f8`; PLUS the unity-TU syntax
compile on the twin's own `fog_poc.c` (the LIVELY_PLAYER graft
included): `cc -fsyntax-only -std=c99 -I src/Lively/Lively.Player.Sh1`
rc=0, zero diagnostics.

NOTE (the shared-tree session): a CONCURRENT W16X-A agent was editing
`sh1_audio.c`/`sh1_main.c` live in the main working tree during this
carry — this aggregate was committed from an isolated worktree
(twin/w166-aggregate) so their uncommitted work is untouched; when
the W16X-A embed lands, its base needs a re-graft onto these
PoC-final states.

## SESSION W164 RECORD (2026-12-25) — THE W164 AGGREGATE TWIN CARRY (PoC main 7dad0192 — the W164/W167 wave)

The T3-B aggregate, in ONE wave: 11 shared engine TUs/headers carried
byte-identical from PoC main `7dad0192` (the W164/W167 merge wave since
`1f4a22f8`). Every twin pre-carry state was verified to BE a pure
PoC-main vintage first (md5-matched against the PoC blob history per
file — all pre-carry states below are the PoC-main `1f4a22f8` blobs,
the twin's own W166-aggregate carry) — the diff vs PoC main IS the
carry list.

PoC-main waves folded in: the W159 family (#781/#782 — the driver
roster union + the charaId=Chara_None despawn law across
`sh1_anm.{c,h}`/`sh1_dms.c`), the W156 cutscene-row family
(#784/#785/#786/#787 — dmsLoads cast, fades dedupe, jump-graph steps,
fn-local alias clears), #789/#799/#804/#805 the AMUSE1 laws (the
bed-row PLAY predicate, the NUMERIC AnimFlag_Visible census,
Sd_SfxStop-once, the statusInc row), #800 the DAHLIA 52-row anim-info
fix, #806 the POOL1 CLD4 Mumbler bind, #808 the HALLWAY hero-rotY
consumer (`sh1_dms_actor_rot_y_add`), #809 the NURSE2 chain-residue
law, #812 the W161 map-ANM re-load, #797 the W16X-A SH1X-AMBIENT
marker (`sh1_main.c`/`sh1_audio.c` — the g_audioFormat status tail),
the W167 family (#810 the WorldMap Q8 floor, #814-#818 the epilogue
lightning/bolt/world-pool laws + the FIRE_GEOM_SCREEN 224 cite), and
the table regens (`sh1_dms_dr_tab.h`).

md5 == PoC main `7dad0192` (pre-carry twin → PoC main):
`sh1_anm.c` `af5d8a2c…`→`92bb8c15…`, `sh1_audio.c`
`6be462b4…`→`de4baf68…`, `sh1_dms.c` `2cb10a66…`→`56d68a68…`,
`sh1_dms_dr_tab.h` `c687040e…`→`e38d4c82…`, `sh1_main.c`
`11ace0f6…`→`c0b07e65…`; beyond the #72-precedent mapping, the wave's
interlocking laws required 6 more pure-vintage shared files:
`sh1_anm.h` `e85917a5…`→`98591d28…` (the W159 despawn decls the
carried `sh1_anm.c`/`sh1_dms.c` call — the unity build FAILS without
it), `sh1_anm_npc_infos.h` `0aa7276b…`→`f67af74f…` (#800),
`sh1_player_state_map.h` `f19ca6e6…`→`03c5c348…` (W167 #810),
`sh1_fire.c` `86274e76…`→`4c88104f…` (#818), `sh1_lightning.c`
`37612936…`→`6159f994…` (W167 #814-#817), `sh1_water.c`
`f7be983a…`→`6c9073fe…` (#810/#782). Already at parity (16 of the
mapped 21 — skipped): `sh1_audio_sfx.h` `sh1_bgm.c` `sh1_camdat.c`
`sh1_glyph.c` `sh1_hud.c` `sh1_log.h` `sh1_mapmsg.c`
`sh1_playback_selfview.c` `sh1_preview.c` `sh1_raster.c`
`sh1_render.c` `sh1_scene.c` `sh1_sh1x_ot.c` `sh1_tim_viewer.c`
`sh1_vcam.c` `sh1_worldobj.c`.

DIVERGED — NOT carried (reported, never force-carried):
- `sh1_inflate.c`: unchanged from the W166 report — the twin rides the
  PoC `audit/w154-inflate-repeat-overrun` BRANCH state (the
  repeat-overrun REJECTION law), still absent from PoC main (md5
  53203f52 vs the twin's 7831939c). Left as-is.
- `fog_poc.c`: the twin's own LIVELY_PLAYER printf-silencer graft —
  the underlying vintage is ALREADY PoC-main-current (PoC main's
  fog_poc.c is unchanged since 1f4a22f8, md5 e715e3ff) — nothing to
  carry; the graft rides the current base, no re-graft needed.
- `sh1_main.c` divergence-check: none found — the twin's pre-carry
  state (11ace0f6) IS the pure PoC 1f4a22f8 vintage, so the carry is
  verbatim (no hunk-level graft).

Checks: the unity-TU syntax compile on the twin's own `fog_poc.c`
(the LIVELY_PLAYER graft included) `cc -fsyntax-only -std=c99 -I
src/Lively/Lively.Player.Sh1` rc=0, zero diagnostics — re-run under
`-Wall -Wextra -Wno-unused-parameter`: rc=0, zero diagnostics. All
11 carried files md5-identical to PoC main 7dad0192.

## SESSION W181 RECORD (2026-12-26) — THE W181 ENGINE-TU TWIN CARRY (PoC main ae90979, v33.336 — the W178–W181 wave)

The four-program sync law applied: the 11 shared engine TUs the wave
changed on PoC main, carried to this twin. Pre-carry audit first (the
W177/W109 convention): every twin file md5-matched against its PoC base
— ALL 11 pre-carry states were the PoC-main `7dad0192` blobs (the
W164-aggregate carry, unchanged since), so the twin's 11-TU set carried
ZERO seams (this twin's platform/file-path grafts live in its own
files — `fog_poc.c`'s LIVELY_PLAYER silencer, `sh1_platform.c` —
outside the shared TU set). The carry is 11/11 verbatim.

The 11 TUs (PoC `7dad0192` -> `ae90979`, changed-lines): `sh1_dms.c`
56d68a68->068086eb (1339: the W180/W181 timer + attribution laws — the
split-statement CHRC/HP1F03 frozen timelines, the ENDBA/ENDBB
anim-attribution split, `sh1_dms_chara_init_transparents`, the decay-gate
consumers), `sh1_dms_dr_tab.h` e38d4c82->0a324740 (2187: the union
table regens — the 37 fire family-pairs + transparency/timer/decay-gate
rows), `sh1_anm.c` 92bb8c15->1f72122e (161), `sh1_audio.c`
de4baf68->c57b8d3d (110: the W178 keep-song law —
`sh1_audio_parse_keep_song`/`sh1_audio_cutscene_owned_bgm`),
`sh1_scene.c` b34ebf7d->3093e4e5 (104), `sh1_sh1x_ot.c`
a07bd34f->cbcfd10f (103), `sh1_fire.c` 4c88104f->fe8dcdba (92: the
AQRM fire lit-at-0/killed-at-9 — `sh1_fire_cutscene_hold`),
`sh1_raster.c` e00f76ca->a652aa2f (85), `sh1_water.c`
6c9073fe->826d59c6 (71), `sh1_main.c` c0b07e65->24869f92 (62: the W178
keep-song restore + the W179 AQRM fire hold + the chara-transparency
init), `sh1_anm.h` 98591d28->faf3105f (16).

DIVERGED — NOT carried (reported): none in the 11-TU set (the twin's
`sh1_inflate.c` branch-state divergence stands as the W164 record left
it; `fog_poc.c` rides its LIVELY_PLAYER graft on an unchanged base).

Checks: the unity-TU syntax compile on the twin's own `fog_poc.c`
`cc -fsyntax-only -std=c99 -I src/Lively/Lively.Player.Sh1` rc=0, zero
diagnostics. Per-TU standalone `-fsyntax-only` runs show only the
unity-cut noise (unknown-type/implicit-decl of symbols defined in
earlier chain TUs) — identical BY CONSTRUCTION to the PoC's own TUs
compiled the same way (the twin's files are md5-identical to PoC main
ae90979). All 11 carried files md5-identical to PoC main ae90979.

## SESSION W183 RECORD (2026-12-26) — THE W183 ENGINE-TU TWIN CARRY (PoC main 6696c163, v33.345 — the W182/W183 wave)

The four-program sync law applied: the shared engine TUs the PoC's
W182+W183 wave changed (the #874-#893 aggregate: the corpus-scan init,
the player-control freeze law, the interior chunk admission, the NURSE1
SongChange family, the SD_Call hex extraction, the XA-load hold + the
ended-edge play-out, the per-step cadence walk, the fog-seam quad
diagonal, the D1 closure, the UFO-ending Track41/Track5 + vial-path
Track40 crossfade, the clock pin, the blood R1 wave, the ambient embed,
the audio-less walk + OPEN's W99 trace), carried to this twin.

Pre-carry audit (the W177/W109 convention): every twin file md5-matched
against its PoC base — the W181-carried 11-TU set + sh1_bgm.c matched
`ae90979` verbatim (the twins' base); sh1_render.c/sh1_playback_selfview.c/
sh1_preview.c/sh1_vcam.c were the 1f4a22f8 W166-aggregate base (no twin
grafts); the W164-recorded stale set (sh1_env.c, sh1_gte.c, sh1_gte.h,
sh1_json.c, sh1_lens_flare.c, sh1_billboard.c, sh1_mapdata.c,
sh1_anm_npc_infos.h, sh1_audio_sfx.h, sh1_inflate.c,
sh1_lightning.c — this twin's own W177-era lag) stands as the W164
record left it — none changed by this wave.

Carried VERBATIM (21/21 — this twin's shared-TU set carries ZERO seams,
its platform grafts live outside the set in fog_poc.c's LIVELY_PLAYER
silencer): sh1_dms.c (1048 wave lines), sh1_audio.c (300), sh1_water.c
(792), sh1_anm.c (26), sh1_anm.h (4), sh1_bgm.c (153), sh1_mapmsg.c
(112), sh1_raster.c (53), sh1_render.c (39), sh1_sh1x_ot.c (100),
sh1_playback_selfview.c (26), sh1_preview.c (47), sh1_vcam.c (14),
sh1_rain.c (15)/sh1_snow.c (8) (the data_190 plumbing),
sh1_dms_dr_tab.h (254), sh1_platform.c (7 — the blood_bld_data.h
include; this twin's copy matched the ae90979 blob byte-exactly, so the
verbatim carry carries no graft), sh1_main.c VERBATIM (seam count 0 —
the W181 law: this twin's platform/file-path grafts live in its own
files); NEW: sh1_blood.c (1030 — the W181-S6 blood family),
blood_bld_data.h (695), sh1_dms_cad_tab.h (320 — the per-step cadence
walk's generated table, sh1_dms.c:719's include).
sh1_fire.c/sh1_scene.c/sh1_perf.c verified ALREADY byte-identical to
PoC main (the wave did not change them — no copy needed).
fog_poc.c: the `#include "sh1_blood.c"` include-order line inserted at
the PoC's fog_poc.c:83 slot (after the smoke/ufo family, before
sh1_raster.c, the 12-line comment block verbatim) — the twin's own
top-of-file LIVELY_PLAYER silencer graft untouched, the rest of the
twin's fog_poc.c is now byte-PoC.

Checks: the unity-TU syntax compile on the twin's own fog_poc.c
`cc -fsyntax-only -std=c99 -I src/Lively/Lively.Player.Sh1` rc=0, zero
diagnostics (both the player-dir and the repo-root invocation forms).
Per-TU standalone `-fsyntax-only` runs show only the unity-cut noise
(unknown-type/implicit-decl of symbols defined in earlier chain TUs) —
identical BY CONSTRUCTION to the PoC's own TUs compiled the same way
(the twin's files are md5-identical to PoC main 6696c163). All 21
carried files md5-identical to PoC main 6696c163.

## SESSION W197 RECORD (2026-12-28) — THE AUTOMATED-AUDIT TWIN-SYNC WAVE: THE LIVELY TWIN TO PoC main 147c4ea1 (v33.359), 4 PRs (#74-#77, a stacked chain), THE W197-B/V1 FLEET, THE W143 SEAM COLLATERAL REPAIRED

THE MANDATE (the AutomatedCodeAuditor cron order, Job 587966): the sequential
workflow — commandments + worklog tail + open-PR state first (PoC main fetched
fresh at 147c4ea1 v33.359; the twin mapped at PoC 6696c163 v33.345 = 262
commits behind; lively had 0 open PRs — no collision territory), the randomized
chunk order, the parallel zero-trust audit fleet (W197-B), the verification
agent pass on every authored construction (W197-V1), one PR per verified issue,
no false positives, decomp/PoC cites in every PR, never force push.

THE 4 PRs (a stacked chain: #74 -> #76 -> #77, plus independent #75):
- **#74 (link)** — the W183 interlock break: the carry brought sh1_dms.c to
  6696c163 whose walk calls sh1_env_cutscene_pair_request (dms.c:6044) and
  sh1_lens_flare_disable (dms.c:5965) while the providers stayed at W149
  vintage — the engine has NOT LINKED since (reproduced with the CI's own
  build form; the 2 symbols are the COMPLETE undefined set). The W183 record's
  own gate was only -fsyntax-only — syntax does not link. Fixed: the 3
  interlocked providers (env.c, lens_flare.c, billboard.c — the drain lives in
  billboard.c:813-836, without it the request queues but the law never applies)
  carried to PoC HEAD verbatim. Full link rc=0, nm 0 undefined.
- **#75 (anm-data)** — the twin's sh1_anm_npc_infos.h 4 regenerations behind
  (the d316fff7 vintage) while its consumer indexes BY PACKED STATUS:
  STALKER/CLD2 93 vs 96 rows, Kaufmann 5 vs 46, no spacers, and the +0.5f Q12
  law breaking every negative rate (CLD2 -12.0 -> -49151 vs the ROM's -49152).
  Fixed: the PoC HEAD regeneration verbatim.
- **#76 (the carry, stacked on #74)** — the 42 remaining TUs + the NEW
  sh1_npc_anim_sfx.h at PoC HEAD (the W184-W196 law families), fog_poc.c =
  HEAD + the LIVELY_PLAYER silencer prelude re-grafted at its documented slot.
  PROOFS: the -DLIVELY_PLAYER build LINKS rc=0 with 0 undefined; the plain
  build rc=0; the DRU0100 render BYTE-IDENTICAL to PoC main's own build.
- **#77 (the seam, stacked on #76)** — THE W143 COLLATERAL: ff7c3a1 (12-23)
  byte-carried sh1_main.c and deleted the entire 1423-line LIVELY_PLAYER IPC
  block while Sh1Wallpaper.cs still launches the exe with --wallpaper-path +
  the msg_hwnd/msg_wploaded handshake + stdin commands, and the CI ipc16 gate
  still tests it — sh1-app-ci RED since run #134 (2026-12-21, 6 consecutive
  failures through #139). Restored via the W94-G 3-way method (base a4e21cf,
  ours 255766b, theirs PoC HEAD): all 11 seam regions verbatim, 4 conflicts
  resolved keeping both the seam blocks and HEAD's new LOG_INFO forms. E2E on
  the branch: the boot handshake {"Type":0,"Hwnd":1} + {"Type":2,"Success":
  true} + the LIVE Type:14 scene switch ("scene switched: DRU0100") — the full
  C# contract on the wire.

THE W197-V1 VERIFICATION (the zero-trust pass on the merge resolution): the
resolution is an exact algebraic reconstruction — resolved = theirs + seam
(verbatim) and resolved = ours + PoC-HEAD-evolution, both multiset diffs
empty; all 10 hunks seam content; the preprocessor stack balanced; the
-DLIVELY_PLAYER syntax check rc=0. Verdict: SHIP.

THE HONEST REMAINS: the merge order is #74 -> #76 -> #77 (the stack), #75
independent. After all four: the twin is at PoC main v33.359 with the seam
intact and BOTH CI red legs (link + handshake) green. The fog_poc.c silencer
comment's lp_ipc() cite is accurate again (the function is restored). The
W183 record's "seam count 0" doctrine line was FALSE for this twin — the
IPC seam lived in sh1_main.c until W143 deleted it; the erratum is recorded
here (the W164/W183 stale-set convention assumed staleness was benign — this
wave proved 3 concrete breaks from it: the link break, the data mismatch, and
the seam deletion).

**THE COMMANDMENTS (embedded): PRIORITIZE ACCURACY ABOVE ALL ELSE; TEST ALL WORK PRIOR TO SHIPPING; NO FALSE POSITIVES; ONE PR PER ISSUE; CITE THE DECOMP LINES; NEVER FORCE PUSH; ACCURACY OVER MODERNITY; VERBATIM-GROUNDED FIXES; COORDINATE VIA WORKLOG.MD; RE-FETCH origin/main BEFORE OPENING ANY PR; ENGLISH ONLY.**

## SESSION W207 RECORD (2026-12-29) — THE W207 TWIN CARRY (PoC main acbe8fef, v33.379 — the W206/W207 wave)

THE DELTA: the twin's last carry was W205 (PoC-main 1e0cdf21 + the
#1066/#1067 follow-up = PoC state 6a6ec705 for every engine TU — verified:
all 11 drifted TUs were byte-identical to 6a6ec705 before this carry, seam
count unchanged). The PoC landed W206/W207 since (PRs #1073-#1075,
#1076-#1081, #1085).

CARRIED: 13 engine TUs into src/Lively/Lively.Player.Sh1/ — 11
byte-copies (sh1_dms.c: the lightcon + weather + seedadv families;
sh1_dms_dr_tab.h regenerated; sh1_anm.c: the incubus dispatch + the fc48
seed split + the NPC AnimLock family + the overlay-binding liveness gate;
sh1_audio.c: the XA key-on EnableAudio anchor; sh1_rain.c/sh1_snow.c/
sh1_water.c: the END-family + RSU weather wiring; sh1_camera.c: the
tangent-length falsy-||1 guard; sh1_render.c: the nofog-cluster
MASK-billboard law; sh1_playback_selfview.c: the SPU-rate floor fallback;
sh1_npc_state_map.h regenerated) + the NEW sh1_incubus_anim_sfx.h /
sh1_player_anim_sfx.h (TU-internal includes of sh1_anm.c — no build-file
change; the unity TU compiles fog_poc.c only).

THE SEAM PRESERVED: sh1_main.c's LIVELY_PLAYER 11-region IPC seam +
fog_poc.c's D5-1 printf silencer prelude are UNTOUCHED (the delta changes
neither file); this twin carries NO PoC tools (its tools/ are all
twin-own — no tools tranche).

PROOFS: THE TWIN MD5 LAW VERIFIED — the plain gcc build
(gcc -O2 -std=c99 -Wall -Wextra -Wno-unused-parameter, no
-DLIVELY_PLAYER) is md5-IDENTICAL to the PoC HEAD build at acbe8fef
(43a9469db7e21f96a1f088015a4a1016 both sides; rc=0; 0 warnings; the PoC
side rebuilt both with cc and gcc — same md5); the unity-TU check
cc -fsyntax-only -std=c99 -I src/Lively/Lively.Player.Sh1 fog_poc.c rc=0
zero diagnostics. The seam's own build path is unchanged from the
verified W205 state (neither seam file was touched).

CORPUS: NOT rebuilt — the CI factory feed (tools/sh1_factory_feed.py)
pulls the newest PoC glbc- release at build time; the PoC-side corpus
re-rip is in flight and lands here through the feed, not the engine
carry.

REMAINS: the W201-W207 PoC test gates (w201_hum/w201_playersfx/w206_*/
w207_*) are PoC-side only (this twin's runnable local gates are the plain
build + md5 parity + the audio-carry gate against a staged corpus); the
audio-carry gate re-run defers to the fresh corpus (the 8 honest engine
FAILs of the LAST5 class close as corpus-side per the W197-era
analysis); the ipc16/type16 CI legs ride the sh1-app.yml zig matrix.

## SESSION W214 RECORD (2026-12-30) — THE W214 TWIN CARRY (PoC main b5a5e0d, v33.386 — the post-W207 engine wave)

THE DELTA: the twin's last carry was W207 (PoC-main acbe8fef, v33.379 —
seam count unchanged since). The PoC landed since: the W208 spawnmap +
W212 LAST5 + W214 boss-seed families, the W210 glyph LIFO law, the
W211 lightning family (A/B/C + static-stop), the glass/ufo/vcam/
worldobj/hud/sh1x-ot docs re-points, the ENBAN TIM half-decode fix.
Pre-carry md5 audit: 16 shared TUs drifted; every one a pure
historical PoC blob (pure carry lag, 0 twin-side edits — verified by
blob search against the PoC history).

CARRIED: 16 engine TUs byte-copied into src/Lively/Lively.Player.Sh1/
(md5 == PoC main b5a5e0d, the table in the PR): sh1_anm.c, sh1_anm.h,
sh1_dms.c, sh1_dms_dr_tab.h, sh1_glass.c, sh1_glyph.c, sh1_hud.c,
sh1_lightning.c, sh1_npc_enemy_state_map.h, sh1_scene.c, sh1_sh1x_ot.c,
sh1_ufo.c, sh1_vcam.c, sh1_vcam.h, sh1_worldobj.c, ufo_tim_data.h.

THE SEAM PRESERVED: sh1_main.c's LIVELY_PLAYER IPC seam + fog_poc.c's
D5-1 printf silencer are UNTOUCHED (the delta touches neither file);
verified: sh1_main.c = the PoC-current base (the PoC's sh1_main.c is
unchanged since W201) + the 10-region seam, delta == seam only; this
twin carries NO PoC tools (no tools tranche, per the W207 record).

PROOFS: THE TWIN MD5 LAW VERIFIED — the plain gcc build
(gcc -O2 -std=c99 -Wall -Wextra -Wno-unused-parameter, no
-DLIVELY_PLAYER) is md5-IDENTICAL to the PoC HEAD build at b5a5e0d
(d964690627961913445ab17949c450f7 both sides; rc=0; 0 warnings); the
unity-TU check cc -fsyntax-only -std=c99 -I src/Lively/Lively.Player.Sh1
fog_poc.c rc=0 zero diagnostics; the seam build (-DLIVELY_PLAYER)
compiles rc=0 (its unused-variable notes are the seam path's own — the
D5-1 silencer voids printf; both seam files untouched by this carry);
the PoC clean build at b5a5e0d rc=0, 0 warnings. The IPC gate is not
runnable on this host (no Windows exe/toolchain — the sh1-app.yml zig
CI matrix owns it, per the W207 record).

## SESSION W218 RECORD (2026-12-30) — THE W218 TWIN CARRY (PoC main 686f154, v33.387 — the post-W214 engine wave)

THE DELTA: the twin's last carry was W214 (PoC-main b5a5e0d,
v33.386). Since then the PoC landed the W215-W218 waves (58
merge-side commits on main): the W215 glass-family visual break
(#1145/#1146 — the glassBreak sem family + the dump-path tick + the
W215 glassvis holds in sh1_main.c), the camdat speedMS double-domain
floor + the empty-tracks leak (#1141/#1142), the W189-M OOM alloc
family (sh1_sh1x_ot.c), the W215 math cite wave (30 anchors re-pointed
— sh1_math.c/sh1_vcam.c/sh1_camera.c), the slerp lerp-tail r170 twin
(#1149), the UFO pentagon precision (#1150), the billboard
tilt-gloss corrections, the W217 cutscene-timing family (#1153-#1157
— the 7 Q12 reverse-play wrap rates, the bloodPools truncation, the
CAFE2 maxlift, the pre-advance timer reads, the kind-2 skip gate:
sh1_dms.c + the regenerated sh1_dms_dr_tab.h), the anm-docs wave +
the #1163 cull pre-pass (the player TRS read moved to the engine's
updateWorldObjects-before-Game_NpcUpdate order — the LAST5 god-birth
root cause; sh1_anm.c + the regenerated anm_map_infos/anm_npc_infos
tables), the w217 skipgate-stub finisher (#1164). Pre-carry md5
audit: 14 shared TUs drifted; all 14 pure historical PoC blobs at
b5a5e0d (pure carry lag, 0 twin-side edits — sh1_billboard.c's
tilt-gloss delta included: a plain byte-copy this wave).

CARRIED: 14 engine TUs into src/Lively/Lively.Player.Sh1/ — 13
byte-copies (md5 == PoC main 686f154, the table in the PR):
sh1_anm.c, sh1_anm_map_infos.h, sh1_anm_npc_infos.h, sh1_billboard.c,
sh1_camdat.c, sh1_camera.c, sh1_dms.c, sh1_dms_dr_tab.h, sh1_glass.c,
sh1_math.c, sh1_sh1x_ot.c, sh1_ufo.c, sh1_vcam.c.

THE SEAM PRESERVED: sh1_main.c's LIVELY_PLAYER 10-region IPC seam
RE-GRAFTED (the PoC's sh1_main.c base changed this wave — the W215
glassvis dump-tick/hold hunks; the 3-way graft verified seam-only:
the twin's sh1_main.c = the new PoC-current base + the seam, the seam
content byte-identical to the pre-carry seam — the W215 hunks land
outside the seam regions); fog_poc.c's D5-1 silencer untouched; this
twin carries NO PoC tools (no tools tranche, per the W214 record).

PROOFS: THE TWIN MD5 LAW VERIFIED — the plain gcc build
(gcc -O2 -std=c99 -Wall -Wextra -Wno-unused-parameter, no
-DLIVELY_PLAYER) is md5-IDENTICAL to the PoC HEAD build at 686f154
(4339cef4ff5bc4bc4d139ef340a51c1c both sides; rc=0; 0 warnings); the
unity-TU check cc -fsyntax-only -std=c99 -I src/Lively/Lively.Player.Sh1
fog_poc.c rc=0 zero diagnostics; the seam build (-DLIVELY_PLAYER)
compiles rc=0 (46 warnings — the same 46 pre-existing seam-path
notes, count-verified against the pre-carry tree: 0 new); the PoC
clean build at 686f154 rc=0, 0 warnings. The IPC gate is not runnable
on this host (no Windows exe/toolchain — the sh1-app.yml zig CI
matrix owns it, per the W207 record).

## SESSION W232 RECORD (2027-01-02) — THE W232 TWIN CARRY (PoC main 9ac64bb6 — the W229/W230/W231/W219 waves)

THE DELTA: the twin's last engine carry was W228 (PoC-main 2806639,
v33.412). Since then the PoC landed the W229/W230/W231 waves AND the
backlogged W219 cutscene-feat family (25 PRs total, landed by the W232
session): the slerp r170 float64 boundaries + the snow boot-seed law +
the D0B18 case-2 data_190 write (W229); the env verbatim-hygiene pair +
the exact decomp struct widths (s_WorldEnvPreset 44 / s_WorldEnvState
52) + the env-pair double-tick cadence (W230); the UFO5 merged-case
waits + the double-fade multi-row law + the LAST4 epilogue-static
lifecycle + the Sfx_WithFalloffAndPitchPlay row class (W231); the
chain-boot lensflare Disable (kind 19) + the chain-boot env pair
(18,18) (kind 20) + the Game_TurnFlashlightOn rows (21 census rows) +
the five eased WorldEnv transitions (the verbatim func_8003F6F0
weight law) + the PARK 5th consumer fn as fnGroup 4 with the
CybilDeath keyframe-gated lock rows (the W219 family, drafts since
2026-12-31, primary-verified against the live decomp again this
session before every merge).

CARRIED: 20 engine TUs into src/Lively/Lively.Player.Sh1/ — 19
byte-copies (md5 == PoC main 9ac64bb6: sh1_anm.c/.h, sh1_billboard.c,
sh1_camdat.c, sh1_camera.c, sh1_dms.c, sh1_dms_dr_tab.h, sh1_drool.c,
sh1_env.c, sh1_fog.c, sh1_hud.c, sh1_lightning.c/.h, sh1_math.c,
sh1_player_state_map.h, sh1_preview.c, sh1_rain.c, sh1_snow.c,
sh1_water.c) + sh1_main.c three-way grafted (base = the PoC 2806639
the twin mirrored, ours = the PoC HEAD, theirs = the twin's seamed
copy): the LIVELY_PLAYER 10-region seam re-grafted, the delta vs the
PoC HEAD == 1840 lines exactly (the same 1840 as the W228 carry — the
seam content byte-identical, only the offsets move with the engine's
new hunks). fog_poc.c untouched this window (the D5-1 silencer
prelude stands).

PROOFS: the plain gcc build (gcc -O2 -std=c99 -Wall -Wextra
-Wno-unused-parameter, no -DLIVELY_PLAYER) is md5-IDENTICAL to the
PoC HEAD build at 9ac64bb6 (869b03633a903f41f4a95a33d083ba17 both
sides; rc=0; 0 warnings); the seam build (-DLIVELY_PLAYER
-DLP_POSIX_STUB) compiles rc=0, 0 errors; the render byte-identity on
the committed corpus rooms: THRF9FD --shot t=2.0 md5
cb63be6860a4202cbc987393b606f665 BOTH SIDES (the same hash the PoC's
own #1251 gate recorded), DRU0100 --shot t=2.0 md5
1e5538d702a9ee4ff9ef4f43492f3442 BOTH SIDES.

REMAINS: the wallpaper cpp twin rides its own carry branch this same
session; the next PoC waves (the W232 randomized audit) follow.

## SESSION W236 RECORD (2027-01-02) — THE W236 TWIN CARRY (PoC main v33.430 — the post-W232 waves: W233/W234/W234p/W235)

THE DELTA: the twin's last engine carry was W232 (PoC-main 9ac64bb6).
Since then the PoC landed the W233 fire live-geom-screen law (#1275,
the per-tick s2C carrier read via sh1_vcam_cutscene_projection),
the mapdata speed-zone/OBB-region laws (#1291/#1292/#1293), the W234
LAST5 black-window close + the chara mean-cull + the BGM persist
family (#1278/#1279/#1280/#1288 — the g_csPersistBgm consult in
sh1_main.c's cutscene disarm, sh1_audio_cutscene_persist_bgm), the
storm/envfx wave + the weaponfx split (#1290/#1296-class: the
sh1_blood.c boot-reset func_8005E650 + the NEW sh1_weaponfx.c TU —
the weapon families 4-6 riding the blood module's ONE shared
particle buffer, unity-included by fog_poc.c AFTER sh1_blood.c),
the lightning family wave (#1299, sh1_lightning.c/.h), the perf
counter rows (#1301, sh1_perf.c/.h), the anm/dms cite+law wave
(#1302), the bgm express row class (#1303), the TIM header rows
(blood_bld_data.h), and #1304's camtrack.html fire-path port (the
JS twin — NOT an engine TU, not carried here).

CARRIED: all 24 changed src/ files into src/Lively/Lively.Player.Sh1/
— 22 byte-copies (md5 == PoC main v33.430: blood_bld_data.h,
sh1_anm.c, sh1_audio.c, sh1_bgm.c, sh1_blood.c, sh1_camdat.c,
sh1_dms.c, sh1_dms_dr_tab.h, sh1_env.c, sh1_fire.c,
sh1_lightning.c/.h, sh1_mapdata.c, sh1_perf.c/.h, sh1_preview.c,
sh1_render.c, sh1_scene.c, sh1_smoke.c, sh1_vcam.c [the PoC HEAD
now carries the ratan2(dx,dz) yaw form — the byte-copy brings the
twin to the same law the wallpaper's #411 twin-sync fixed],
sh1_water.c, + the NEW sh1_weaponfx.c) + fog_poc.c and sh1_main.c
the PoC base + the twin's documented seams re-applied via the
context patch: sh1_main.c the LIVELY_PLAYER 10-region IPC seam —
the delta vs the PoC HEAD == 1840 lines EXACTLY (the same 1840 as
the W228/W232 carries, all 10 patch hunks clean at offsets +19..+31,
no fuzz); fog_poc.c the D5-1 silencer prelude re-grafted at its
documented slot after the platform TU (delta 29 lines, clean).

PROOFS: the plain gcc build (gcc -O2 -std=c99 -Wall -Wextra
-Wno-unused-parameter, no -DLIVELY_PLAYER) is md5-IDENTICAL to the
PoC HEAD build of the same tree (78cd6a54f24ed7e64146997bc6ba1e1e
both sides, rc=0, 0 warnings — binary identity makes the render
byte-identity true BY CONSTRUCTION); the seam build
(-DLIVELY_PLAYER -DLP_POSIX_STUB, the full unity TU) compiles rc=0
(seam-region diagnostics only — the LIVELY window stubs' own
unused-var class, no errors).

REMAINS: the C# host layer's own surface follows its own cadence;
the next PoC waves follow.

## SESSION W237 RECORD (2027-01-02) — THE W237 TWIN CARRY (PoC main e2b6d9c2, v33.436 — the post-W236 waves) + THE CORPUS FEED VERDICT

THE DELTA: the twin's last engine carry was W236 (PoC-main v33.430).
Since then the PoC landed the W220 HSPTL2 time-gated door SFX finish
(#1306 — the semSfxPosOff* step-latch fields + sem_sfxpos_offset_tick
in sh1_dms.c, the offsetQ12/latchOrder columns in sh1_dms_dr_tab.h),
the GARAGE1 same-fn branch-pair fn fix (#1315 — the fn[] column), the
SPU REVERB CONVOLVER (#1321 — src/sh1_reverb.h, the NEW verbatim
swanstation TU + the sh1_audio.c wiring: the once-per-process arm at
both parse sites, the g_revAcc per-frame voice sum, the wet term
before the DAC clamp, the depth-persist law, the bed-path reverbOn
mode-bit fix, the disasm-verified mBASE units law), the ENDBA USA
env-transition seed (#1314 — sh1_env.c's comment + the regenerated
row), the W204 cite sweep + the AMUSE1 default-clause AnimReset
(#1317/#1318 — the sh1_dms.c self-cite re-pins + the sem_npcanimlock
family row, the v33.436 regen), and the W237 DR_PRIO
documented-not-emitted comment (sh1_water.c's spray-site law note).

CARRIED: 6 files into src/Lively/Lively.Player.Sh1/ — 5 byte-copies
(md5 == PoC main e2b6d9c2: sh1_audio.c, sh1_dms.c, sh1_dms_dr_tab.h,
sh1_env.c, sh1_water.c) + the NEW sh1_reverb.h (byte-copy; the unity
TU picks it up via sh1_audio.c's #include). fog_poc.c and sh1_main.c
NOT touched: the PoC base of both is UNCHANGED since v33.430 — the
twin's seams verified intact against the new base (the W236 context
patches lv_main_seam.patch/lv_fog_seam.patch apply clean to e2b6d9c2
content and reproduce the twin's files BYTE-EXACT; sh1_main.c delta
== 1840 lines EXACT across all 10 LIVELY_PLAYER regions, fog_poc.c
the D5-1 silencer prelude delta == 29 lines — the same deltas as the
W236 carry).

THE CORPUS FEED VERDICT (the USERPATH W237 audit's #1 owner fix, the
lively half): NOTHING TO BUMP HERE BY DESIGN — tools/
sh1_factory_feed.py selects the NEWEST glbc- release of sh-clock/PoC
at build time (no recorded fingerprint pin exists in this twin), so
the factory's fresh corpus (glbc-8e23caffbaf8, created 2027-01-02
10:58Z — the first rebuild since the stale pre-audio era the owner
consumed) is staged automatically at this twin's next build: the
current-main rips whose room GLBs carry the SH1X.audio +
audio.cutscenes blocks (the NURSE1/LAST5 dialogue-arm surface). The
staged subset (61 rooms via camdat.json models[] + the 10-name W118
ILM-stem chara law) is unchanged; no manifest edit needed.

PROOFS: the plain gcc build (gcc -O2 -std=c99 -Wall -Wextra
-Wno-unused-parameter, no -DLIVELY_PLAYER) is md5-IDENTICAL to the
PoC HEAD (e2b6d9c2) build of the same window
(2abd05d1a6dc094cf33f00285a274d23 both sides, rc=0) — binary
identity makes the render byte-identity true BY CONSTRUCTION; the
seam build (-DLIVELY_PLAYER -DLP_POSIX_STUB, the full unity TU)
compiles rc=0, 0 errors (seam-region diagnostics only — the LIVELY
window stubs' own unused-var class). WARNINGS NOTE (honest, the same
finding as the wallpaper twin's gate-1 report): 23 of the plain
build's warnings are the PoC HEAD's OWN fn[16]-truncation class
(char fn[16] vs the long MapEvent_* fn names the #1315/#1317-era
table regens emit — silent 15-char truncation; all 8 truncated fns
stay mutually distinct, so the W183-F4 same-fn pair law discriminates
unharmed; the identical 23 fire on the PoC e2b6d9c2 build with the
same flags). The twin carries the table BYTE-IDENTICAL (the md5
proof above) — the truncation is a PoC-side follow-up (widen
Sh1SemCMsg.fn + regen through gen_driver_semantics ->
gen_cutscene_drivers), NOT a twin divergence.

REMAINS: the C# host layer's own surface follows its own cadence;
the next PoC waves follow; the fn[16] widening belongs to the PoC
repo.
