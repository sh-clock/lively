# Lively Wallpaper — SH1 Fog Engine port

Fork of [Lively Wallpaper](https://github.com/lively-community/lively) (GPL-3.0) with a **native Silent Hill 1 fog-engine wallpaper type integrated into the app itself** — not an external exe package.

## What was added

**`WallpaperType.sh1`** — a new first-class wallpaper type:

- `src/Lively/Lively.Player.Sh1/` — the GPL engine (`fog_poc.c` + embedded TIM assets, the sh-clock/PoC tree **@ 0487716, v33.63** (W54/W56-resynced: the twin matches PoC main modulo the open lively PR #21 drift hunks — comment restorations + the E-10-3 COLOR plane — and this branch's PoC-#268 port). V42 resynced from the stale v39 base: D-1/D-2 TV 4bpp, D-F2 clut, A-F1 glint, the sprite-quad interior + (v2,v1,v3) split, C-1..C-5 + the V42 C-2 flare occluded-branch gate, A-3..A-6, B-1/B-6/B-B1/B-B9/A-F6/C-F1..C-F3, E-1..E-5/E-8..E-13 CLI hardening, --snow-seed, the R-restart group, Gate-2 chain, light.ahead mode-2) with a `#ifdef LIVELY_PLAYER` seam: lively `--wallpaper-*` args, stdout JSON IPC (`msg_hwnd`/`msg_wploaded` handshake), a stdin command thread (suspend/resume/close + **live** `lp_dropdown` scene/env switches and `lp_chekbox` fog/snow/dither/wobble/flashlight toggles), and a borderless `WS_POPUP` window loop. The `#ifdef LIVELY_PLAYER` seam (plus the `LP_POSIX_STUB` Linux test surface, compiled out on Windows) is engine-math-neutral; the full file diff vs PoC main = the seam + the sanctioned main()-layer inherited hunks + the open PR #21 drift hunks (comment restorations + the E-10-3 COLOR plane + the FOGPOC_FXDBG trace args); the V42-era C-2 flare-gate delta is GONE — the W54 twin resync landed that gate in PoC main too (zero flare-region code diff hunks as of 0487716; the region's six remaining raw hunks — the flare-gate comment block at twin 12778-12794 on this branch — are comment-only: PR #21's lens-flare comment reword, the `--`→`—` + "The port's"→"The PoC's" restoration). The sanctioned main()-layer hunks (the S19 `--tim-file` viewer before camdat discovery — the one plain-mode delta, re-landed by the w8 audit after it silently went missing; the three S18 `<dir>/sh1/` bundle probes for camdat/scene/default GLB live INSIDE the LIVELY_PLAYER seam, LIVELY-only; zero engine math, render-parity-neutral; plain CLI differs from PoC in exactly one case: a lone `--tim-file` boots the viewer here where PoC exits "cannot find camdat.json" — `--input <bundle>` boots the bundled scene only via the seam's probe, the plain CLI is otherwise identical). Plain-mode render probes are md5-equal vs the PoC binary except the E-10-3 rooms pending PR #21: W56 (a56a) measured 6/6 twin-pre==twin-post for the #268 port and 4/6 vs the PoC binary on core-separation — DRFD00/DRU0100 differ exactly by the #21 E-10-3 plane (DRFD00 a7686224… vs 926dc5c3…, DRU0100 93c5324f… vs 664aa7cd…), 16/16-equal on the #21 branch per the W55 v3l verification. The plain binary is now byte-count-equal to the PoC binary (442,680 B each with PoC's exact flags — the W54 resync closed the old 512 B gap). `tim_load` is byte-identical to PoC main's V41-E5 hardened form (exact read-extent checks); the S19-local plen/cavail clamps were dropped — cavail was provably dead under PoC's blen checks, and the plen clamp's acceptance narrowing (reject plen-understating files) gave way to PoC's documented plen-advisory semantics (file-length-bounded reads either way).
- `src/Lively/Lively/Core/Wallpapers/Sh1Wallpaper.cs` — the app-side `IWallpaper` player (modeled on `WebWebView2`): launches `plugins\sh1\Lively.Player.Sh1.exe`, reads the stdout handshake, delivers stdin commands.
- `WallpaperPluginFactory` dispatch, `WallpaperType.sh1` enum member, `WallpaperExtensions` (directory-project + device-input), `Constants.PlayerPartialPaths.Sh1Path`, `ResourceService` names, `WallpaperLibraryFactory` import case.
- `bundle/wallpapers/2.zip` — the bundled SH1 wallpaper (44 scene GLBs + camdat + schema-valid `LivelyProperties.json`) that auto-installs into the user's library on first boot; the Customise panel drives it live.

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
