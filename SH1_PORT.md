# Lively Wallpaper — SH1 Fog Engine port

Fork of [Lively Wallpaper](https://github.com/lively-community/lively) (GPL-3.0) with a **native Silent Hill 1 fog-engine wallpaper type integrated into the app itself** — not an external exe package.

## What was added

**`WallpaperType.sh1`** — a new first-class wallpaper type:

- `src/Lively/Lively.Player.Sh1/` — the GPL engine (since the **W67 core separation** (983d45fb, merged as 3838b9bd/PR #30): `fog_poc.c` is the UNITY-BUILD STUB — it `#include`s the **32** `sh1_*.c` components in the PoC's own stub order, 1:1 with the PoC layout since the **W87 resync** (the W87-K port: the REALTIME-PREVIEW section moved out of `sh1_playback_selfview.c` into its own `sh1_preview.c` TU and the W80/W82/W83 TUs — DMS, glass, acid, smoke, mapData, vcam — joined at the PoC's positions; the ONE lively hunk in `sh1_preview.c` is the w8-audit D5-1 `LIVELY_PLAYER` printf silencer at its top). The W67 split itself was proven lossless at split time: `cat(components in stub order) == the pre-split monolith` md5 `c6f9a06de5349fdbb5112a70672ad91b` both (a split-time proof — the engine has evolved in both trees since; the twin tracks the PoC stub order so the invariant holds by construction). The tree is the sh-clock/PoC engine **@ c5bba4b, v33.133** (W87-K re-pinned from the stale `30c8ce3, v33.88`; the W87 resync ported the whole W77–W86 engine backlog — the W80-a GTE fixed-point transform (`--ps1`), the W78 4:3 presentation + W80 480i, the W79 G4 veil + particle-blitter GPU gates, the W80 DMS cutscene mode + MapDataRun, the W82 glass family + vcam runtime + the W84 far-watch/through-door rail, the W83 acid + smoke families, the W86 camera waves). The plain-mode parity is re-proven at the new pin: the twin PLAIN `gcc -E -P -std=c99` preprocessed output is BYTE-IDENTICAL to the PoC main build (22,605 lines each — W87-K re-measured), and the plain binary is md5-IDENTICAL to the PoC binary (654,256 B each, md5 `db39503ce74b130025138aa555b1c993`, 0 warnings, PoC's exact flags `cc -O2 -std=c99 -Wall -Wextra -Wno-unused-parameter … -lm`; the render matrix 9/9 rooms md5-identical, W87-K: APU0002/DR0000/DR01FE/DRFD00/DRU0100/SUFFFE/SU0203/ER01FC/HP00FF via `--benchmark --save-final` on the PoC glbs_v33 corpus). The remaining twin-only text is exactly the `#ifdef LIVELY_PLAYER` seam (plus comment-only hunks), all engine-math-neutral: lively `--wallpaper-*` args, stdout JSON IPC (`msg_hwnd`/`msg_wploaded` handshake), a stdin command thread (suspend/resume/close + **live** `lp_dropdown` scene/env switches and `lp_chekbox` fog/snow/dither/wobble/flashlight toggles), a borderless `WS_POPUP` window loop, and the seam extensions for the W82/W83 families (the glass/acid/smoke CLI-verdict statics + live scene-switch re-binds and the `--vcam` re-arm, all following the W77 fire pattern). The `LP_POSIX_STUB` Linux test surface is compiled out on Windows. `tim_load` is byte-identical to PoC main's V41-E5 hardened form (exact read-extent checks).
- `src/Lively/Lively/Core/Wallpapers/Sh1Wallpaper.cs` — the app-side `IWallpaper` player (modeled on `WebWebView2`): launches `plugins\sh1\Lively.Player.Sh1.exe`, reads the stdout handshake, delivers stdin commands.
- The mapLink neighbor merge is wired at BOTH load sites of the seam (W87-K): the wallpaper boot goes through main()'s own `sh1x_load_neighbors` site, and the live `lp_dropdown` scene switch runs the same merge at the same point in the order (after the scene/camdat swap, before `snow_init`) — silent no-op when the neighbor GLBs are absent, exactly like a fresh boot. The seam's `LP_SEP` is `'/'` on every platform: `sh1x_load_neighbors` splits the neighbor dir with `strrchr(dir, '/')`, so a `'\\'` would make the dir fall back to the CWD and silently kill aim 6 on the shipped Windows exe (W87-K fix; mingw/ucrt `fopen`+`stat` accept the mixed form).
- `WallpaperPluginFactory` dispatch, `WallpaperType.sh1` enum member, `WallpaperExtensions` (directory-project + device-input), `Constants.PlayerPartialPaths.Sh1Path`, `ResourceService` names, `WallpaperLibraryFactory` import case.
- `bundle/wallpapers/2.zip` — the bundled SH1 wallpaper (60 scene GLBs — 45 camdat scenes + 15 mapLink neighbor GLBs — + camdat + schema-valid `LivelyProperties.json`) that auto-installs into the user's library on first boot; the Customise panel drives it live. The scene dropdown lists 44 scenes: the 45th camdat scene (the DR01FE water room) and the 15 mapLink neighbors are camdat/CLI-reachable (`--glb DR01FE.glb --camdat …` boots it with its own 'water ripples ambient' track) but are not dropdown entries — g_lp_scenes and LivelyProperties.json both hold exactly 44; the Android wallpaper twin, whose picker is fed from the 60-model camdat, exposes all 60.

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
