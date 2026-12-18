#!/usr/bin/env python3
"""w70_zip_update.py — the surgical bundle-repack tool (the W70 corpus refresh).

PROVENANCE (W72-a5): the primary's W70 session repacked bundle/wallpapers/2.zip
with a session-local tool cited in the PoC WORKLOG W70 §2 as
"scripts/w70_zip_update.py: 64 entries preserved, 60 GLBs grown, all other
bytes identical" — the tool was never committed (no scripts/ dir existed; the
citation was not reproducible from the repo — found by the W72 secondary
audit). This is the verified reconstruction of that exact behavior: W72-a5
rebuilt the committed 2.zip byte-identically from the parent-commit zip + the
60 loose GLBs with this pass-through method (cloned ZipInfo metadata, default
deflate level, entry order preserved), proving the repack was deterministic.

Behavior: every *.glb entry in the source zip is replaced by the same-named
file from the loose dir; every other entry is passed through with its exact
bytes and full metadata (name order, date_time, compress_type, external_attr,
create_system). The output is a new zip at OUT (default: alongside the source,
"<name>.new.zip"); --in-place overwrites the source after a byte-exact
round-trip check. Nothing else changes — surgical by construction and by
verification (compare old vs new entry-by-entry: only the .glb payloads may
differ).

usage:
  python scripts/w70_zip_update.py SRC.zip LOOSE_GLB_DIR [-o OUT.zip]
  python scripts/w70_zip_update.py SRC.zip LOOSE_GLB_DIR --in-place
  python scripts/w70_zip_update.py SRC.zip LOOSE_GLB_DIR --check
      (--check: no writes — verify the zip's .glb entries already equal the
       loose dir's files byte-for-byte; exit 1 on any drift)
  python scripts/w70_zip_update.py OUT.zip LOOSE_DIR --sync-root DIR --create
      (--create, W120: no committed 2.zip seed exists anymore — the shipped
       zip is BUILT at CI time. Builds OUT.zip fresh from the sync-root dir
       (every file under DIR as sh1-wallpaper/<rel>, the E-7 rule, deflate,
       1980 timestamps) and OVERWRITES it; hard error when DIR is not the
       sh1-wallpaper source dir. Follow with --check to prove E-7.)
  python scripts/w70_zip_update.py SRC.zip LOOSE_DIR --sync-root DIR [-o OUT.zip]
  python scripts/w70_zip_update.py SRC.zip LOOSE_DIR --sync-root DIR --check
      (--sync-root DIR: DIR is the sh1-wallpaper source dir itself — every
       file under it syncs into the zip as sh1-wallpaper/<rel> (the E-7 rule:
       zip == the source bundle dir, not just the GLBs); with --check: no
       writes — verify every source file is in the zip byte-identical AND no
       zip-only entries exist under sh1-wallpaper/; exit 1 on any drift)
"""
import argparse
import os
import sys
import zipfile

def build(src_zip, loose_dir):
    entries = []
    replaced = 0
    with zipfile.ZipFile(src_zip) as z:
        for info in z.infolist():
            if info.filename.endswith(".glb"):
                loose = os.path.join(loose_dir, os.path.basename(info.filename))
                if not os.path.isfile(loose):
                    sys.exit(f"error: {info.filename} has no loose counterpart "
                             f"at {loose}")
                with open(loose, "rb") as f:
                    data = f.read()
                replaced += 1
            else:
                data = z.read(info.filename)
            ni = zipfile.ZipInfo(info.filename, date_time=info.date_time)
            ni.compress_type = info.compress_type
            ni.external_attr = info.external_attr
            ni.create_system = info.create_system
            entries.append((ni, data))
    return entries, replaced

def write_zip(entries, out_path):
    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as zn:
        for ni, data in entries:
            zn.writestr(ni, data)

def collect_src(root):
    """Map every file under the sh1-wallpaper source dir to its zip entry
    name (the E-7 rule: the zip mirrors the source bundle dir)."""
    if not os.path.isdir(root):
        sys.exit(f"error: --sync-root {root} is not a directory")
    if os.path.basename(root) != "sh1-wallpaper":
        sys.exit(f"error: --sync-root must BE the sh1-wallpaper source dir "
                 f"(basename {os.path.basename(root)!r} != 'sh1-wallpaper'; "
                 f"entry names are hardcoded as sh1-wallpaper/<rel> — pointing "
                 f"at the parent silently doubles the tree)")
    src = {}
    for dirpath, dirnames, files in os.walk(root):
        for dn in dirnames:
            if os.path.islink(os.path.join(dirpath, dn)):
                sys.exit(f"error: symlinked dir {os.path.join(dirpath, dn)} "
                         f"would be silently skipped by the walk")
        for fn in files:
            full = os.path.join(dirpath, fn)
            rel = os.path.relpath(full, root).replace(os.sep, "/")
            src["sh1-wallpaper/" + rel] = full
    if not src:
        sys.exit(f"error: no files found under {root} — refusing a no-op sync")
    return src

def main():
    ap = argparse.ArgumentParser(add_help=True, description=__doc__.splitlines()[0])
    ap.add_argument("src_zip")
    ap.add_argument("loose_dir")
    ap.add_argument("-o", "--out")
    ap.add_argument("--in-place", action="store_true")
    ap.add_argument("--check", action="store_true",
                    help="no writes: verify the .glb entries already match the "
                         "loose dir byte-for-byte")
    ap.add_argument("--sync-root", metavar="DIR",
                    help="sync EVERY file under DIR into the zip under the "
                         "sh1-wallpaper/ prefix (the E-7 rule: zip == the "
                         "source bundle dir, not just the GLBs)")
    ap.add_argument("--create", action="store_true",
                    help="W120: BUILD the zip fresh from the sync-root when "
                         "no committed seed exists (overwrites OUT.zip)")
    args = ap.parse_args()

    if args.create:
        # W120 (the dynamic-builds law): the 2.zip seed is no longer
        # committed — the shipped bundle zip is BUILT from the source dir
        # at CI time. Refuses a sync-root that is not the sh1-wallpaper
        # dir itself (the entry names are hardcoded sh1-wallpaper/<rel>;
        # pointing at the parent silently doubles the tree).
        if not args.sync_root:
            sys.exit("error: --create needs --sync-root DIR (the "
                     "sh1-wallpaper source dir)")
        root = os.path.abspath(args.sync_root)
        src = collect_src(root)
        out = args.out or args.src_zip
        entries = []
        for name, full in sorted(src.items()):
            ni = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
            ni.compress_type = zipfile.ZIP_DEFLATED
            with open(full, "rb") as f:
                entries.append((ni, f.read()))
        write_zip(entries, out)
        print(f"{len(entries)} entries created from {root} -> {out}")
        return

    if args.check and args.sync_root:
        # E-7 check (no writes) — the same rule --sync-root syncs: every
        # source-bundle file present in the zip + byte-identical, and no
        # zip-only entries under sh1-wallpaper/ (zip == the source dir).
        # Must run BEFORE the sync branch: --check never writes.
        root = os.path.abspath(args.sync_root)
        src = collect_src(root)
        bad = 0
        with zipfile.ZipFile(args.src_zip) as z:
            all_names = z.namelist()
            names = set(all_names)
            for name in sorted(names):
                if all_names.count(name) > 1:
                    print(f"DRIFT: {name} appears {all_names.count(name)}x in zip")
                    bad += 1
            for name, full in sorted(src.items()):
                if name not in names:
                    print(f"DRIFT: {name} missing from zip")
                    bad += 1
                    continue
                with z.open(name) as zf, open(full, "rb") as lf:
                    if zf.read() != lf.read():
                        print(f"DRIFT: {name} != {full}")
                        bad += 1
            for name in sorted(names):
                if name.startswith("sh1-wallpaper/") and name not in src:
                    print(f"DRIFT: {name} in zip but not under {root}")
                    bad += 1
        print(f"{len(src)} source files checked, {bad} drift")
        sys.exit(1 if bad else 0)

    if args.sync_root:
        root = os.path.abspath(args.sync_root)
        src = collect_src(root)
        with zipfile.ZipFile(args.src_zip) as z:
            infos = {i.filename: i for i in z.infolist()}
            if len(infos) != len(z.infolist()):
                from collections import Counter
                dups = [n for n, c in Counter(i.filename for i in z.infolist()).items()
                        if c > 1]
                sys.exit(f"error: duplicate entry names in {args.src_zip}: {dups} "
                         f"— the sync would silently drop data")
            entries = []
            replaced = added = 0
            for name, info in infos.items():
                if name in src:
                    with open(src[name], "rb") as f:
                        data = f.read()
                    replaced += 1
                else:
                    data = z.read(name)
                ni = zipfile.ZipInfo(name, date_time=info.date_time)
                ni.compress_type = info.compress_type
                ni.external_attr = info.external_attr
                ni.create_system = info.create_system
                entries.append((ni, data))
            for name, full in sorted(src.items()):
                if name not in infos:
                    ni = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
                    ni.compress_type = zipfile.ZIP_DEFLATED
                    with open(full, "rb") as f:
                        entries.append((ni, f.read()))
                    added += 1
        out = args.out or args.src_zip + ".new"
        write_zip(entries, out)
        print(f"{len(entries)} entries written ({replaced} synced, {added} added, "
              f"{len(entries) - replaced - added} passed through) -> {out}")
        if args.in_place:
            with zipfile.ZipFile(out) as znew, zipfile.ZipFile(args.src_zip) as zold:
                for info in zold.infolist():
                    if info.filename not in src and \
                       znew.read(info.filename) != zold.read(info.filename):
                        sys.exit(f"error: {info.filename} changed — aborting in-place "
                                 f"update (left {out} for inspection)")
            os.replace(out, args.src_zip)
            print(f"in-place: {args.src_zip} updated")
        return

    if args.check:
        bad = 0
        with zipfile.ZipFile(args.src_zip) as z:
            names = [i.filename for i in z.infolist() if i.filename.endswith(".glb")]
            for name in names:
                loose = os.path.join(args.loose_dir, os.path.basename(name))
                with z.open(name) as zf, open(loose, "rb") as lf:
                    if zf.read() != lf.read():
                        print(f"DRIFT: {name} != {loose}")
                        bad += 1
        print(f"{len(names)} glb entries checked, {bad} drift")
        sys.exit(1 if bad or not names else 0)

    entries, replaced = build(args.src_zip, args.loose_dir)
    out = args.out or args.src_zip + ".new"
    write_zip(entries, out)
    print(f"{len(entries)} entries written ({replaced} glb replaced, "
          f"{len(entries) - replaced} passed through) -> {out}")
    if args.in_place:
        # byte-exact verification before replacing the source: re-read the
        # fresh zip and confirm the non-GLB entries kept their bytes
        with zipfile.ZipFile(out) as znew, zipfile.ZipFile(args.src_zip) as zold:
            old_non_glb = [i for i in zold.infolist() if not i.filename.endswith(".glb")]
            for info in old_non_glb:
                if znew.read(info.filename) != zold.read(info.filename):
                    sys.exit(f"error: {info.filename} changed — aborting in-place "
                             f"update (left {out} for inspection)")
        os.replace(out, args.src_zip)
        print(f"in-place: {args.src_zip} updated")

if __name__ == "__main__":
    main()
