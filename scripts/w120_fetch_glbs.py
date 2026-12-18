#!/usr/bin/env python3
"""w120_fetch_glbs.py — W120 (the dynamic-builds law): stage the sh1 GLB
corpus the shipped bundle rides FROM THE GLB FACTORY FEED at build time.

The repo carries NO prebuilt GLB bytes (the owner's verdict: every model —
HERO.glb and all rooms/chara — is DYNAMICALLY built and CACHED by the PoC
factory, never stored in this git) and NO committed 2.zip seed. The curated
corpus SHAPE lives in scripts/sh1_glb_manifest.txt (the names); the BYTES
come from the feed; the bundle zip is BUILT at CI time from the staged
bundle dir (scripts/w70_zip_update.py --create).

THE FEED (the W116 toolchain-cache law): the PoC's CI builds the whole
corpus (493 room GLBs + 38 chara GLBs) from the rip inputs, keyed by a
tool fingerprint, and publishes it as the release glbc-<fp> carrying the
asset sh1-glbs-full-<fp>.zip. This script ALWAYS resolves the NEWEST
glbc- release carrying the asset (falling back to any release carrying
it only when no glbc- release does). Hygiene keeps the newest 2.

W120 hard-fail law: there is NO committed fallback anymore — a missing
feed, a failed download, or a manifest name missing from the corpus are
HARD ERRORS (exit 1, loud), never a silent ship-from-repo.

Usage (CI + local dev, one command, stdlib only — runs on the Linux gate
job AND the Windows build job):
  python3 scripts/w120_fetch_glbs.py            # stage the manifest corpus
  python3 scripts/w120_fetch_glbs.py --tag-only # print the feed tag only

Env:
  POC_PAT / GITHUB_TOKEN  optional accelerator for the release listing
                          (the PoC repo is PUBLIC — an anonymous read of
                          the releases + the browser_download_url works)
  POC_REPO                default sh-clock/PoC
  POC_GLBS_TAG            optional release pin (default: newest glbc-)
  GLB_DIR                 default bundle/wallpapers/sh1-wallpaper/sh1
"""
import json
import os
import shutil
import sys
import tempfile
import urllib.request
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
MANIFEST = os.path.join(HERE, "sh1_glb_manifest.txt")
POC_REPO = os.environ.get("POC_REPO", "sh-clock/PoC")
POC_GLBS_TAG = os.environ.get("POC_GLBS_TAG", "")
GLB_DIR = os.environ.get("GLB_DIR",
                         os.path.join(ROOT, "bundle", "wallpapers",
                                      "sh1-wallpaper", "sh1"))
TAG_ONLY = "--tag-only" in sys.argv[1:]

API = "https://api.github.com"


def die(msg):
    sys.stderr.write("W120_FETCH_GLBS: FATAL - %s\n" % msg)
    sys.exit(1)


def api_get(path):
    """One GitHub API GET (Authorization only when a token is present)."""
    req = urllib.request.Request(API + path)
    req.add_header("Accept", "application/vnd.github+json")
    req.add_header("X-GitHub-Api-Version", "2022-11-28")
    req.add_header("User-Agent", "sh1-twin-ci")
    token = os.environ.get("POC_PAT") or os.environ.get("GITHUB_TOKEN") or ""
    if token:
        req.add_header("Authorization", "Bearer " + token)
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return json.loads(r.read().decode("utf-8"))
    except Exception as e:  # noqa: BLE001 - loud, single failure point
        die("GitHub API unreachable (%s): %s — the factory feed is REQUIRED "
            "(no committed GLBs exist to fall back to). Re-run the job."
            % (path, e))


# --- the manifest (the curated corpus shape) --------------------------------
if not os.path.isfile(MANIFEST):
    die("manifest %s missing — the corpus shape (the curated GLB name list) "
        "must be committed; without it nothing can be staged (there are NO "
        "committed GLB bytes to fall back to — the W120 law)." % MANIFEST)
with open(MANIFEST, encoding="utf-8") as f:
    names = sorted({l.strip() for l in f if l.strip() and not l.startswith("#")})
if not names:
    die("manifest %s carries no names" % MANIFEST)

# --- resolve the release (W116 law: the NEWEST glbc- first) ----------------
if POC_GLBS_TAG:
    rels = [api_get("/repos/%s/releases/tags/%s" % (POC_REPO, POC_GLBS_TAG))]
    if not rels or "tag_name" not in rels[0]:
        die("pinned release %s not found in %s" % (POC_GLBS_TAG, POC_REPO))
else:
    rels = api_get("/repos/%s/releases?per_page=100" % POC_REPO)
    if not isinstance(rels, list) or not rels:
        die("no releases readable in %s — the factory feed is REQUIRED" % POC_REPO)

cache = [r for r in rels if str(r.get("tag_name", "")).startswith("glbc-")]
other = [r for r in rels if not str(r.get("tag_name", "")).startswith("glbc-")]
pick = None
for group in (cache, other):
    for r in group:
        a = next((x for x in r.get("assets", [])
                  if str(x.get("name", "")).startswith("sh1-glbs-full-")), None)
        if a:
            pick = (r, a)
            break
    if pick:
        break
if not pick:
    die("no release in the last 100 of %s carries a sh1-glbs-full-*.zip "
        "asset — the factory feed is REQUIRED (no committed GLBs exist to "
        "fall back to, the W120 law). Publish/verify the PoC glbc- release."
        % POC_REPO)
rel, asset = pick
tag, dl = rel["tag_name"], asset.get("browser_download_url") or asset["url"]
print("factory feed: release %s carries %s (%d bytes)" %
      (tag, asset["name"], asset.get("size", 0)))

if TAG_ONLY:
    print(tag)
    sys.exit(0)

# --- download (anonymous browser_download_url -> signed S3; NO auth header
# re-sent on the redirect — it breaks the S3 signature) --------------------
tmp = tempfile.mkdtemp(prefix="w120_feed_")
zpath = os.path.join(tmp, asset["name"])
try:
    req = urllib.request.Request(dl)
    req.add_header("User-Agent", "sh1-twin-ci")
    try:
        with urllib.request.urlopen(req, timeout=1800) as r, open(zpath, "wb") as out:
            shutil.copyfileobj(r, out)
    except Exception as e:  # noqa: BLE001
        die("asset download failed (%s @ %s): %s — the factory feed is "
            "REQUIRED (no committed GLBs exist to fall back to)."
            % (asset["name"], tag, e))
    if not os.path.isfile(zpath) or os.path.getsize(zpath) == 0:
        die("asset %s @ %s downloaded EMPTY" % (asset["name"], tag))

    ex = os.path.join(tmp, "extract")
    os.makedirs(ex, exist_ok=True)
    with zipfile.ZipFile(zpath) as z:
        z.extractall(ex)

    # every .glb in the extract, at any depth, basename-collapsed
    src = {}
    for dirpath, _dirs, files in os.walk(ex):
        for fn in files:
            if fn.lower().endswith(".glb"):
                src.setdefault(fn, os.path.join(dirpath, fn))

    os.makedirs(GLB_DIR, exist_ok=True)
    staged = 0
    missing = []
    for n in names:
        if n in src:
            shutil.copyfile(src[n], os.path.join(GLB_DIR, n))
            staged += 1
        else:
            missing.append(n)
    if missing:
        die("%d manifest GLB(s) missing from the factory corpus %s: %s — "
            "the corpus and the curated shape have drifted; reconcile "
            "scripts/sh1_glb_manifest.txt with the factory manifest "
            "deliberately." % (len(missing), tag, ", ".join(missing[:8])))

    # the corpus shape stays curated: prune non-manifest .glb (exact sync)
    pruned = 0
    for fn in os.listdir(GLB_DIR):
        if fn.lower().endswith(".glb") and fn not in set(names):
            os.remove(os.path.join(GLB_DIR, fn))
            pruned += 1
    print("W120_FETCH_GLBS: %s -> %d GLBs staged into %s (manifest-exact; "
          "%d pruned); fingerprint %s" % (asset["name"], staged, GLB_DIR,
                                           pruned, tag))
    # the release-artifact provenance hook: the app ZIP's name carries the
    # corpus fingerprint (W120's version/manifest wiring for this twin —
    # the release channel is tag-driven, so the fingerprint rides the
    # artifact name instead of a version bump)
    genv = os.environ.get("GITHUB_ENV")
    if genv:
        with open(genv, "a") as f:
            f.write("GLBC_FP=%s\n" % (tag[len("glbc-"):] if
                                       tag.startswith("glbc-") else tag))
finally:
    shutil.rmtree(tmp, ignore_errors=True)
