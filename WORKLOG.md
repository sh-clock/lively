# WORKLOG

## W120 — the dynamic-builds law: no prebuilt GLBs / zip seeds in git; the corpus stages from the glbc- factory feed at build time

The owner's verdict: "the HERO.glb and all other models, including character
models, should ALREADY be DYNAMICALLY built and CACHED through the glb
factory system, not prebuilt" — so nothing prebuilt is stored in this repo's
git anymore; the gates and the build stage the corpus from the factory feed
(the newest `glbc-<fp>` release of sh-clock/PoC, the W116 toolchain-cache
law) and the shipped artifacts are built at CI time.

* Removed the 71 committed prebuilt GLBs under
  `bundle/wallpapers/sh1-wallpaper/sh1/` (~319 MB, the W119 staged set:
  60 rooms + ERFFFE + the chara GLBs incl. the 39.5 MB HERO) AND the
  committed `bundle/wallpapers/2.zip` seed (51.1 MB — the 249 MB repack
  that the feed produces exceeded the 100 MB blob limit anyway; the seed
  was the only reason it never landed). ~370 MB of prebuilt bytes out of
  git. The engine inputs (DMS/ANM, camdat.json, LivelyInfo/Properties,
  preview.png) stay — rip inputs and authored JSON, not factory outputs.
* `scripts/sh1_glb_manifest.txt` (new, text): the curated corpus SHAPE —
  the 71 GLB names the shipped bundle carries.
* `scripts/w120_fetch_glbs.py` (new, stdlib Python — one code path for the
  Linux ipc16-gate job AND the Windows build job): resolves the NEWEST
  glbc- release carrying `sh1-glbs-full-<fp>.zip`, downloads it
  (anonymous browser_download_url — the signed S3 redirect needs no auth,
  and re-sending an Authorization header would break it), and stages the
  manifest-exact corpus into the bundle dir (copy + prune non-manifest).
  The no-feed / missing-manifest-name paths are HARD ERRORS (exit 1,
  loud) — the W114 graceful fallbacks ("the committed prebuilt GLBs
  ship") are GONE because nothing prebuilt exists to fall back to.
  `--tag-only` prints the feed tag; on CI it also writes `GLBC_FP` to
  GITHUB_ENV for the artifact-name provenance.
* `scripts/w70_zip_update.py`: new `--create` mode — BUILDS the 2.zip at
  CI time from the sync-root source dir (every file under
  sh1-wallpaper/ as `sh1-wallpaper/<rel>`, deflate, 1980 timestamps),
  then the existing `--check` proves the E-7 freshness. Tested locally:
  create + check round-trip 0 drift.
* `.github/workflows/sh1-app.yml`: the ipc16-gate job (Linux) gained the
  REQUIRED feed step (the W115 audio-carry gate scans the staged chara
  GLBs — it read the committed ones before); the build job's inline W114
  pwsh feed (94 lines of graceful fallbacks) was REPLACED by the
  `w120_fetch_glbs.py` step + the w70 create/check pair; the package step
  names the app ZIP with the corpus fingerprint
  (`lively-sh1-<ref>-glbc<fp>.zip`) — this twin's release channel is
  tag-driven (no bump job), so the corpus provenance rides the artifact
  name (the upload glob `lively-sh1-*.zip` still matches).
* SH1_PORT.md: the CI section rewritten for W120 (supersedes W114-T1) +
  the local "Verify locally" block starts with the one-command corpus
  fetch (`python3 scripts/w120_fetch_glbs.py`).
* Verified: all 71 manifest names present in the live
  glbc-3e560bf09152 corpus (zip central-directory listing via range
  requests — no 1.2 GB download needed for the name check); tag-only,
  pinned, and bad-pin paths tested live; the create/check zip flow
  tested locally.

Accepted risk: a transient GitHub API outage now fails the gates/build
loudly (no silent stale corpus can ship — that is the point of the law).
The feed download is a release-asset read of a public repo (free); each
consuming job (ipc16-gate, build) pulls the ~1.2 GB zip once.
