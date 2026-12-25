#!/usr/bin/env python3
"""tools/sh1_factory_feed.py — THE FACTORY FEED (W120-E1b, the owner's law).

THE LAW: every model this twin ships is DYNAMICALLY built and CACHED through
the glb factory system in sh-clock/PoC's CI — never a committed prebuilt
blob. The PoC builds the full corpus (493 room + 38 chara GLBs, the W118
ILM-stem naming law) keyed by a toolchain fingerprint and publishes it as a
release asset `sh1-glbs-full-<fp>.zip` on the `glbc-<fp>` cache release (the
twins' contract naming; the PoC keeps the newest 2 glbc- releases). This
tool pulls the NEWEST such corpus at build time, verifies it, FULL-SYNC
stages this wallpaper's own subset, and builds the shipped 2.zip from the
staged source dir (the E-7 rule: the zip mirrors the bundle dir).

This twin's git tree carries NO prebuilt GLB or zip bytes (W120-E1b purged
the 71 committed GLBs + the 53.6 MB 2.zip seed — the 249 MB repack exceeds
GitHub's 100 MB blob limit, the GH001 class). THE FEED IS THE ONLY SOURCE:
a missing/broken feed is a LOUD HARD ERROR, never a graceful fallback.

The pipeline (every step fails the build loudly on drift):
  1. FETCH    — the newest glbc- release of sh-clock/PoC carrying the
                sh1-glbs-full-*.zip asset (anonymous public read; the
                POC_PAT env var is an OPTIONAL rate-limit accelerator,
                never required). Older non-glbc- releases carrying the
                asset are the last-resort selection (pre-W116 vintage).
  2. VERIFY   — the zip's CRC integrity (testzip over every entry) + the
                corpus composition law: glbs_all/ == 493 room GLBs and
                glbs_chara/ == 38 chara GLBs (the factory's own counts).
  3. STAGE    — a FULL SYNC of this wallpaper's subset into
                bundle/wallpapers/sh1-wallpaper/sh1/:
                  rooms  = the committed camdat.json models[] (61, the
                           single source of truth — ERFFFE included)
                  chara  = the 10-name W118 ILM-stem law (AR/BAR/BLISA/
                           COC/HERO/LISA/MAR/SIBYL/SRL/TAR — the 38-GLB
                           corpus's fold hosts and speakers)
                Staging is MANIFEST-DRIVEN, not overwrite-only (the W119
                MAR.glb blocker): every wanted name is copied in, and any
                *.glb in the dir that is NOT wanted is REMOVED — retired
                made-up names (DummyDoctor/EndingCybil/EndingDahlia/
                EndingKaufmann/Incubator) can never linger.
  4. ZIP      — bundle/wallpapers/2.zip is (re)BUILT from the staged source
                dir (sh1-wallpaper/<rel> entries, deflate, fixed 1980
                timestamps) + the E-7 read-back check: every source file
                in the zip byte-identical, no zip-only entries. --no-zip
                skips this (the gate job boots the SOURCE DIR, not the zip).
  5. GIT LAWS — re-proved every run at all THREE git layers (the W130
                structural fix, the 2.zip/HERO >100MB class): no tracked
                *.glb/*.zip anywhere in the tree (the owner's no-prebuilt
                law), no blob over GitHub's 100 MB limit in HEAD, in the
                INDEX (any staged blob, ANY name — the `git add -f` class),
                or among UNTRACKED non-ignored files in the working tree —
                so a >100 MB single file is caught LOUDLY at the feed (the
                local one-command fetch runs before any push) instead of
                as the cryptic remote GH001 push rejection. The >100 MB
                artifacts themselves (the factory HERO, the built 2.zip)
                are LAW-BLESSED on the FEED/release-asset path — "the
                129 MB factory HERO and the ~300 MB shipped zip ride the
                feed/release asset, never a git blob" (SH1_PORT.md, the
                W120-E1b law) — and are reported by name every run.

Usage (the one-command fetch, local dev and CI alike):
  POC_PAT=<token> python3 tools/sh1_factory_feed.py          # full sync + zip
  POC_PAT=<token> python3 tools/sh1_factory_feed.py --no-zip # gate-job stage

Exit 0 PASS / 1 LOUD FAIL. Pure stdlib (urllib, zipfile) — runs on the
ubuntu (python3) and windows (python) runners alike.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WPDIR = os.path.join(REPO, "bundle", "wallpapers", "sh1-wallpaper")
BUNDLE = os.path.join(WPDIR, "sh1")
ZIP_PATH = os.path.join(REPO, "bundle", "wallpapers", "2.zip")
CAMDAT = os.path.join(BUNDLE, "camdat.json")
POC_REPO = "sh-clock/PoC"
API = "https://api.github.com"

# the staged-set law (the W119 refresh vintage, kept exact):
# the 61 rooms come from the committed camdat.json models[]; the chara set
# is the W118 ILM-stem law's hosts + the W155 voice-freshness speakers
# (DARIA/KAU/ICU join the 10: the fresh W110-payload corpus's speaker
# set — DARIA the 39-row, KAU the 63-row, ICU the 22-row voices[] blocks
# the missing-dialogue root needed). The corpus's own chara set is 38
# ILM-stem GLBs; this wallpaper ships the 13 its cutscenes + voicelines
# need (the W155 record: 617 rows register from the flat bundle staging).
CHARA_STAGED = ["AR.glb", "BAR.glb", "BLISA.glb", "COC.glb", "DARIA.glb",
                "HERO.glb", "ICU.glb", "KAU.glb", "LISA.glb", "MAR.glb",
                "SIBYL.glb", "SRL.glb", "TAR.glb"]
ROOMS_EXPECTED = 61

# the factory corpus law (PoC's own CI asserts these exact counts):
CORPUS_ROOMS_EXPECTED = 493
CORPUS_CHARA_EXPECTED = 38

BLOB_LIMIT = 100 * 1024 * 1024   # GitHub's hard per-blob limit (GH001)


def die(msg):
    print("=" * 67)
    print("FACTORY FEED FAILED — no prebuilt GLB/zip bytes exist in git,")
    print("the glb-factory corpus feed is the ONLY source of the models:")
    print(msg)
    print("=" * 67)
    sys.exit(1)


def gh(url, accept, token, out=None):
    """One GitHub API call (or asset download). Returns (status, bytes/obj)."""
    req = urllib.request.Request(url)
    req.add_header("Accept", accept)
    req.add_header("X-GitHub-Api-Version", "2022-11-28")
    req.add_header("User-Agent", "sh1-twin-ci")
    if token:
        req.add_header("Authorization", "Bearer " + token)
    try:
        with urllib.request.urlopen(req, timeout=120) as r:
            if out:
                with open(out, "wb") as f:
                    shutil.copyfileobj(r, f)
                return r.status, None
            return r.status, json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        body = e.read().decode("utf-8", "replace")
        die(f"GitHub API {e.code} on {url}: {body[:400]}")
    except urllib.error.URLError as e:
        die(f"network error on {url}: {e.reason}")


def git_laws_gate():
    # ---- 5. GIT LAWS: no prebuilt bytes, no >100MB blob ----
    # THE W130 STRUCTURAL FIX (the 2.zip/HERO >100MB class — the
    # W119-recorded "final resolution" completed): the law's own
    # words (SH1_PORT.md, the W120-E1b CI law): "the 129 MB factory
    # HERO and the ~300 MB shipped zip ride the feed/release asset,
    # NEVER A GIT BLOB."  The staged HERO.glb (156.5 MB at the W128
    # corpus) and the feed-built 2.zip (~450 MB) are LAW-BLESSED
    # single files >100 MB on the FEED/RELEASE-ASSET path (a split
    # into <=100 MB volumes is IMPOSSIBLE while HERO rides whole:
    # HERO deflates to 104.2 MB, over GitHub's limit even as a lone
    # zip member — measured); the GIT path is what must never carry
    # a >100 MB single file, and the old gate only checked HEAD
    # (committed blobs) — the push-time GH001 rejection kills the
    # branch BEFORE CI ever runs, so a HEAD-only check can never
    # prevent the class.  The gate now proves the git path at all
    # three of its layers, so a >100 MB single file is caught LOUDLY
    # at the next feed run (the local one-command fetch runs BEFORE
    # any push) instead of as the cryptic remote GH001 push failure:
    #   (a) the INDEX — any staged blob >100 MB, ANY name (the
    #       `git add -f`/GUI-auto-stage class: `git add -f HERO.dat`);
    #   (b) the WORKING TREE — any UNTRACKED, NON-IGNORED file
    #       >100 MB (one `git add` away from the rejection);
    #   (c) HEAD — committed blobs >100 MB (the W120-E1b check).
    if os.path.isdir(os.path.join(REPO, ".git")):
        out = subprocess.run(["git", "ls-files"], cwd=REPO,
                             capture_output=True, text=True)
        tracked = [f for f in out.stdout.splitlines()
                   if f.lower().endswith((".glb", ".zip"))]
        if tracked:
            die(f"the tree still tracks prebuilt GLB/zip bytes "
                f"(the W120-E1b law): {tracked[:10]}")
        # (c) HEAD FIRST (the W120-E1b check, the most severe class:
        # the blob is already committed — the W130 gate runs the three
        # layers in increasing-push-proximity order): committed blobs,
        # then the index, then the non-ignored tree.
        out = subprocess.run(["git", "ls-tree", "-r", "-l", "HEAD"],
                             cwd=REPO, capture_output=True, text=True)
        big = []
        for line in out.stdout.splitlines():
            parts = line.split(None, 3)
            if len(parts) == 4 and parts[1] == "blob":
                # <mode> <type> <sha> <size>\t<path> — ls-tree pads the
                # size with spaces and separates the path with a TAB.
                size = parts[3].split("\t", 1)[0].strip()
                if size.isdigit() and int(size) > BLOB_LIMIT:
                    big.append((parts[3].split("\t", 1)[1], int(size)))
        if big:
            die(f"HEAD carries blobs over GitHub's 100 MB limit "
                f"(GH001): {big}")
        # (a) the INDEX: every staged blob's size, ANY file name — a
        # staged 156 MB HERO under ANY name is caught BEFORE the
        # commit exists, before the push can be GH001-rejected.
        out = subprocess.run(["git", "ls-files", "-s"], cwd=REPO,
                             capture_output=True, text=True)
        staged_big = []
        shas = {}
        for line in out.stdout.splitlines():
            # <mode> <sha> <stage>\t<path> — str.split(None, ...) treats
            # the TAB as whitespace too, so the line parses to 4 parts:
            # mode / sha / stage / path. The SHA is parts[1].
            parts = line.split(None, 3)
            if len(parts) == 4 and len(parts[1]) == 40:
                shas.setdefault(parts[1], []).append(parts[3])
        for sha, paths in shas.items():
            sz = subprocess.run(["git", "cat-file", "-s", sha],
                                cwd=REPO, capture_output=True,
                                text=True)
            if sz.returncode == 0 and sz.stdout.strip().isdigit() \
                    and int(sz.stdout.strip()) > BLOB_LIMIT:
                staged_big += [(p, int(sz.stdout.strip()))
                               for p in paths]
        if staged_big:
            die(f"the INDEX carries staged blobs over GitHub's 100 MB "
                f"limit (GH001 — one commit away from the push "
                f"rejection; unstage them — the >100 MB artifacts "
                f"ride the feed/release asset, NEVER a git blob, the "
                f"W120-E1b law): {staged_big[:10]}")
        # (b) the WORKING TREE: untracked, NON-IGNORED files >100 MB
        # (git ls-files --others --exclude-standard skips the ignored
        # staged GLBs + the built zips — exactly the blessed ones).
        out = subprocess.run(
            ["git", "ls-files", "--others", "--exclude-standard"],
            cwd=REPO, capture_output=True, text=True)
        untracked_big = []
        for f in out.stdout.splitlines():
            try:
                if os.path.getsize(os.path.join(REPO, f)) > BLOB_LIMIT:
                    untracked_big.append(f)
            except OSError:
                pass
        if untracked_big:
            die(f"the working tree carries UNTRACKED (non-ignored) files "
                f"over GitHub's 100 MB limit (GH001 — one `git add` "
                f"away from the push rejection; move them out or add "
                f"ignore rules — they must ride the feed/release asset, "
                f"never a git blob, the W120-E1b law): "
                f"{untracked_big[:10]}")
        # the artifact-path law report (the invariant, printed every
        # run): the >100 MB single files on the FEED path are named
        # + the law cited; the git path is proven clean at all three
        # layers — HEAD, the index, and the non-ignored tree.
        artifacts = []
        for f in ("HERO.glb",):
            p = os.path.join(BUNDLE, f)
            if os.path.isfile(p) and os.path.getsize(p) > BLOB_LIMIT:
                artifacts.append(f"{f} "
                                f"{os.path.getsize(p) / (1024 * 1024):.1f} MB")
        if os.path.isfile(ZIP_PATH) and \
                os.path.getsize(ZIP_PATH) > BLOB_LIMIT:
            artifacts.append(
                f"2.zip {os.path.getsize(ZIP_PATH) / (1024 * 1024):.1f} MB")
        if artifacts:
            print("artifact path: " + ", ".join(artifacts) +
                  " — single files over the 100 MB limit ride the "
                  "FEED/release asset, NEVER a git blob (the W120-E1b "
                  "law; the W130 gate keeps the git path clean at "
                  "HEAD + index + tree)")
        print("git laws re-proved: 0 tracked GLB/zip bytes, "
              "0 blobs over the 100 MB limit (HEAD + the index + the "
              "non-ignored working tree — the W130 structural fix)")
    else:
        print("git laws: no .git here (a tarball checkout?) — skipped")


def main():
    no_zip = "--no-zip" in sys.argv
    token = os.environ.get("POC_PAT", "").strip() or None
    if token:
        print("factory feed: using POC_PAT (the optional rate-limit accelerator)")
    else:
        print("factory feed: no POC_PAT — reading the PUBLIC sh-clock/PoC "
              "releases anonymously")

    # ---- 1. FETCH: the newest glbc- release carrying the corpus asset ----
    _, rels = gh(f"{API}/repos/{POC_REPO}/releases?per_page=100",
                 "application/vnd.github+json", token)
    if not isinstance(rels, list) or not rels:
        die(f"no releases readable on {POC_REPO} (got {type(rels).__name__})")
    pat = re.compile(r"^sh1-glbs-full-.*\.zip$")
    def carrying(r):
        return next((a for a in r.get("assets", [])
                     if pat.match(a.get("name", ""))), None)
    # newest first, glbc- (the toolchain cache) preferred over the older
    # per-version releases that also attached the corpus asset.
    order = sorted(rels, key=lambda r: r.get("published_at") or "", reverse=True)
    asset = rel = None
    for want_cache in (True, False):
        for r in order:
            if r.get("tag_name", "").startswith("glbc-") != want_cache:
                continue
            a = carrying(r)
            if a:
                asset, rel = a, r
                break
        if asset:
            break
    if not asset:
        die(f"no release on {POC_REPO} carries a sh1-glbs-full-*.zip asset — "
            "check the glbc- toolchain-cache releases (the PoC CI's "
            "cache-hit path publishes them; the twins' contract naming).")
    print(f"factory feed: release {rel['tag_name']} carries {asset['name']} "
          f"({asset['size'] / (1024 * 1024):.1f} MB)")

    tmp = tempfile.mkdtemp(prefix="sh1_factory_feed_")
    zip_path = os.path.join(tmp, asset["name"])
    try:
        gh(asset["url"], "application/octet-stream", token, out=zip_path)
        if not os.path.isfile(zip_path) or os.path.getsize(zip_path) == 0:
            die("the asset download produced no bytes")

        # ---- 2. VERIFY: CRC integrity + the corpus composition law ----
        try:
            with zipfile.ZipFile(zip_path) as z:
                bad = z.testzip()
                if bad is not None:
                    die(f"corpus zip CRC failure at entry {bad!r}")
                names = z.namelist()
        except zipfile.BadZipFile as e:
            die(f"the downloaded corpus is not a zip: {e}")
        rooms = sorted(n for n in names
                       if n.startswith("glbs_all/") and n.endswith(".glb"))
        chara = sorted(n for n in names
                       if n.startswith("glbs_chara/") and n.endswith(".glb"))
        if len(rooms) != CORPUS_ROOMS_EXPECTED:
            die(f"corpus law violated: glbs_all/ carries {len(rooms)} room "
                f"GLBs, the factory's own law is {CORPUS_ROOMS_EXPECTED}")
        if len(chara) != CORPUS_CHARA_EXPECTED:
            die(f"corpus law violated: glbs_chara/ carries {len(chara)} chara "
                f"GLBs, the W118 ILM-stem naming law is "
                f"{CORPUS_CHARA_EXPECTED}")
        print(f"corpus verified: {len(rooms)} room + {len(chara)} chara GLBs "
              f"(CRC-clean, the W118 naming law)")

        # ---- 3. STAGE: the full sync (manifest-driven, not overwrite) ----
        if not os.path.isfile(CAMDAT):
            die(f"{os.path.relpath(CAMDAT, REPO)} missing — the room "
                "manifest source (the committed camdat.json) is required")
        with open(CAMDAT) as f:
            cam_rooms = {m["file"] for m in json.load(f)["models"]}
        if len(cam_rooms) != ROOMS_EXPECTED:
            die(f"camdat.json models[] carries {len(cam_rooms)} rooms, the "
                f"staged-set law is {ROOMS_EXPECTED} — bump the law WITH a "
                "review (the picker, the layout audit and this manifest "
                "move together)")
        wanted = cam_rooms | set(CHARA_STAGED)

        with zipfile.ZipFile(zip_path) as z:
            index = {}
            for n in rooms + chara:
                base = n.rsplit("/", 1)[-1]
                if base in index:
                    die(f"corpus carries two {base!r} entries — refuse an "
                        "ambiguous stage")
                index[base] = n
            missing = sorted(wanted - set(index))
            if missing:
                die(f"the corpus lacks staged-set GLBs: {missing} — the "
                    "factory corpus moved; update the staged-set law")
            staged_mb = 0.0
            for name in sorted(wanted):
                with z.open(index[name]) as src, \
                        open(os.path.join(BUNDLE, name), "wb") as dst:
                    shutil.copyfileobj(src, dst)
                staged_mb += os.path.getsize(
                    os.path.join(BUNDLE, name)) / (1024 * 1024)

        # the full sync's REMOVE half: any *.glb in the dir that is not
        # wanted goes — retired made-up names (the W118 fold law) and any
        # other relic. (The W119 blocker: the old overwrite-only feed could
        # never stage MAR.glb NOR drop a retired name.)
        removed = []
        for f in sorted(os.listdir(BUNDLE)):
            if f.endswith(".glb") and f not in wanted:
                os.remove(os.path.join(BUNDLE, f))
                removed.append(f)
        if removed:
            print(f"full sync: removed {len(removed)} retired/unwanted GLBs: "
                  f"{', '.join(removed)}")

        have = sorted(f for f in os.listdir(BUNDLE) if f.endswith(".glb"))
        if have != sorted(wanted):
            die(f"post-stage verify failed: {len(have)} GLBs staged, "
                f"{len(wanted)} wanted — diff "
                f"{sorted(set(have) ^ wanted)}")
        for f in have:
            if os.path.getsize(os.path.join(BUNDLE, f)) == 0:
                die(f"staged {f} is empty (a truncated extract?)")
        print(f"full sync: {len(have)} GLBs staged "
              f"({ROOMS_EXPECTED} rooms + {len(CHARA_STAGED)} chara), "
              f"{staged_mb:.1f} MB from {rel['tag_name']}")

        # ---- 4. ZIP: (re)build 2.zip from the staged source dir (E-7) ----
        if not no_zip:
            entries = []
            for dirpath, dirnames, filenames in os.walk(WPDIR):
                dirnames.sort()
                for fn in sorted(filenames):
                    full = os.path.join(dirpath, fn)
                    rel = os.path.relpath(full, WPDIR).replace(os.sep, "/")
                    ni = zipfile.ZipInfo("sh1-wallpaper/" + rel,
                                         date_time=(1980, 1, 1, 0, 0, 0))
                    ni.compress_type = zipfile.ZIP_DEFLATED
                    with open(full, "rb") as f:
                        entries.append((ni, f.read()))
            with zipfile.ZipFile(ZIP_PATH, "w", zipfile.ZIP_DEFLATED) as z:
                for ni, data in entries:
                    z.writestr(ni, data)
            # the E-7 read-back: every source file in the zip byte-identical
            # + no zip-only entries under sh1-wallpaper/.
            with zipfile.ZipFile(ZIP_PATH) as z:
                znames = set(z.namelist())
                drift = 0
                for ni, data in entries:
                    if ni.filename not in znames or z.read(ni.filename) != data:
                        print(f"DRIFT: {ni.filename}")
                        drift += 1
                for n in znames:
                    if n.startswith("sh1-wallpaper/") and \
                       n not in {ni.filename for ni, _ in entries}:
                        print(f"DRIFT: zip-only entry {n}")
                        drift += 1
            if drift:
                die(f"the freshly built 2.zip failed its E-7 read-back "
                    f"({drift} drift)")
            print(f"2.zip rebuilt: {len(entries)} entries, "
                  f"{os.path.getsize(ZIP_PATH) / (1024 * 1024):.1f} MB "
                  "(E-7: the zip mirrors the staged source dir)")

        # ---- 5. GIT LAWS: no prebuilt bytes, no >100MB blob ----
        git_laws_gate()

        print("FACTORY FEED PASS")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
