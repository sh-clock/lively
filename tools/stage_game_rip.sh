#!/usr/bin/env bash
# stage_game_rip.sh — W114-R1: stage the FULL game rip from the CDN.
#
# THE USER LAW: "You need to make the github worker build the glbs into the
# zip with the latest tools from the original files rather than just
# inputting them in yourself!" — the CI GLB factory (poc.yml :: glb-factory)
# needs the ORIGINAL disc files staged locally before the converters run;
# this script is that stager.
#
# The disc layout it stages is ENGINE LAW, not a convention:
#   * g_FilePaths (src/main/file_info.c:25-43) — \1ST\ \ANIM\ \BG\ \CHARA\
#     \ITEM\ \MISC\ \SND\ \TEST\ \TIM\ \VIN\ \XA\; the rip carries all but
#     MISC/TEST (dev files, not in the published rip) + the SLUS_007.07
#     boot image (the file table is "Generated from SLUS-00707 (NTAC 1.1)",
#     include/main/file_table.USA.inc:1).
#   * The CDN dir listing (?dir=%2Fsh1%2F<DIR>) is an HTML index; every file
#     row is fetched with the single-file pattern
#     ?path=%2Fsh1%2F<DIR>%2F<NAME>&download=1.
#
# Usage:
#   stage_game_rip.sh DEST [DIR ...]
#     DEST          the rip root to build (1ST/ BG/ ... created inside)
#     DIR ...       the disc dirs to stage (default: ALL of
#                   1ST ANIM BG CHARA ITEM SND TIM VIN XA)
#                   pass --no-slus anywhere to skip the SLUS_007.07 boot file
#
# Environment:
#   SH1_CDN_BASE   CDN base (default https://cdn.storage-index.workers.dev)
#   SH1_CDN_PAR    parallel fetchers (default 16)
#   SH1_CDN_ROOT   CDN sub-root (default sh1)
#
# Fetch law: parallel curl (xargs -P16), retry x3 per file, EVERY manifest
# entry re-verified size>0 on disk after the run; any failure aborts LOUDLY
# with the full missing list (the owner's word: no files are missing on the
# CDN — a miss is a real incident, never a silent skip).
set -euo pipefail

usage() { echo "usage: stage_game_rip.sh DEST [DIR ...] (--no-slus to skip the boot file)" >&2; }
[ $# -ge 1 ] || { usage; exit 2; }
DEST="$1"; shift
DIRS=()
NO_SLUS=0
for a in "$@"; do
  if [ "$a" = "--no-slus" ]; then NO_SLUS=1; else DIRS+=("$a"); fi
done
[ ${#DIRS[@]} -gt 0 ] || DIRS=(1ST ANIM BG CHARA ITEM SND TIM VIN XA)

CDN="${SH1_CDN_BASE:-https://cdn.storage-index.workers.dev}"
ROOT="${SH1_CDN_ROOT:-sh1}"
PAR="${SH1_CDN_PAR:-16}"

log()  { echo "stage_game_rip: $*"; }
die()  { echo "stage_game_rip: FATAL: $*" >&2; exit 1; }

command -v curl >/dev/null    || die "curl not found"
command -v python3 >/dev/null || die "python3 not found (the CDN listing parser)"

mkdir -p "$DEST"
MANIFEST="$(mktemp -t sh1_stage.XXXXXX.tsv)"
trap 'rm -f "$MANIFEST"' EXIT

urlenc() {  # urlenc STRING -> percent-encoded path segment list
  printf '%s' "$1" | python3 -c 'import sys,urllib.parse; print(urllib.parse.quote(sys.stdin.read(), safe=""))'
}

# ---- 1. the fetch manifest (dir <TAB> encoded-path <TAB> filename) -------
# Listing rows look like:
#   [   ] 17-Oct-2026 00:07  16.5K    <a href="/?path=%2Fsh1%2FBG%2FAPU0000.IPD&download=0">APU0000.IPD</a>
# Size suffixes run B/K/M/G — the plain-B rows (small files) are exactly the
# ones a naive [KMGT] regex drops, quietly "losing" files; this parser is
# suffix-complete on purpose.
for d in "${DIRS[@]}"; do
  enc_dir="$(urlenc "$ROOT/$d")"
  listing="$(mktemp -t sh1_listing.XXXXXX.html)"
  if ! curl -fsSL --max-time 120 "$CDN/?dir=$enc_dir" -o "$listing"; then
    die "cannot fetch the CDN listing for $d/"
  fi
  python3 - "$d" "$listing" >> "$MANIFEST" <<'PY' || die "$d/ listing parse failed"
import re, sys
d, path = sys.argv[1], sys.argv[2]
html = open(path, encoding="utf-8", errors="replace").read()
rows = re.findall(
    r'\[   \] \S+ +\S+ +([\d.]+)([KMGTB]?)\s*<a href="/\?path=([^"]+)">([^<]+)</a>',
    html)
if not rows:
    sys.stderr.write(f"stage_game_rip: FATAL: the {d}/ listing parsed to "
                     f"ZERO file rows — CDN listing format changed?\n")
    sys.exit(1)
MULT = {"": 1, "B": 1, "K": 1024, "M": 1024 ** 2, "G": 1024 ** 3,
        "T": 1024 ** 4}
for _size, _u, enc, name in rows:
    # W128-A2: the listing size + its ROUNDING TOLERANCE ride the
    # manifest — the download integrity check (the CDN sends NO
    # Content-Length, so curl exits 0 on a connection-cut TRUNCATED
    # body; the old [ -s ] only proved non-empty).  The listing shows
    # 3 significant digits — the place value of the LAST digit is the
    # rounding ulp (16.7M -> ±0.05 MiB = ±52 KB; 2.3K -> ±51 B — a
    # flat percent band would reject genuine small files at 2%+).
    # A gross truncation (a lost tail) fails HERE with a retry; any
    # subtler tail loss the factory's byte-precise gates catch (the
    # W128-A1 voice PAYLOAD GATE names the sfxId + xaFile).
    _bytes = int(round(float(_size) * MULT.get(_u, 1)))
    _frac = len(_size.split(".")[1]) if "." in _size else 0
    # W128-A3: the ulp is the LAST SHOWN DIGIT'S PLACE VALUE, scaled by
    # the suffix unit — "9M" (no fractional digits) rounds 9.04 MiB to
    # the INTEGER MiB, so the band is ±0.5 MiB, NOT ±0.5 B (the W128-A2
    # form forgot the MULT on the integer-displayed rows and rejected
    # 6 genuine files — 30_04056's 9M vs the real 9474816 B is 37632 B
    # past a ±512 B band).  "16.7M" -> ±0.05 MiB; "2.3K" -> ±51 B;
    # "2304" -> ±0.5 B.
    _ulp = (10.0 ** -_frac) * MULT.get(_u, 1)
    _tol = int(_ulp / 2) + 512
    sys.stdout.write(f"{d}\t{enc}\t{name}\t{_bytes}\t{_tol}\n")
PY
  rm -f "$listing"
done
TOTAL=$(wc -l < "$MANIFEST")
log "manifest: $TOTAL file(s) across ${DIRS[*]}"

# ---- 2. parallel fetch: xargs -P$PAR, retry x3 per file, the size
# verified against the listing (W128-A2: the CDN sends NO Content-Length —
# a connection-cut body leaves a TRUNCATED file with curl exit 0; the
# 16.7 MB XA rips lost their tail sectors exactly this way, killing the
# end-of-file voice streams in the factory: 21 of 606 rows data-only,
# caught by the W128-A1 payload gate) ----
fetch_one() {
  local d="$1" enc="$2" name="$3" want="$4" tol="$5" out attempt got
  out="$DEST/$d/$name"
  mkdir -p "$DEST/$d"
  for attempt in 1 2 3 4 5; do
    if curl -fsSL --max-time 600 -o "$out.tmp" "$CDN/?path=$enc&download=1"; then
      got=$(stat -c%s "$out.tmp" 2>/dev/null || wc -c < "$out.tmp")
      # W128-A2: the integrity band — the listing's ulp-derived tolerance
      # (the last-digit rounding, +512 B safety) — a TRUNCATED body fails
      # here (16.7M minus a lost tail is 100s of KB out of band) and the
      # retry re-fetches.  want<=0 (the listing parse failed) falls back
      # to the old non-empty check.
      if [ -s "$out.tmp" ] && { [ "${want:-0}" -le 0 ] ||
           [ "$got" -ge $((want - tol - 512)) ] &&
           [ "$got" -le $((want + tol + 512)) ]; }; then
        mv -f "$out.tmp" "$out"
        return 0
      fi
      echo "SHORT $d/$name (attempt $attempt: $got B vs the listing's "
           "$want B ±$tol — a truncated body; the CDN sends no "
           "Content-Length)" >&2
    else
      echo "FAIL  $d/$name (attempt $attempt)" >&2
    fi
    rm -f "$out.tmp"
    [ "$attempt" -lt 5 ] && sleep $((attempt * 2))
  done
  echo "MISSING $d/$name" >&2
  return 1
}
export -f fetch_one
export CDN DEST
xargs -P "$PAR" -n 5 bash -c 'fetch_one "$@"' _ < "$MANIFEST" \
  >/dev/null 2> "$MANIFEST.err" || true

# W128-A3: THE SERIAL RECOVERY SWEEP — the first parallel pass (P16) can
# flake on the big XA bodies (the CDN sends no Content-Length, so a
# connection cut = a SHORT body the integrity band refuses; the first
# post-W128-A2 main runs lost 6 of 2002 files this way — the runners'
# connections, not the CDN: every one of the 6 re-downloads FULL from a
# fresh connection).  Up to two SERIAL (P2) sweeps over ONLY the still-
# short files, longer curl timeouts + deeper backoff — a fresh connection
# heals the flake; the abort only fires when the serial sweep's retries
# also fail (a genuine CDN incident).
for sweep in 1 2; do
  SHORT=()
  while IFS=$'\t' read -r d enc name want tol; do
    out="$DEST/$d/$name"
    if [ ! -s "$out" ]; then continue; fi
    got=$(stat -c%s "$out" 2>/dev/null || wc -c < "$out")
    if [ "${want:-0}" -gt 0 ] && { [ "$got" -lt $((want - tol - 512)) ] ||
         [ "$got" -gt $((want + tol + 512)) ]; }; then
      SHORT+=("$d\t$enc\t$name\t$want\t$tol")
    fi
  done < "$MANIFEST"
  [ "${#SHORT[@]}" -eq 0 ] && break
  log "recovery sweep $sweep: ${#SHORT[@]} short/truncated file(s) — serial re-fetch"
  printf '%s\n' "${SHORT[@]}" > "$MANIFEST.rs"
  xargs -P 2 -n 5 bash -c 'fetch_one "$@"' _ < "$MANIFEST.rs" \
    >/dev/null 2>> "$MANIFEST.err" || true
  sleep $((sweep * 5))
done
rm -f "$MANIFEST.rs"

# ---- 3. verify EVERY manifest entry landed with size>0 -------------------
MISSING=()
while IFS=$'\t' read -r d enc name want tol; do
  [ -s "$DEST/$d/$name" ] || MISSING+=("$d/$name")
done < "$MANIFEST"
[ -s "$MANIFEST.err" ] && grep -E '^(MISSING|EMPTY|SHORT|FAIL)' "$MANIFEST.err" >&2 || true

# the boot image (the file table's own source; the converters never read it,
# the census does) — a soft attempt: its absence downgrades the census note.
# NOTE the file-path law: the worker's ?path= wants the LEADING %2F (the
# dir listings' own hrefs carry it: /?path=%2Fsh1%2F...); without it the
# fetch 400s.
BOOT=""
if [ "$NO_SLUS" -eq 0 ]; then
  if curl -fsSL --max-time 120 -o "$DEST/SLUS_007.07" \
       "$CDN/?path=%2F$(urlenc "$ROOT")%2FSLUS_007.07&download=1" 2>/dev/null \
       && [ -s "$DEST/SLUS_007.07" ]; then
    BOOT="SLUS_007.07"
  else
    log "NOTE: SLUS_007.07 not staged (no converter consumes it; the rip census will report it absent)"
  fi
fi

if [ "${#MISSING[@]}" -gt 0 ]; then
  {
    echo "stage_game_rip: FATAL: ${#MISSING[@]} of $TOTAL file(s) FAILED to stage (3 attempts each):"
    printf '  %s\n' "${MISSING[@]}"
    echo "The disc law is the decomp file table (file_table.USA.inc, 2074"
    echo "rows, \"Generated from SLUS-00707\"; g_FilePaths file_info.c:25-43)"
    echo "— the CDN carries every non-zero-size row; a miss here is a CDN"
    echo "incident, never a silent skip."
  } >&2
  exit 1
fi

# ---- 4. the staging census (the converter's own census is the law) -------
for d in "${DIRS[@]}"; do
  log "staged $DEST/$d: $(ls -1 "$DEST/$d" 2>/dev/null | wc -l) file(s)"
done
log "OK: $TOTAL file(s) staged into $DEST${BOOT:+ (+ $BOOT)} — the rip is ready for the converters"
