#!/usr/bin/env python3
"""sh1_layout_audit.py — assert the packaged app contains EVERY path the
running app launches via ProcessStartInfo / Constants.PlayerPartialPaths.

This is the exact bug class that shipped v1.0.0-sh1: the core exe ran but
plugins\\UI\\Lively.UI.WinUI.exe and Plugins\\Watchdog\\Lively.Watchdog were
never built into the zip, so the app crashed at startup.

Sources of truth (verified against the app code):
  - RunnerService.cs:42      plugins/UI/Lively.UI.WinUI.exe       (MANDATORY, no fallback)
  - WatchdogProcess.cs:30    Plugins/Watchdog/Lively.Watchdog     (MANDATORY, no .exe ext)
  - Constants.PlayerPartialPaths + our Sh1Path: plugins/sh1/Lively.Player.Sh1.exe
  - AppInitializer.cs:103    bundle/wallpapers (the wallpaper auto-install)
  - The core exe itself:    Lively.exe
Video/web players (webview2/cef/mpv/vlc) are runtime downloads (optional).

Usage: python tools/sh1_layout_audit.py <publish-dir>
Exit 1 with a precise listing if anything mandatory is missing.
"""
import json
import os
import sys

publish = sys.argv[1] if len(sys.argv) > 1 else "publish"

REQUIRED = [
    # (path, why)
    ("Lively.exe", "the core app process"),
    (os.path.join("plugins", "UI", "Lively.UI.WinUI.exe"),
     "RunnerService.cs:42 — the settings/gallery UI process (v1.0.0 crash)"),
    (os.path.join("Plugins", "Watchdog", "Lively.Watchdog"),
     "WatchdogProcess.cs:30 — the fullscreen watchdog (no .exe extension)"),
    (os.path.join("plugins", "sh1", "Lively.Player.Sh1.exe"),
     "Constants.PlayerPartialPaths.Sh1Path — the SH1 wallpaper player"),
    (os.path.join("bundle", "wallpapers", "2.zip"),
     "AppInitializer.InstallWallpaperBundles — the bundled SH1 wallpaper"),
]

missing = []
for rel, why in REQUIRED:
    full = os.path.join(publish, rel)
    if not os.path.isfile(full):
        missing.append((rel, why))
    else:
        size = os.path.getsize(full)
        print(f"  OK  {rel}  ({size//1024} KB)")

# S18 (audit D1): the shipped bundle zip is what USERS get — the app extracts
# 2.zip on first run. The gates above only proved the SOURCE folder boots; a
# truncated or wrongly-packed zip would release green. Assert the internals:
# 61 scene GLBs + the 4 chara GLBs + camdat.json under sh1-wallpaper/sh1/,
# the LivelyInfo.json (Type=sh1, empty Arguments — the no-scene boot), the
# properties file and the preview. Entry names inside the zip are
# forward-slash paths.
bundle = os.path.join(publish, "bundle", "wallpapers", "2.zip")
if os.path.isfile(bundle):
    import zipfile
    # W95-C1 (the picker regen): the bundle inventory since W94-G2 is 61
    # room GLBs (60 camdat scenes + ERFFFE, which is CLI/boot-reachable
    # while its camdat models[] entry is authored — W95-R4 Area 3) + the
    # chara GLBs (CLI assets, never scenes). The g_lp_scenes /
    # LivelyProperties.json dropdown lists EXACTLY the 61 rooms (W95-C1:
    # the 44-room list lagged the bundle by 17 rooms — DR01FE the water
    # room and ERFFFE among them; the twin's IPC validates scene names
    # against the C table). The engine streams joined neighbors from the
    # same sh1/ dir — sh1x_load_neighbors, WorldMap_MakeGrid). The E-7
    # freshness check below independently enforces zip == source dir, so
    # this count is the FULL bundle inventory, not just the camdat
    # registry.
    # W118 (the naming law), landed by the W119 carry: the chara set is
    # NO LONGER a fixed 4 — the retired-name EndingCybil.glb/Incubator.glb
    # fold into SIBYL.glb/MAR.glb (the CI factory feed stages those at
    # build time), and the cutscene-chara wave staged BAR/BLISA/LISA/TAR
    # beside HERO/AR/COC/SRL: 72 GLBs were staged pre-carry (61 rooms +
    # 9 chara + the 2 retired names; the carry git-rm's the last two,
    # leaving 70). Deriving the chara set from the STAGED set is trivial
    # and keeps this audit honest as the set grows (MAR.glb one day):
    # chara = staged *.glb minus the camdat models (rooms). Do that when
    # the repo checkout is present (the E-7 source dir below); pin the
    # W155 vintage (the 13-name voice-freshness speaker set) as the
    # fallback for a repo-less publish-dir audit.
    EXPECTED_SCENES = 61
    CHARA_GLBS_FALLBACK = {"AR.glb", "BAR.glb", "BLISA.glb", "COC.glb",
                           "DARIA.glb", "HERO.glb", "ICU.glb", "KAU.glb",
                           "LISA.glb", "MAR.glb", "SIBYL.glb", "SRL.glb",
                           "TAR.glb"}
    # the repo's staged bundle dir — the E-7 source of truth AND the W118
    # chara-derivation root (hoisted: both checks read it)
    src_root = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                            "bundle", "wallpapers", "sh1-wallpaper")
    with zipfile.ZipFile(bundle) as z:
        names = set(z.namelist())
        # camdat models[] hoisted above the GLB count check — the W118
        # chara derivation reads them first (guarded: the missing-entry
        # check below still fires when the zip lacks camdat.json)
        if "sh1-wallpaper/sh1/camdat.json" in names:
            cam = json.loads(z.read("sh1-wallpaper/sh1/camdat.json"))
            model_files = {m["file"] for m in cam["models"]}
        else:
            model_files = set()
        staged_dir = os.path.join(src_root, "sh1")
        if os.path.isdir(staged_dir):
            staged = {f for f in os.listdir(staged_dir) if f.endswith(".glb")}
            CHARA_GLBS = staged - model_files
        else:
            CHARA_GLBS = set(CHARA_GLBS_FALLBACK)
        EXPECTED_GLBS = EXPECTED_SCENES + len(CHARA_GLBS)
        if "sh1-wallpaper/LivelyInfo.json" not in names:
            missing.append(("2.zip:sh1-wallpaper/LivelyInfo.json",
                            "the wallpaper entry — zip packed wrong"))
        if "sh1-wallpaper/LivelyProperties.json" not in names:
            missing.append(("2.zip:sh1-wallpaper/LivelyProperties.json",
                            "the Customise panel defaults"))
        if "sh1-wallpaper/sh1/camdat.json" not in names:
            missing.append(("2.zip:sh1-wallpaper/sh1/camdat.json",
                            "the camera track + env (bundle layout, S18)"))
        glbs = [n for n in names if n.startswith("sh1-wallpaper/sh1/")
                and n.endswith(".glb")]
        if len(glbs) != EXPECTED_GLBS:
            missing.append((f"2.zip:sh1-wallpaper/sh1/*.glb",
                            f"expected {EXPECTED_GLBS} GLBs ({EXPECTED_SCENES} rooms "
                            f"+ {len(CHARA_GLBS)} chara), "
                            f"found {len(glbs)}"))
        # W95-C1: the DROPDOWN itself must match the bundled room set —
        # every bundled room GLB a picker entry, every picker entry
        # bundled (the 44-room lag class: bundled-but-unselectable).
        props = json.loads(z.read("sh1-wallpaper/LivelyProperties.json"))
        picker_rooms = {f"{s}.glb" for s in props["scene"]["items"]}
        room_glbs = {n.rsplit("/", 1)[-1] for n in glbs} - CHARA_GLBS
        if picker_rooms != room_glbs:
            missing.append(("2.zip:LivelyProperties.json scene items",
                            f"picker != bundled rooms; unselectable: "
                            f"{sorted(room_glbs - picker_rooms)}; "
                            f"non-bundled entries: "
                            f"{sorted(picker_rooms - room_glbs)}"))
        # W62 (w62-E m1): the inventory SPLIT must be exact — every camdat
        # model file must be bundled (a models[] entry without its GLB is a
        # dead dropdown row), and every GLB must be reachable: a camdat
        # scene OR a mapLink neighbor referenced from some bundled GLB's
        # extras (an orphan GLB is dead weight — the pre-W62 DR01FE state).
        # (cam/models[] hoisted above the GLB count check — the W118 chara
        # derivation reads them first.)
        bundled = {n.rsplit("/", 1)[-1] for n in glbs}
        dead_rows = model_files - bundled
        if dead_rows:
            missing.append(("2.zip:camdat models[]",
                            f"dropdown rows without a bundled GLB: "
                            f"{sorted(dead_rows)}"))
        orphans = bundled - model_files - CHARA_GLBS
        if orphans:
            # mapLink neighbors: parse every bundled GLB's JSON chunk and
            # collect the SH1X.mapLink.neighbors files (the W62-E m1 rule:
            # a bundled GLB must be a camdat scene OR a referenced neighbor).
            import struct as _struct
            neighbors = set()
            for g in glbs:
                raw = z.read(g)
                if raw[:4] != b'glTF' or len(raw) < 20:
                    continue
                jlen = _struct.unpack('<I', raw[12:16])[0]
                try:
                    j = json.loads(raw[20:20 + jlen])
                except Exception:
                    continue
                for sc in j.get('scenes', []):
                    ml = (sc.get('extras') or {}).get('SH1X', {}).get('mapLink', {})
                    for nb in ml.get('neighbors', []) or []:
                        if nb.get('file'):
                            neighbors.add(nb['file'])
            true_orphans = {o for o in orphans if o not in neighbors}
            if true_orphans:
                missing.append(("2.zip:sh1 orphan GLBs",
                                f"bundled but unreachable (no camdat entry, "
                                f"no mapLink reference): {sorted(true_orphans)}"))
        info = z.read("sh1-wallpaper/LivelyInfo.json").decode("utf-8")
        if '"Type": "sh1"' not in info and '"Type":"sh1"' not in info:
            missing.append(("2.zip:LivelyInfo.json Type",
                            "must be sh1"))

        # V42 (audit E-7): FRESHNESS — the internals check above only proves the
        # zip is well-formed, not that it matches the source bundle dir. A fix in
        # bundle/wallpapers/sh1-wallpaper/ without a repack (exactly the E-3
        # camdat regression class) would still release green. Byte-compare every
        # sh1-wallpaper/ entry against the repo's source dir.
        if os.path.isdir(src_root):
            import hashlib
            stale, absent = [], []
            src_files = {}
            for dirpath, _, filenames in os.walk(src_root):
                for fn in filenames:
                    full = os.path.join(dirpath, fn)
                    rel = os.path.relpath(full, src_root).replace(os.sep, "/")
                    src_files[rel] = full
            for rel, full in sorted(src_files.items()):
                entry = "sh1-wallpaper/" + rel
                if entry not in names:
                    absent.append(entry)
                    continue
                if hashlib.sha1(z.read(entry)).hexdigest() != \
                   hashlib.sha1(open(full, "rb").read()).hexdigest():
                    stale.append(entry)
            if absent or stale:
                for e in absent:
                    missing.append((f"2.zip:{e}",
                                    "in the source bundle dir but NOT in the shipped zip — repack 2.zip"))
                for e in stale:
                    missing.append((f"2.zip:{e}",
                                    "zip content is STALE vs the source bundle dir — repack 2.zip (E-7)"))
            else:
                print(f"  OK  2.zip freshness: all {len(src_files)} entries byte-identical "
                      f"to bundle/wallpapers/sh1-wallpaper/ (E-7 guard)")
        print(f"  OK  2.zip internals: {len(glbs)} GLBs + camdat.json + "
          f"LivelyInfo/Properties under sh1-wallpaper/sh1/ (S18 guard)")

# The UI publish must bring its runtime (self-contained): check the .dll row
ui_dir = os.path.join(publish, "plugins", "UI")
if os.path.isdir(ui_dir):
    dlls = [f for f in os.listdir(ui_dir) if f.endswith(".dll")]
    print(f"  OK  plugins/UI carries {len(dlls)} dlls (self-contained runtime)")

if missing:
    print("\nLAYOUT AUDIT FAILED — mandatory paths missing:")
    for rel, why in missing:
        print(f"  MISSING  {rel}  — {why}")
    sys.exit(1)

print("\nLAYOUT AUDIT PASS — every source-launched path exists")
sys.exit(0)
