# Lively Wallpaper — SH1 Fog Engine port

Fork of [Lively Wallpaper](https://github.com/lively-community/lively) (GPL-3.0) with a **native Silent Hill 1 fog-engine wallpaper type integrated into the app itself** — not an external exe package.

## What was added

**`WallpaperType.sh1`** — a new first-class wallpaper type:

- `src/Lively/Lively.Player.Sh1/` — the GPL engine (since the **W67 core separation** (983d45fb, merged as 3838b9bd/PR #30): `fog_poc.c` is the UNITY-BUILD STUB — it `#include`s the `sh1_*.c` components in stub order; since the **W87-c resync** the TU layout matches the PoC's 1:1 (24 engine components incl. the W80 `sh1_mapdata.c`, the W80 DMS `sh1_dms.c`, the W82 `sh1_vcam.c`/`sh1_vcam.h` + `sh1_glass.c`, the W83 `sh1_acid.c`/`sh1_smoke.c`, and `sh1_preview.c` as its own TU — the preview no longer rides inside `sh1_playback_selfview.c`; the D5-1 printf-silencer lived at the top of `sh1_preview.c` from the W87-c resync until the W95-T1b byte-copy made that TU PoC-identical and dropped it — re-grafted at W97 as `fog_poc.c`'s LIVELY_PLAYER prelude, right after the platform TU and ahead of every engine component `#include`, so it now covers every TU's chatter, not just the tail)) + embedded TIM assets (the W82/W83 `glass_tim_data.h`/`acid_tim_data.h`/`smoke_tim_data.h` + the W87-A `bld_ripple_data.h` included). The engine follows the sh-clock/PoC main **through the W102 twin sync (PoC main 8de18d4, v33.204 content)**: the plain `gcc -O2 -std=c99` build (no `-DLIVELY_PLAYER`) is **md5-IDENTICAL** to the PoC main 8de18d4 build (`f5a43a4b13b42a44be2e99a3ee2da1c8` both, 0 warnings — proven at the W102 sync, which carried the W95-A audio stack (`sh1_audio.c` NEW — the SH1X.audio parse + the SPU-loop mixer + the dynamic SDL2 device, the JNI getters, the deterministic dump; the boot `sh1_audio_bed_start` with the weather gate, the K_R restart re-start, the K_X mute, the `--audio-dump/--audio-seconds/--audio-status/--mute` CLI; `sh1_sh1x_ot.c`'s MAIN-scene-load-only parse; `sh1_preview.c`'s K_X) on top of the W94-G2 carry (the W94-F2 ANM chara playback — `sh1_anm.c`, the `--chara` CLI family, the MAT4 accessor — over the W94-G carry: the W94-A fill rule, the W94-D mapData precision repack, the W94-E zone-driven lens flare; parity `2957e65382b08962f665773aa95aa3cf` at that vintage, reproduced on this host pre-sync)). The W95 audio proof on the shipped layout: the bundled bed room THRF905 boots `audio: PLAYING bed rows=1 voices=1 playable=1 (vab MEP000.VAB, reverb 20)` and the deterministic `--audio-dump` 3 s md5 `5a414ef1ca2da53b59dcf282f5421822` == the PoC W95-A cross-twin byte reference. The W88 sync ported the whole post-acid/smoke PoC delta: the 9 audit PRs' engine changes (#325 glass_abr ABR-1 B+F + the UBSAN shift family, #326 the rotX spin-mag(vy,vz) fix, #327 the LIGHT OVERLAY port, #328 the fixCam lensFlareIdx + lanes clamp, #329 the BLD.TIM blood ripple), the W87-o VERBATIM FIRE.TIM (`fire_tim_data.h` regenerated + the `>=128x136` gate), the W88 Android settings-change animation freeze fix (the anim bind-cache reset per Scene load), the W88-h dither-blitters patch (quantize/dither threaded into the four legacy blitters), and the W88 weather compile gate on the camdat env arm. The ONLY lively delta vs the PoC is the **`#ifdef LIVELY_PLAYER` seam** (all in `sh1_main.c`: the wallpaper `--wallpaper-*` arg family, stdout JSON IPC (`msg_hwnd`/`msg_wploaded` handshake), a stdin command thread (suspend/resume/close + **live** `lp_dropdown` scene/env switches and `lp_chekbox` fog/snow/dither/wobble/flashlight/**vcam**/**mapdata** toggles), the LP_POSIX_STUB Linux test surface, and a borderless `WS_POPUP` window loop) + the D5-1 printf-silencer prelude in `fog_poc.c` (after the platform TU, before every engine component `#include` — every TU's chatter, not just the tail; re-grafted at W97 after the W95-T1b byte-copy dropped the old `sh1_preview.c` block) — every seam region compiles away in the plain build (the W65/W68 parity contract). The seam's live scene switch re-binds the W77 fire AND the W82/W83 glass/acid/smoke families + the one-way sheet restores for payload-less rooms, and re-arms the W82 `--vcam` runtime against the switched room's own `SH1X.cameras.zones` table. `tim_load` is byte-identical to PoC main's V41-E5 hardened form (exact read-extent checks).
- `src/Lively/Lively/Core/Wallpapers/Sh1Wallpaper.cs` — the app-side `IWallpaper` player (modeled on `WebWebView2`): launches `plugins\sh1\Lively.Player.Sh1.exe`, reads the stdout handshake, delivers stdin commands.
- The mapLink neighbor merge is wired at BOTH load sites of the seam (W87-K): the wallpaper boot goes through main()'s own `sh1x_load_neighbors` site, and the live `lp_dropdown` scene switch runs the same merge at the same point in the order (after the scene/camdat swap, before `snow_init`) — silent no-op when the neighbor GLBs are absent, exactly like a fresh boot. The seam's `LP_SEP` is `'/'` on every platform: `sh1x_load_neighbors` splits the neighbor dir with `strrchr(dir, '/')`, so a `'\\'` would make the dir fall back to the CWD and silently kill aim 6 on the shipped Windows exe (W87-K fix; mingw/ucrt `fopen`+`stat` accept the mixed form).
- `WallpaperPluginFactory` dispatch, `WallpaperType.sh1` enum member, `WallpaperExtensions` (directory-project + device-input), `Constants.PlayerPartialPaths.Sh1Path`, `ResourceService` names, `WallpaperLibraryFactory` import case.
- `bundle/wallpapers/2.zip` — the bundled SH1 wallpaper (65 GLBs — 45 camdat scenes + 15 mapLink neighbor GLBs + the W94-H ERFFFE glass room + the W94-F2 chara set (the HERO/AR/COC/SRL chara GLBs + their HB_BASE/COC/AR/SRL ANMs + OPEN.DMS, all CLI-reachable via `--chara`/`--cutscene`) — + camdat + schema-valid `LivelyProperties.json`) that auto-installs into the user's library on first boot; the Customise panel drives it live. The **W95-T1 sync** refreshed the corpus to **PoC main 96236c5's `glbs_v33`** (all 60 room GLBs + the glbs_all ERFFFE byte-identical to the PoC audio corpus — **`SH1X.audio` rides every shipped room**: 52 bed rooms / 67 rows corpus-wide, the bundled THRF905 wheelchair creak the reference proof) and landed **the ERFFFE camdat entry** (the game camera Z11 fixed angle from the PoC `input/camdat.json` W95-C1 commit — the entry value-and-key-order identical to the PoC's, the file still byte-identical to the wallpaper twin's own `assets/sh1/camdat.json`; camdat models 60→61). Every 2.zip entry byte-identical to the source bundle dir — 71 files under `sh1-wallpaper/sh1/` + `LivelyInfo.json` + `LivelyProperties.json` + `preview.png`, 74 entries (the W95-T1 sync's E-7 check 0 drift; no new entries needed — ERFFFE already shipped from W94-G, and nothing in the twin consumes THRFF03), the W65 protocol, repacked via `scripts/w70_zip_update.py --sync-root`. The scene dropdown lists 44 scenes: the 45th camdat scene (the DR01FE water room) and the 15 mapLink neighbors are camdat/CLI-reachable (`--glb DR01FE.glb --camdat …` boots it with its own 'water ripples ambient' track) but are not dropdown entries — g_lp_scenes and LivelyProperties.json both hold exactly 44 (the W95-C1 picker regen to 61 rides its own `audit/w95c1-corpus`/`audit/w95c1b-picker` branches); the Android wallpaper twin, whose picker is fed from the now-61-model camdat, exposes all 61.
- `bundle/wallpapers/2.zip` — the bundled SH1 wallpaper (65 GLBs — 60 camdat scenes (the full curated 60-room set; the vintage "45 camdat + 15 mapLink" split no longer holds — W95-C1b doc fix) + the W94-H ERFFFE glass room + the W94-F2 chara set (the HERO/AR/COC/SRL chara GLBs + their HB_BASE/COC/AR/SRL ANMs + OPEN.DMS, all CLI-reachable via `--chara`/`--cutscene`) — + camdat + schema-valid `LivelyProperties.json`) that auto-installs into the user's library on first boot; the Customise panel drives it live. The W88 sync refreshed the corpus to **PoC main b6e35f8's `glbs_v33`** (all 60 GLBs sha256-equal to the PoC corpus — the W87-o fireTex rooms ER0401/HU01FF/SU00FF + the SPU0301 tvNoise restore (#334) — and camdat.json byte-identical to `repos/wallpaper/app/src/main/assets/sh1/` incl. its W87-J ER0201 env-row fix; every 2.zip entry byte-identical to the source bundle dir — 71 files under `sh1-wallpaper/sh1/` + `LivelyInfo.json` + `LivelyProperties.json` + `preview.png`, 74 entries (the W94-G2 sync's E-7 check 0 drift), the W65 protocol, repacked via `scripts/w70_zip_update.py --sync-root`). **W95-C1 (the picker regen): the scene dropdown lists ALL 61 bundled rooms** — g_lp_scenes and LivelyProperties.json both hold exactly the 61-room set (the W94-G2 bundle minus the 4 chara GLBs), closing the 17-room lag (DR01FE the water room and ERFFFE among them; ERFFFE still boots the authored-camdat default view until its camdat models[] entry lands — W95-R4 Area 3). The 2.zip repack (w70_zip_update --sync-root, E-7 check 0 drift) carries the 61-item picker; the pristine default stays THRF9FE (index 59). **W95-C1b (the re-verification): ALL the build gates re-run locally GREEN** — the plain `gcc -O2 -std=c99 -Wall -Wextra -Wno-unused-parameter` build 0 warnings, md5 `2957e65382b08962f665773aa95aa3cf` == the recorded parity value (the picker edit lives inside the seam, compiles away); the 3 CI regression gates re-run on this Linux host against the shipped bundle (the plain gate binary: THRF9FD `--benchmark 60` non-black / SU0203 motion / SUFFFE water via `tools/sh1_gates.py`) → **0.2892 / 38726 / 1001 — exactly the recorded W94-G/W94-G2 values** (the W95-C1 commit's "NOT runnable here (Windows/zig-only)" note about the gate renders was wrong: they run fine on the plain Linux build; the CI's zig target only matters for the Windows exe itself); the picker==bundle cross-check 61/61 order-sensitive (`g_lp_scenes` == `LivelyProperties.json` items == the 2.zip room GLBs, ASCII-sorted); layout audit (incl. the picker==bundle E-7-freshness guard) + ipc16 end-to-end (LP_POSIX_STUB; scene switches SU0203/THRF9FE/SU0203 = indices 50/59) + type16-logic + nested-props + yaml all PASS.

## The W80–W83 engine modes and their wallpaper surfaces (W87-c)

- **glass / acid / smoke particles** (W82/W83): `SH1X.envEffects`-gated exactly like the W77 fire — **no panel property** (the wallpaper twin's picker exposes none of the four either); the seam's live scene switch re-binds them for the switched room (the fire pattern: the env gate + overlay binding + the one-way sheet restores). `--glass`/`--acid`/`--smoke` remain CLI test-render switches.
- **`--vcam`** (W82, the per-tick `vcExecCamera` camera runtime): exposed as the **`vcam` checkbox** ("Game camera (per-tick camera system)") — restored at boot (the full boot recipe: the room's `SH1X.cameras.zones` table, Harry from the track pose, the map-load warp) and toggled LIVE (Type 18); the live scene switch re-arms it against the switched room's own zones table. All 60 corpus GLBs carry the zones table (verified boot 60/60).
- **`--map-data-debug`** (W80, the collision/speed-zone/map-point overlay): exposed as the **`mapdata` checkbox** ("Map data overlay (debug)") — the overlay's draw gate is the plain global the CLI flag sets; toggled LIVE and restored at boot.
- **`--cutscene`** (W80, the DMS playback): **no panel surface** — it requires a `.DMS` file from the rip's ANIM folder, which the bundle does not ship and Lively's property schema has no file-picker; the mode stays CLI-reachable on the shipped exe (`Lively.Player.Sh1.exe --cutscene F.DMS …`). The DMS TU (`sh1_dms.c`) rides the plain build like every other engine component.

## W102 A9 — the post-W100-b drift audit (PoC 3228925 → 0e14f03, v33.203): FULL PARITY, nothing to port

The W100-b sync (PoC 3228925) is still current: the PoC delta since is docs/tests only —
`git diff --stat 3228925..0e14f03 -- src/` is EMPTY (the V46 Y1/R4 citation-drift wave
(0735f04) touched AUDIT.md/MODES_GUIDE.md/README.md/corpus_recipe.md/docs/* + tools/tests/*
only; the rest is WORKLOG + version bumps 33.201→33.203). Measured, TU-by-TU, against PoC
main 0e14f03: **55/56 twin files byte-identical (`cmp`)** — the whole engine incl. the
w101-fleet TUs `sh1_anm.c`/`sh1_dms.c`/`sh1_playback_selfview.c`/`sh1_bgm.c` (no drift
there either) — and `sh1_main.c` differs ONLY by the seam: 21 diff hunks = the 11
`LIVELY_PLAYER` guard regions (19 marker lines, pre == post == 19) + graft padding + 8
comment-only deltas (2 shortened comments + 6 line-number citation re-anchors that point
at the TWIN's own shifted line numbers, e.g. PoC `:3513` → twin `:5107`, the graft's
~1590-line offset). **The plain-view proof:** with all `#if` regions evaluated for the
plain build (LIVELY_PLAYER undefined) and comments stripped, twin `sh1_main.c` ==
PoC 0e14f03 `sh1_main.c` LINE-IDENTICAL (3796 == 3796 lines, 0 diff) — the seam compiles
away completely and leaves the PoC TU. **PARITY: the plain
`gcc -O2 -std=c99 -Wall -Wextra -Wno-unused-parameter` build 0 warnings BOTH, binary md5
`67e8474323457a3f17ba48483f7d6514` == the PoC 0e14f03 build == the recorded W100-b value.**
The `-DLIVELY_PLAYER` host (LP_POSIX_STUB) build EXIT=0 with the known `lp_wndproc`
pointer-cast warning (the W87-V4 class; also present, the stub-macro unused-value pair +
the 2 unused `run_window_*` alternates — all test-stub-only, zero engine impact). GATES:
E-7 `w70_zip_update --sync-root --check` **118 source files 0 drift**; picker == bundle
61/61 order-sensitive (`g_lp_scenes` == `LivelyProperties.json` items == the 2.zip room
GLBs; the 4 chara GLBs the only extras; camdat 61 models, 0 dead rows, 0 orphans);
LivelyProperties.json **jsonschema-PASS** vs `schemas/livelyPropertiesSchema.json`;
the 3 CI regression gates **0.2892 / 38790 / 1014 ALL PASS** (gate1/gate2 exactly the
recorded W98/W100-b values; gate3 1014 vs the recorded 1001 — deterministic on this host
(rerun-identical), the host-libm/Pillow variance class, threshold >300); ipc16 end-to-end
PASS (the zig→gcc shim: handshake + scene switches SU0203/THRF9FE/SU0203 + both reload
acks + 0 Category:1 errors + clean exit 0); type16-logic PASS; nested-props PASS; yaml
PASS. The Lively-surfaces verdicts (aims 3/5/6): the schema exposes EXACTLY the 10 keys
the seam consumes (scene/envpair dropdowns, fog/snow/dither/wobble/flashlight/vcam/
mapdata checkboxes, the fps slider) — 0 dead settings, 0 missing consumers; **aim 3
(flashlight) EXPOSED as a default-on checkbox and wired live** (`lp_chekbox` →
`sh_flashlight_toggle`, gated by the engine's own `sh_env_flashlight_allowed` law — the
"disableable" contract holds); **aim 5 (special anims — fan/TVs/rides) deliberately NOT
a panel toggle**: the propAnims family (fanArray/tvNoise/…, parsed `sh1_scene.c`) is
data-driven from GLB extras and the v33 upstream law is default-ON with the CLI-only
opt-out (`--no-anims`, `g_animsForced`; the camdat `envAnimsDemo` checkbox is parsed
but IGNORED — "the schema doc + editor stop emitting the field" after the v33
silent-kill regression), so a panel checkbox defaulting off would REPRODUCE that
regression class — correct as-is; **aim 6 (mapLink/related-map) WIRED but not a panel
option**: the neighbor merge runs unconditionally-silent at BOTH seam load sites (boot
`sh1x_load_neighbors` + the live `lp_dropdown` switch, W87-K; `--maplink 0` is the
CLI-only regression A/B) — no schema key, so no dead-setting risk. COLLISIONS: none —
zero drift ports were needed; this section is additive and does not touch the vintage
paragraphs that open PR #40 (D5-1 printf-silencer, ee0d014f) refreshes to the W97 state,
nor PR #41's lp_wndproc routing hunks (both PR branches are based on pre-W100-b
core-separation and will need a routine rebase at merge).

## W102 TW2 — the audit-v49/integration wave-1 twin sync (water/drool render emit, lens-flare chase-kill, flashlight aim keys, vcam variable-dt, mapLink hostile guard, mapmsg ~L/\n)

The merged, verified PoC wave-1 fixes (branch `audit-v49/integration` @ 48ddb3b, the
`1dc67be..48ddb3b` src/ delta — 16 engine files) ported per the SH1_PORT.md laws:
**14 byte-copies + the fog_poc.c 3-way + the sh1_main.c 3-way.** The byte-copy class
held exactly as the W102 V6 census predicted: sh1_water.c, sh1_drool.c, drool_tim_data.h,
sh1_acid.c, sh1_fx_pass.c, sh1_lens_flare.c, sh1_render.c, sh1_preview.c, sh1_tvnoise.c,
sh1_platform.c, sh1_vcam.c, sh1_vcam.h, sh1_sh1x_ot.c, sh1_mapmsg.c — all verified
cmp-identical to PoC main BEFORE the copy, then the integration versions copied wholesale
(post-copy cmp-identical 14/14). **fog_poc.c is NOT byte-copy class anymore** (verified
first, as the V6 census was stale): PR #40's reimpl (6225d1a8, in this tree since the base)
re-grafted the D5-1 printf-silencer as fog_poc.c's LIVELY_PLAYER prelude — ported as a
3-WAY (base PoC main, theirs integration, ours the prelude tree): the sh1_drool.c include
(AFTER sh1_smoke.c, BEFORE sh1_raster.c) lands, the prelude preserved; plain-view
(conditional regions evaluated for the plain build + comments stripped) line-identical
to the PoC reference. **sh1_main.c 3-WAY** (base PoC main 1dc67be, theirs integration,
ours the twin seam tree): 1 conflict, seam-adjacency only (theirs' drool-init insertion
point == ours' W83 `g_lp_smoke_forced` graft point) — resolved keep-both (the seam graft
compiles away in the plain build; the hunk content lands whole). PROOFS: the seam diff
pre == post — the same 21-hunk seam (11 `#ifdef LIVELY_PLAYER` guard regions + graft
padding + the comment re-anchors), the 1709 graft-added lines and 28 replaced base lines
BYTE-IDENTICAL pre == post; merged-vs-ours delta BODY (295 lines) == EXACTLY the PoC
delta BODY (set-identical); the plain-view of the merged twin sh1_main.c == the PoC
reference LINE-IDENTICAL (4013 lines). The fixes: the A3-F1/F1b flashlight AIM-KEY fix
(user_light_aim takes LiveApp + clears g_userLightRotGlbDefault — the beam was stuck at
the SH_LIGHT_DIR_CAM constant on every GLB-default room — + the PAUSED pose refresh),
the A2 lens-flare CHASE-KILL (vcam_flare_chase_kill + the chaseKill carry, consumed in
fx_pass after the ease), the A1-F1/F2/F5/F6/F7 drool set (the strand Q8 endpoints, the
render collect + sheets 4/5, the strict acid landing, the no-EXTRAs truth), the A5 vcam
VARIABLE-DT (VCAM_DT_Q12_TICK/STALL, the railWalkT integer accumulator), the A7 mapLink
HOSTILE GUARD + case-blind dup, the A7-F2/F3 mapmsg ~L/`\n` laws, the A3-F2 --env-dump
routing into the deterministic shot paths, the FOGPOC_LIGHTTEST facility.

**THE PARITY MD5 (the W100-b contract, honestly stated):** the plain
`gcc -O2 -std=c99 -Wall -Wextra -Wno-unused-parameter` build is 0 warnings, and the twin
binary md5 `99bfc9e20a4450e52838e17ce1e1e126` **== the PoC build of (integration 48ddb3b
+ the w102-animstatus wave 8de18d4, merged with base 1dc67be — the twin's own committed
engine vintage since the W102 sync)** — byte-identical binaries, and the twin minus the
seam minus the animstatus wave == the integration engine exactly (all 56 files: only
fog_poc.c (the prelude) + sh1_main.c (the seam + the FONT16 dir[5] hunk) differ from the
reference; the 5 animstatus files == the PoC main 8de18d4 content). The STOCK
integration build (a90bc7388389a316cd6a5e5b0f7ca02c) differs from the twin by exactly the
w102-animstatus wave (sh1_anm.c transpose fix, sh1_bgm.c V48 pair, sh1_dms.c/
sh1_dms_dr_tab.h/sh1_playback_selfview.c anim-status schedules, the sh1_main.c FONT16
hunk) — PoC main content since v33.205 that the integration branch (based on v33.204)
predates: NOT a seam leak, NOT a missing hunk (the decomposition above proves it), and
reverting it would put the twin BEHIND PoC main. Render determinism: the twin `--shot`
== the reference build's `--shot` BYTE-IDENTICAL (and == the stock integration build on
the SUFFFE water scene — the animstatus paths are cutscene/BGM, not exercised by the
water render). The `-DLIVELY_PLAYER` host (LP_POSIX_STUB) build EXIT=0, 22 warnings vs
21 pre-port — the ONLY delta `ltAim` set-but-not-used (the D5-1 silencer class: printf is
((void)0) in the LP build, so a variable read only inside printf args reads as unused) —
plus the known lp_wndproc pointer-cast + stub-macro classes, unchanged. GATES: the 3 CI
regression gates **0.2892 / 38790 / 1014 ALL PASS** (gate1/gate2 exactly the recorded
values; gate3 1014 = the A9 host reading, inside the 1001-1014 recorded band — the
drool/flare fixes did not shift the SUFFFE water render); E-7 `w70_zip_update --sync-root
--check` **118 source files 0 drift**; nested-props PASS; type16-logic PASS; ipc16
end-to-end PASS (the zig→gcc shim: handshake + scene switches SU0203/THRF9FE/SU0203 +
both reload acks + 0 errors + clean exit 0). No asset change, no 2.zip repack, no schema
change, no version bump (the lively scheme). This section is additive; PR #40 owns the
vintage paragraphs.

## CI

`.github/workflows/sh1-app.yml` (windows-latest): zig cc builds the native player, dotnet builds the app, the bundle + player are staged, three regression gates run (render non-blank, SU0203 motion, SUFFFE waterfall), and tag pushes publish a release.

## Verify locally

```
zig cc -target x86_64-windows-gnu -O2 -std=c99 -DLIVELY_PLAYER \
    -o Lively.Player.Sh1.exe src/Lively/Lively.Player.Sh1/fog_poc.c -luser32 -lgdi32
dotnet build src/Lively/Lively/Lively.csproj -p:EnableWindowsTargeting=true
```

## Legal

Lively Wallpaper: GPL-3.0 (rocksdanister/lively-community). The SH1 engine code: GPL-3.0, logic ported from silent-hill-decomp research. Scene data: © Konami, non-commercial fan preservation. Not affiliated with Konami.
