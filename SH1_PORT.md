# Lively Wallpaper — SH1 Fog Engine port

Fork of [Lively Wallpaper](https://github.com/lively-community/lively) (GPL-3.0) with a **native Silent Hill 1 fog-engine wallpaper type integrated into the app itself** — not an external exe package.

## What was added

**`WallpaperType.sh1`** — a new first-class wallpaper type:

- `src/Lively/Lively.Player.Sh1/` — the GPL engine (since the **W67 core separation** (983d45fb, merged as 3838b9bd/PR #30): `fog_poc.c` is the UNITY-BUILD STUB — it `#include`s the `sh1_*.c` components in stub order; since the **W87-c resync** the TU layout matches the PoC's 1:1 (24 engine components incl. the W80 `sh1_mapdata.c`, the W80 DMS `sh1_dms.c`, the W82 `sh1_vcam.c`/`sh1_vcam.h` + `sh1_glass.c`, the W83 `sh1_acid.c`/`sh1_smoke.c`, and `sh1_preview.c` as its own TU — the preview no longer rides inside `sh1_playback_selfview.c`; the D5-1 printf-silencer moved with it to the top of `sh1_preview.c`)) + embedded TIM assets (the W82/W83 `glass_tim_data.h`/`acid_tim_data.h`/`smoke_tim_data.h` included). The engine follows the sh-clock/PoC main **through the W87 acid/smoke port**: the plain `gcc -O2 -std=c99` build (no `-DLIVELY_PLAYER`) is **md5-IDENTICAL** to the PoC main build at the pre-fireTex tip (v33.137 content — `978827cead45e2c6c5d173996b19beeb` both, 0 warnings, re-proven on the W87-V4 merged tree; the sh1_water.c TU is the PoC v33.139 file VERBATIM and the plain CLI has ZERO engine delta). PoC main has since moved to **v33.139** (0e97435): the twin now lags EXACTLY the W87-o fireTex class — `fire_tim_data.h` (the verbatim disc FIRE.TIM replacing the procedural fallback), `sh1_scene.c`'s >=128x136 override gate + memcpy fix, `sh1_fire.c` comment updates, and the 18 fire-room GLBs carrying `SH1X.fireTex` — a measured 5-file engine-TU delta (all other TUs byte-identical), left for the corpus owner's resync by design. The ONLY lively delta vs the PoC is the **`#ifdef LIVELY_PLAYER` seam** (all in `sh1_main.c`: the wallpaper `--wallpaper-*` arg family, stdout JSON IPC (`msg_hwnd`/`msg_wploaded` handshake), a stdin command thread (suspend/resume/close + **live** `lp_dropdown` scene/env switches and `lp_chekbox` fog/snow/dither/wobble/flashlight/**vcam**/**mapdata** toggles), the LP_POSIX_STUB Linux test surface, and a borderless `WS_POPUP` window loop) + the D5-1 printf-silencer block at the top of `sh1_preview.c` — every seam region compiles away in the plain build (the W65/W68 parity contract). The seam's live scene switch re-binds the W77 fire AND the W82/W83 glass/acid/smoke families + the one-way sheet restores for payload-less rooms, and re-arms the W82 `--vcam` runtime against the switched room's own `SH1X.cameras.zones` table. `tim_load` is byte-identical to PoC main's V41-E5 hardened form (exact read-extent checks).
- `src/Lively/Lively/Core/Wallpapers/Sh1Wallpaper.cs` — the app-side `IWallpaper` player (modeled on `WebWebView2`): launches `plugins\sh1\Lively.Player.Sh1.exe`, reads the stdout handshake, delivers stdin commands.
- The mapLink neighbor merge is wired at BOTH load sites of the seam (W87-K): the wallpaper boot goes through main()'s own `sh1x_load_neighbors` site, and the live `lp_dropdown` scene switch runs the same merge at the same point in the order (after the scene/camdat swap, before `snow_init`) — silent no-op when the neighbor GLBs are absent, exactly like a fresh boot. The seam's `LP_SEP` is `'/'` on every platform: `sh1x_load_neighbors` splits the neighbor dir with `strrchr(dir, '/')`, so a `'\\'` would make the dir fall back to the CWD and silently kill aim 6 on the shipped Windows exe (W87-K fix; mingw/ucrt `fopen`+`stat` accept the mixed form).
- `WallpaperPluginFactory` dispatch, `WallpaperType.sh1` enum member, `WallpaperExtensions` (directory-project + device-input), `Constants.PlayerPartialPaths.Sh1Path`, `ResourceService` names, `WallpaperLibraryFactory` import case.
- `bundle/wallpapers/2.zip` — the bundled SH1 wallpaper (60 scene GLBs — 45 camdat scenes + 15 mapLink neighbor GLBs — + camdat + schema-valid `LivelyProperties.json`) that auto-installs into the user's library on first boot; the Customise panel drives it live. The W87-c resync refreshed the corpus to the **wallpaper twin's fresh W86 re-rip** (all 60 GLBs + camdat.json byte-identical to `repos/wallpaper/app/src/main/assets/sh1/`; every 2.zip entry byte-identical to the source bundle dir — 61 files under `sh1-wallpaper/sh1/` + `LivelyInfo.json` + `LivelyProperties.json` + `preview.png`, 64 entries, the W65 protocol). The scene dropdown lists 44 scenes: the 45th camdat scene (the DR01FE water room) and the 15 mapLink neighbors are camdat/CLI-reachable (`--glb DR01FE.glb --camdat …` boots it with its own 'water ripples ambient' track) but are not dropdown entries — g_lp_scenes and LivelyProperties.json both hold exactly 44; the Android wallpaper twin, whose picker is fed from the 60-model camdat, exposes all 60.

## The W80–W83 engine modes and their wallpaper surfaces (W87-c)

- **glass / acid / smoke particles** (W82/W83): `SH1X.envEffects`-gated exactly like the W77 fire — **no panel property** (the wallpaper twin's picker exposes none of the four either); the seam's live scene switch re-binds them for the switched room (the fire pattern: the env gate + overlay binding + the one-way sheet restores). `--glass`/`--acid`/`--smoke` remain CLI test-render switches.
- **`--vcam`** (W82, the per-tick `vcExecCamera` camera runtime): exposed as the **`vcam` checkbox** ("Game camera (per-tick camera system)") — restored at boot (the full boot recipe: the room's `SH1X.cameras.zones` table, Harry from the track pose, the map-load warp) and toggled LIVE (Type 18); the live scene switch re-arms it against the switched room's own zones table. All 60 corpus GLBs carry the zones table (verified boot 60/60).
- **`--map-data-debug`** (W80, the collision/speed-zone/map-point overlay): exposed as the **`mapdata` checkbox** ("Map data overlay (debug)") — the overlay's draw gate is the plain global the CLI flag sets; toggled LIVE and restored at boot.
- **`--cutscene`** (W80, the DMS playback): **no panel surface** — it requires a `.DMS` file from the rip's ANIM folder, which the bundle does not ship and Lively's property schema has no file-picker; the mode stays CLI-reachable on the shipped exe (`Lively.Player.Sh1.exe --cutscene F.DMS …`). The DMS TU (`sh1_dms.c`) rides the plain build like every other engine component.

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
