#!/usr/bin/env python3
"""camera_roads.py — the game's OWN fixed cameras, ported from the decomp.

W68 (this file) SUPERSEDES the W67 parser (scripts/w67_parse_drcams.py):
that session read 24-byte VC_ROAD_DATA structs at DR_GLB.PLM:0x3CC and got
garbage zones. THE ROOT CAUSE: the camera paths are NOT in the PLM at all.
The decomp states it verbatim —

    include/bodyprog/view/structs.h:46-48:
      "@note In SH2, the `.cam` files contain this struct, while in SH1
       this is part of `s_MapOverlayHdr`."

and s_MapOverlayHdr is a COMPILED-IN overlay header (one per map section,
`g_MapOverlayHdr` in src/maps/mapN_sXX/header.c), whose `.cameraPaths`
field is `#include "camera_paths.h"` (e.g. map5_s00/header.c:149). The
per-map decompiled camera-path tables are therefore the ground truth —
verbatim C data, no binary offsets to guess. This tool parses those files
directly (43 tables, src/maps/*/camera_paths.{h,inc}).

WHAT A "FIXED CAMERA" ACTUALLY IS (the port target): the game never stores
absolute camera positions. It stores ZONES (VC_ROAD_DATA: lim_sw = the
switch zone, lim_rd = the camera's road area, heights, lens flare, and for
the true fixed views fix_ang_x/fix_ang_y) and computes the camera live from
Harry's position via vcMakeIdealCamPos* (vc_main.c). The SCENIC/CUTSCENE
cameras are separate: the DMS cutscene data (ANIM/*.DMS — camera entries
with per-keyframe position_target + look_at_target + projection distance,
docs/file_formats/dms.ksy) driven by Dms_CameraTargetsGet + vcUserCamTarget
(mapN_sXX_2.c cutscene drivers). This tool ports BOTH.

All math below is a line-by-line port of the settled (converged) camera
from src/bodyprog/view/vc_main.c (the state a screenshot shows once the
camera has stopped moving), with the source line cited at each step.
Everything runs in the DECOMP world frame (Y-DOWN, meters, yaw 0=+Z,
90=+X); the CLI accepts and emits GLB/PoC coordinates via the exact axis
map the GLB exporter uses ((x,-y,-z), ipd2gltf.py SCALE section).

Usage:
  # the game camera for a reference shot (GLB coords; --face = where Harry
  # looks, GLB x z; defaults: --decomp, --overlay auto-picked by area tag)
  python3 -I tools/camera_roads.py --area DR --harry 49.2 0 50.0 \
      --face 53.2 52.8
  # -> prints the PoC --cam px,py,pz,tx,ty,tz,53.13 spec (GLB space, ONE
  #    comma-separated argv word — the copy-paste-safe engine form; the
  #    engine --cam also accepts the quoted space form since W70-a5)

  # zone census of one overlay (which cameras exist where)
  python3 -I tools/camera_roads.py --overlay MAP5_S00 --zone-scan

  # the SCENIC (cutscene) cameras from a DMS file
  python3 -I tools/camera_roads.py --dms OPEN.DMS [--frame 120]

The PS1-exact FOV: the engine sets SetGeomScreen(SCREEN_GEOM_DIST) every
tick (vc_main.c:314) with SCREEN_GEOM_DIST = g_GameWork.gsScreenHeight on
NTSC (data.h:43-50) — and at normal-play runtime gsScreenHeight =
FRAMEBUFFER_HEIGHT_PROGRESSIVE = 224 (Screen_Init(SCREEN_WIDTH, false),
draw.c:35; 448 interlaced for the map/item screens; the 240 in data.h:11-12
is SCREEN_HEIGHT, the PAL geom constant — never the NTSC runtime value).
The raster is 320x224 (GsDISPENV.screen.h = FRAMEBUFFER_HEIGHT_PROGRESSIVE,
draw.c:42-43; the display sits at SCREEN_DISPENV_Y_BASE = 8 inside the
240-line NTSC field), so on NTSC the projection distance always EQUALS the
raster height and the vertical FOV = 2*atan(112/224) = 2*atan(0.5) =
53.130102...° in every mode — the game's own half-fov math is
ratan2(gsScreenHeight/2, geom_screen_dist) (vc_main.c:1823) = atan(112/224).
The PoC fovDeg is a three.js-style VERTICAL fov (fog_poc mat4_perspective,
sh1_math.c:210) on the same 320x224 raster (sh1_main.c:2172 — the default
w=320/h=224), so the game-exact spec is fovDeg 53.1301.
"""
import argparse
import math
import os
import re
import struct
import sys

# ---------------------------------------------------------------------------
# 1. THE DECOMP CAMERA-PATH TABLE PARSER (s_MapOverlayHdr.cameraPaths)
# ---------------------------------------------------------------------------

# VC_ROAD_FLAGS (enums.h:16-28) — only the ones the settled port consults
VC_RD_END_DATA_F = 1 << 0
VC_RD_USE_NO_ENEMY_F = 1 << 5
VC_RD_USE_NEAR_ENEMY_F = 1 << 6

RD_TYPE_PRIO = {  # vcRetRoadUsePriority (vc_main.c:1048-1063)
    "VC_RD_TYPE_EVENT": 2, "VC_RD_TYPE_EFFECT": 1, "VC_RD_TYPE_ROAD": 0,
}

AREA_DEFAULT_CAM_DIST = {  # vcMakeIdealCamPosUseVC_ROAD_DATA (vc_main.c:2135-2146)
    "VC_AREA_TINY": 1.8, "VC_AREA_SMALL": 2.0,
}
AREA_USE_DIST = {  # vcMakeFarWatchTgtPos (vc_main.c:1706-1717); TINY 2.8,
    #                 SMALL 5.5, default 10.0. The SELF_VIEW watch
    #                 (vc_main.c:1404-1407) uses these.
    "VC_AREA_TINY": 2.8, "VC_AREA_SMALL": 5.5,
}
AREA_WATCH_CIR = {  # vcMakeNormalWatchTgtPos (vc_main.c:1448-1463)
    "VC_AREA_TINY": (1.0, 3.0), "VC_AREA_SMALL": (1.0, 3.0),
}
AREA_BLEND = {  # vcMakeIdealCamPosUseVC_ROAD_DATA (vc_main.c:2185-2199:
    #  TINY (0.7,2.0); any size < VC_AREA_WIDE (0.7,3.0); else (2.0,5.0).
    #  Enum order TINY=0 SMALL=1 WIDE=2 OUTDOOR=3, enums.h:90-96 — only
    #  TINY/SMALL/WIDE occur in the 43 camera_paths tables.)
    "VC_AREA_TINY": (0.7, 2.0), "VC_AREA_SMALL": (0.7, 3.0),
    # >= VC_AREA_WIDE (default): (2.0, 5.0); default_cam_dist 2.5 likewise
}

ANGLE_DELTA_RANGE = 12.0  # #define ANGLE_DELTA_RANGE Q12_ANGLE(12.0f), vc_main.c:2100
MIN_IN_ROAD_DIST = 1.0    # vc_main.c:13 (SH1: hardcoded Q12(1.0))
HALF_W = 20.0             # vcPreSetDataInVC_WORK -> vcSetNearRoadAryByCharaPos
                         # (vc_main.c:833)

# W89b (audit F-B): the moving-camera preview BRANCH grid. The game's
# settled road camera is a two-branch (x2) system: the base angle is
# eye_yaw+180 with eye_yaw = Harry's heading ALONG the road (either of
# the two long-axis directions — both are equally valid game states),
# and the angle then LOCKS to base +/- ANGLE_DELTA_RANGE depending on
# which side the camera entered from (vc_main.c:2117-2133, verbatim:
#     delta_angle = Math_AngleNormalize(w_p->cam_chara2ideal_ang_y - base_angle);
#     if (abs(w_p->chara_ang_spd_y) > Q12_ANGLE(20.0f))
#     { ... CLAMP ... }
#     else if (delta_angle >= Q12_ANGLE(0.0f))
#     {
#         delta_angle = ANGLE_DELTA_RANGE;
#     }
#     else
#     {
#         delta_angle = -ANGLE_DELTA_RANGE;
#     }
# — both lock sides are stable settled states). The label is the
# walking direction along the road's LONG AXIS (decomp yaw 0 = +Z /
# 90 = +X, vwAngleToVector vw_calc.c:851-859) + the lock side; the
# minus sign is U+2212 MINUS SIGN, matching the emitted schema.
BRANCH_FACING_YAW = {"+x": 90.0, "\u2212x": 270.0,
                     "+z": 0.0, "\u2212z": 180.0}


def zone_long_axis(e):
    """The ROAD's LONG AXIS ('x' or 'z') of a zone record — the axis the
    player walks (derive_zone_camera's facing policy): the bigger of the
    lim_rd rect's extents, falling back to the lim_sw extents for a POINT
    rd (W77 audit D4 — the fixed-position Harry-tracking cameras have no
    road axis; the switch area's layout is the meaningful facing). X wins
    extent ties (the historical `rx >= rz` default)."""
    rx = e["rd"][1] - e["rd"][0]
    rz = e["rd"][3] - e["rd"][2]
    if rx == 0.0 and rz == 0.0:
        rx = e["sw"][1] - e["sw"][0]
        rz = e["sw"][3] - e["sw"][2]
    return "x" if rx >= rz else "z"


def zone_camera_branch_facings(e):
    """W89b (audit F-B): the ordered branch grid of a MOVING-camera
    (zoneCameras) record — (facing, side) tuples in the EMISSION ORDER:
    index 0 the CURRENT DEFAULT (the positive long axis, lock side +1 —
    the pre-W89b single preview, so every player default and --fixcam 0
    boot the same camera as before), then (facing-minus, +1),
    (facing-plus, -1), (facing-minus, -1). FIX_ANG records have no
    branch grid (the facing IS the fix angle and there is no lock side)
    — an empty list."""
    if e["cam_mv_type"] == "VC_MV_FIX_ANG":
        return []
    ax = zone_long_axis(e)
    minus = "\u2212" + ax
    plus = "+" + ax
    return [(plus, +1), (minus, +1), (plus, -1), (minus, -1)]


def _f(tok):
    """C float literal in the Q4()/Q8_ANGLE() initializer -> python float."""
    return float(tok.rstrip("f"))


def _q4(tok):
    """Q4(x) = TO_FIXED(x, Q4_SHIFT) = (s32)(x*16) (fixed_point.h:263-264,
    :30-31) — the table stores the Q4 GRID, a 1/16 m lattice; the raw C
    literal is pre-quantization. W73: the old parser kept the raw literal
    (e.g. Q4(-4.3f) -> -4.3) while the game runs -4.25 — up to 5 cm off on
    4280 hy fields and 10046 sw/rd coordinates. Truncation toward zero
    matches the (s32) cast for negatives too (Q4(-0.8f) -> -0.75)."""
    return int(_f(tok) * 16.0) / 16.0


# Version gating used by the tables (include/decomp/version.h:26-44, 47-53):
# the camera_paths files carry #if variants per game release; the decomp's
# canonical build target is VER_USA (Makefile:29, "Retail NTSC (1.1)",
# SLUS-00707), so that is this tool's default too.
_VERSION_DATES = {  # version.h:47-53 (build dates)
    "PROTO_981216": 981216, "PROTO_990107": 990107,
    "JAP0": 990126, "USA": 990210, "JAP1": 990602,
    "EUR": 990607, "JAP2": 990616,
}
_VERSION_REGION = {  # version.h:55-80 (which VERSION_* each release defines)
    "JAP0": ("NTSC", "NTSCJ"), "USA": ("NTSC",),
    "JAP1": ("NTSC", "NTSCJ"), "JAP2": ("NTSC", "NTSCJ"), "EUR": ("PAL",),
}


def _preprocess(text, version="USA"):
    """Resolve the tables' #if/#else/#endif release conditionals for one build.

    The 43 tables contain version-gated data (e.g. map0_s00/camera_paths.inc
    :685-689 `#if VERSION_REGION_IS(PAL)` field variants, :2016-2143 PAL-only
    vs NTSC-only whole entries; map3_s00/camera_paths.h:601-627 a
    `!VERSION_EQUAL_OR_NEWER(JAP1)` entry).  A plain-text parse without this
    pass would mix both branches of every conditional -- a table that matches
    no shipped build (and for field variants it would keep the FIRST branch,
    i.e. the PAL values).  See include/decomp/version.h:26-44 for the macro
    semantics.  An unknown #if form keeps all of its lines (fail-open,
    exactly the plain-text behavior this parser had before).
    """
    date = _VERSION_DATES[version]
    regions = _VERSION_REGION[version]

    def eval_cond(cond):
        cond = cond.strip()
        neg = cond.startswith("!")
        if neg:
            cond = cond[1:].strip()
        val = None
        for macro, fn in (
            (r"VERSION_REGION_IS\((\w+)\)$", lambda r: r in regions),
            (r"VERSION_IS\((\w+)\)$", lambda r: r == version),
            (r"VERSION_EQUAL_OR_NEWER\((\w+)\)$", lambda r: date >= _VERSION_DATES[r]),
            (r"VERSION_EQUAL_OR_OLDER\((\w+)\)$", lambda r: date <= _VERSION_DATES[r]),
        ):
            m = re.match(macro, cond)
            if m:
                val = fn(m.group(1))
                break
        if val is None:
            return None  # unknown condition -> keep all branches (fail-open)
        return (not val) if neg else val

    out = []
    # each stack frame: [parent_active, branch_active, seen_true, passthrough]
    stack = []
    for line in text.splitlines():
        s = line.strip()
        m = re.match(r"#\s*if\s+(.*)$", s)
        if m:
            parent = all(f[0] or f[3] for f in stack)
            cond = eval_cond(m.group(1))
            if cond is None:  # unknown condition: emit every branch, as before
                stack.append([parent, True, True, True])
            else:
                take = parent and cond
                stack.append([parent, take, take, False])
            continue
        if re.match(r"#\s*else\s*$", s):
            if stack and not stack[-1][3]:
                f = stack[-1]
                f[1] = f[0] and not f[2]
                f[2] = f[2] or f[1]
            continue
        if re.match(r"#\s*endif\s*$", s):
            if stack:
                stack.pop()
            continue
        if all(f[0] or f[3] for f in stack) and all(f[1] or f[3] for f in stack):
            out.append(line)
    return "\n".join(out)


def parse_camera_paths(text, version="USA"):
    """Parse a decomp camera_paths.{h,inc} table (VC_ROAD_DATA array).

    The files are uniform designated-initializer C blocks; every field is
    either Q4(meters) or Q8_ANGLE(degrees) (see include/bodyprog/math/
    fixed_point.h:263/462), so the parsed floats ARE meters / degrees.
    Release conditionals (#if VERSION_...) are resolved for `version`
    (default \"USA\", the decomp's canonical build) -- see _preprocess.
    """
    entries = []
    text = _preprocess(text, version)
    for block in re.split(r"\n\s*\{", "\n" + text):
        def q4(name):
            m = re.search(r"\." + name + r"\s*=\s*Q4\(\s*([-\d.]+)f?\s*\)", block)
            return _q4(m.group(1)) if m else None

        def ang(name):
            m = re.search(r"\." + name + r"\s*=\s*Q8_ANGLE\(\s*([-\d.]+)f?\s*\)", block)
            if not m:
                return None
            # W73: the C macro Q8_ANGLE(deg) = Q8_CLAMPED(deg/360) =
            # CLAMP((s32)((deg/360)*256), 0, 255) (fixed_point.h:303-304,
            # :455-465) — the table value IS the Q0.8 grid, a 1.40625 deg
            # lattice. The raw literal (e.g. 330.0f) is pre-quantization;
            # the game runs 234 -> 329.0625 deg. Emit the quantized degrees
            # (the 4.0 m watch and the ideal x/z both scale with the angle,
            # so the old raw-literal port was up to 0.97 deg / ~7 cm off).
            deg = _f(m.group(1))
            q8 = min(255, max(0, int(deg / 360.0 * 256.0)))
            return q8 * 360.0 / 256.0

        def word(name):
            m = re.search(r"\." + name + r"\s*=\s*([A-Za-z_0-9]+)", block)
            return m.group(1) if m else None

        sw = re.search(r"\.lim_sw\s*=\s*\{(.*?)\}", block, re.S)
        rd = re.search(r"\.lim_rd\s*=\s*\{(.*?)\}", block, re.S)
        if not (sw and rd):
            continue
        def lim(m):
            def q4n(name):
                mm = re.search(r"\." + name + r"\s*=\s*Q4\(\s*([-\d.]+)f?\s*\)", m)
                return _q4(mm.group(1)) if mm else None
            v = (q4n("min_hx"), q4n("max_hx"), q4n("min_hz"), q4n("max_hz"))
            return v if None not in v else None
        swv, rdv = lim(sw.group(1)), lim(rd.group(1))
        if swv is None or rdv is None:
            continue  # not a camera-path record
        flags = re.findall(r"\.flags\s*=\s*([^;\n]+)", block)
        # W72 (a6-F1): [^;\n]+ swallows the C separator comma before
        # the newline — strip it so the field stays verbatim
        # ("VC_RD_WARP_IN_OUT_FS", not "VC_RD_WARP_IN_OUT_FS,")
        e = {
            "sw": swv, "rd": rdv,
            "flags": flags[0].strip().rstrip(",").strip() if flags else "",
            "end": "VC_RD_END_DATA_F" in (flags[0] if flags else ""),
            # absent field == zero-initialized bitfield: the C zero value of
            # VC_AREA_SIZE_TYPE is VC_AREA_TINY (enums.h:90-98: TINY=0, SMALL=1)
            "area": word("area_size_type") or "VC_AREA_TINY",
            "rd_type": word("rd_type") or "VC_RD_TYPE_ROAD",
            "mv_y_type": word("mv_y_type") or "VC_MV_CHASE",
            "cam_mv_type": word("cam_mv_type") or "VC_MV_CHASE",
            "lim_rd_max_hy": q4("lim_rd_max_hy"),
            "lim_rd_min_hy": q4("lim_rd_min_hy"),
            "ofs_watch_hy": q4("ofs_watch_hy"),
            "lens_flare": word("lens_flare") or "LensFlareType_Default",
            "fix_ang_x": ang("fix_ang_x"),
            "fix_ang_y": ang("fix_ang_y"),
        }
        if None in (e["lim_rd_max_hy"], e["lim_rd_min_hy"], e["ofs_watch_hy"],
                    e["fix_ang_x"], e["fix_ang_y"]):
            continue
        entries.append(e)
    return entries


# ---------------------------------------------------------------------------
# 2. THE SETTLED CAMERA — a line-by-line port of vc_main.c
# ---------------------------------------------------------------------------

def _norm360(a):
    return a % 360.0


def _rad(a):
    return a * math.pi / 180.0


def vc_get_xz_sum_dist(x, z, min_x, max_x, min_z, max_z, can_ret_minus):
    """vcGetXZSumDistFromLimArea (vc_main.c:2957-3037), verbatim.

    Returns the point-to-limit-area distance plus the directed out-vec
    components, as (dist, out_x, out_z).  The distance is NOT the plain
    x+z sum: per-branch (vc_main.c:3014-3029) the C keeps only the
    non-negative axis outside-distances -- x+z only when both axes are
    outside; if exactly one axis is outside, that axis's distance alone;
    if both axes are inside, the SHALLOWER (max, i.e. closer to 0) of the
    two negative inside-depths.  Then (vc_main.c:3031-3034) a non-merge
    road (!can_ret_minus, i.e. no VC_RD_MARGE_ROAD_F) clamps the negative
    inside-depth to 0.0; only merge-roads can report a negative distance."""
    def axis(p, lo, hi):
        if hi < p:
            return hi - p, -(hi - p)     # out-vec -, dist positive (vc_main.c:2966-2971)
        if p < lo:
            return lo - p, lo - p        # out-vec +, dist positive (vc_main.c:2972-2976)
        # inside (vc_main.c:2977-2988): out-vec 0; negative depth toward the
        # nearer edge, split at the area midpoint.  The C splits at
        # (hi + lo) >> 1 on q19_12 ints (s32); the table limits are Q4 values
        # shifted <<8 (fixed_point.h:335-336), so hi+lo is always a multiple
        # of 2*256 in Q12 units -- always EVEN -- hence >>1 (floor) == /2
        # exactly, regardless of sign of hi+lo.
        out = 0.0
        if p >= (hi + lo) / 2:
            return out, p - hi
        return out, lo - p
    ox, dx = axis(x, min_x, max_x)
    oz, dz = axis(z, min_z, max_z)
    # ret_dist: vc_main.c:3014-3029
    if dx >= 0.0:
        ret = dx
        if dz >= 0.0:
            ret += dz
    else:
        ret = dz
        if ret < 0.0 and ret < dx:
            ret = dx
    # vc_main.c:3031-3034: a non-merge road never reports a negative dist
    if not can_ret_minus and ret < 0.0:
        ret = 0.0
    return (ret, ox, oz)


def vc_adjust_xz_in_lim_area(x, z, lim, inset=MIN_IN_ROAD_DIST):
    """vcAdjustXzInLimAreaUsingMIN_IN_ROAD_DIST (vc_main.c:2225-2252)."""
    min_x, max_x, min_z, max_z = lim
    min_x, max_x = min_x + inset, max_x - inset
    min_z, max_z = min_z + inset, max_z - inset
    if max_x < min_x:
        min_x = (min_x + max_x) / 2.0
        max_x = min_x
    if max_z < min_z:
        min_z = (min_z + max_z) / 2.0
        max_z = min_z
    return (min(max(x, min_x), max_x), min(max(z, min_z), max_z))


def select_road(entries, hx, hz, enemy_near=False):
    """The steady-state road selection: vcSetNearRoadAryByCharaPos
    (vc_main.c:965-1046; half_w=Q12(20), vc_main.c:833) +
    vcGetBestNewCurNearRoad (vc_main.c:1187-1308, the entry order
    EVENT -> ROAD -> EFFECT with <=-0 / < tie rules).  This is the
    FRESH-ENTRY pick: the old cur-road is outside the near array, so
    vcSetCurNearRoadInVC_WORK (vc_main.c:1091-1105) adopts the new pick
    directly.  Caveat: where two zones' switch windows overlap the game's
    cur-road hysteresis (vc_main.c:1107-1168, vcAdvantageDistOfOldCurRoad
    0.35/0.15 m, vc_main.c:1374-1385) can hold the PREVIOUS road even at
    rest; a history-free tool can only return the fresh pick). Returns
    the winning road dict."""
    diff_x, sum_x = hx - HALF_W, hx + HALF_W
    diff_z, sum_z = hz - HALF_W, hz + HALF_W
    near = []
    for e in entries:
        if e["end"]:
            break
        if enemy_near:
            skip = "VC_RD_USE_NO_ENEMY_F" in e["flags"]
        else:
            skip = "VC_RD_USE_NEAR_ENEMY_F" in e["flags"]
        if skip:
            continue
        swmin_x, swmax_x, swmin_z, swmax_z = e["sw"]
        rdmin_x, rdmax_x, rdmin_z, rdmax_z = e["rd"]
        in_sw = (sum_x >= swmin_x and swmax_x >= diff_x and
                 sum_z >= swmin_z and swmax_z >= diff_z)
        in_rd = (sum_x >= rdmin_x and rdmax_x >= diff_x and
                 sum_z >= rdmin_z and rdmax_z >= diff_z)
        if not (in_sw or in_rd):
            continue
        merge = "VC_RD_MARGE_ROAD_F" in e["flags"]
        dist, ox, oz = vc_get_xz_sum_dist(hx, hz, swmin_x, swmax_x,
                                          swmin_z, swmax_z, merge)
        near.append({"road": e, "dist": dist,
                     "prio": RD_TYPE_PRIO.get(e["rd_type"], 0)})
    if not near:
        return None, None
    # vcGetNearestNEAR_ROAD_DATA per rd_type (vc_main.c:1314-1373): the
    # NEAREST_SWITCH distance over the sw area (>= keeps the LAST tie —
    # the C uses `min_sum_dist >= dist`, so later entries win ties).
    best = None
    best_dist = float("inf")
    best_prio = 0
    for rd_type in ("VC_RD_TYPE_EVENT", "VC_RD_TYPE_ROAD", "VC_RD_TYPE_EFFECT"):
        cand = None
        cand_dist = float("inf")
        for n in near:
            if n["road"]["rd_type"] != rd_type:
                continue
            smin_x, smax_x, smin_z, smax_z = n["road"]["sw"]
            d, _, _ = vc_get_xz_sum_dist(hx, hz, smin_x, smax_x,
                                         smin_z, smax_z,
                                         "VC_RD_MARGE_ROAD_F" in n["road"]["flags"])
            if cand_dist >= d:
                cand, cand_dist = n, d
        if cand is None:
            continue
        # the interleaved renewal rules (vc_main.c:1221-1306), verbatim:
        if best_prio < cand["prio"]:
            take = cand_dist <= 0.0 or cand_dist < best_dist
        elif cand["prio"] >= best_prio:
            take = cand_dist < best_dist
        elif best_dist > 0.0 and cand_dist < best_dist:
            take = True
        else:
            take = False
        if take:
            best, best_dist, best_prio = cand, cand_dist, cand["prio"]
    return (best["road"] if best else None), best_dist


# W75 (audit F1): the character-in-screen aim bias. The game's camera
# orientation is base + ofs + bias (vcRenewalCamMatAng,
# vc_main.c:2592-2634); for CHASE/SETTLE the bias keeps the character
# inside the screen (vcAdjCamOfsAngByCharaInScreen, vc_main.c:2796-2844).
# The old port aimed straight at the watch target — the audit measured up
# to 25.1 deg yaw / 30 deg pitch of missing bias on 67/93 shipped chase
# cameras ("not facing the correct areas").
#
# The screen half-angles (vc_main.c:823-824):
#   wx = ratan2(gsScreenWidth=320, geom_screen_dist=224) >> 1
#   wy = ratan2(gsScreenHeight=224, geom_screen_dist=224) >> 1
# (ratan2 returns the Q3.12 angle; >> 1 halves it).
_SCR_HALF_WX = math.atan2(320.0, 224.0) / 2.0
_SCR_HALF_WY = math.atan2(224.0, 224.0) / 2.0
_MAX_BIAS_PITCH = math.radians(30.0)


def _norm_pi(a):
    while a > math.pi:
        a -= 2.0 * math.pi
    while a < -math.pi:
        a += 2.0 * math.pi
    return a


def _vec_angle(dx, dy, dz):
    """vwVectorToAngle (vw_calc.c:861-876): vx = atan2(-vy, hypot(vx,vz)),
    vy = atan2(vx, vz). Y-DOWN: a positive pitch aims UP."""
    return (math.atan2(-dy, math.hypot(dx, dz)), math.atan2(dx, dz))


def _chara_in_screen_bias(cam, watch, chara_xz, feet_y, top_y):
    """vcAdjCamOfsAngByCharaInScreen (vc_main.c:2796-2844), verbatim.

    Returns the final (pitch, yaw) of the camera aim in the world frame
    (for a yaw-only base the yaw differences are frame-invariant; the
    pitch is the world pitch — exact for CHASE, the documented
    approximation for SETTLE's tilted base)."""
    wp, wy = _vec_angle(watch[0] - cam[0], watch[1] - cam[1],
                        watch[2] - cam[2])
    bp, by = _vec_angle(chara_xz[0] - cam[0], feet_y - cam[1],
                        chara_xz[1] - cam[2])
    tp, ty = _vec_angle(chara_xz[0] - cam[0], top_y - cam[1],
                        chara_xz[1] - cam[2])
    ofs_y = _norm_pi(ty - wy)
    bottom_x = _norm_pi(bp - wp)
    top_x = _norm_pi(tp - wp)
    if ofs_y > _SCR_HALF_WX:
        adj_y = ofs_y - _SCR_HALF_WX
    elif -_SCR_HALF_WX > ofs_y:
        adj_y = _SCR_HALF_WX + ofs_y
    else:
        adj_y = 0.0
    var_a1 = 0.0 if bottom_x >= -_SCR_HALF_WY else bottom_x + _SCR_HALF_WY
    if _SCR_HALF_WY < top_x - var_a1:
        var_a1 = top_x - _SCR_HALF_WY
    adj_x = max(-_MAX_BIAS_PITCH, min(_MAX_BIAS_PITCH, var_a1))
    return wp + adj_x, wy + adj_y


def _oresen(ary, x, lo, hi):
    """vwOresenHokan (vw_calc.c:878-919): a piecewise-linear table over
    [lo, hi] with len(ary) points."""
    if x >= hi:
        return ary[-1]
    if x < lo:
        return ary[0]
    w = (hi - lo) / (len(ary) - 1)
    t = (x - lo) / w
    i = int(t)
    if i >= len(ary) - 1:
        return ary[-1]
    f = t - i
    return ary[i] * (1.0 - f) + ary[i + 1] * f


# vc_main.c:55-65 — the camera-exclusion radius table over the
# target-vs-character-facing angle (0..180 deg).
_EXCL_R_ARY = [4.0, 4.0, 3.7, 3.2, 2.7, 2.3, 1.9, 1.5, 1.3]

# vcNullNearRoad.rd (vc_main.c:26-27): Q4(3616.0f), Q4(480.0f) per axis —
# an INVERTED rect far outside every map (the collapse midpoint (2048,
# 2048) m). Unreachable for a selected MARGE road (it is itself in the
# near array) but ported verbatim for exactness.
_NULL_ROAD_RD = (3616.0, 480.0, 3616.0, 480.0)


def _marge_candidates(entries, road, hx, hz):
    """The MARGE-arbitration candidate list (vcCamTgtMvVecIsFlipedFrom-
    CharaFront vc_main.c:2393-2398 -> vcGetNearestNEAR_ROAD_DATA with
    chk_only_set_marge_f=true, vc_main.c:1335): the CURRENT road's own
    near array at HARRY's position (vcSetNearRoadAryByCharaPos semantics,
    the ±20 m widening, enemy_near=false at rest) filtered to the
    current road's rd_type and the VC_RD_MARGE_ROAD_F flag."""
    diff_x, sum_x = hx - HALF_W, hx + HALF_W
    diff_z, sum_z = hz - HALF_W, hz + HALF_W
    out = []
    for e in entries:
        if e.get("end"):
            break
        if e["rd_type"] != road["rd_type"] or \
                "VC_RD_MARGE_ROAD_F" not in e.get("flags", ""):
            continue
        if "VC_RD_USE_NEAR_ENEMY_F" in e.get("flags", ""):
            continue
        sw, rd = e["sw"], e["rd"]
        if not ((sum_x >= sw[0] and sw[1] >= diff_x and
                 sum_z >= sw[2] and sw[3] >= diff_z) or
                (sum_x >= rd[0] and rd[1] >= diff_x and
                 sum_z >= rd[2] and rd[3] >= diff_z)):
            continue
        out.append(e)
    return out


def _marge_clamp_road(cands, road, px, pz):
    """The MARGE clamp-road arbitration (vc_main.c:2399-2411): the nearest
    candidate's rd (distance from the ARBITRATION POINT — pre_tgt_pos, the
    pre-push would-be target, vc_main.c:2397 — over the RD bounds,
    can_ret_minus — merge roads report negative inside-depths — with the
    `min_sum_dist >= dist` LAST-tie, vc_main.c:1362); none -> the null
    road; best dist > 0 (the point outside every merge rd) -> the
    CURRENT road; dist <= 0 (contained) -> the found road."""
    best, best_d = None, float("inf")
    for e in cands:
        rd = e["rd"]
        d, _, _ = vc_get_xz_sum_dist(px, pz, rd[0], rd[1], rd[2], rd[3],
                                     True)
        if best_d >= d:
            best, best_d = e, d
    if best is None:
        return _NULL_ROAD_RD
    if best_d > 0.0:
        return road["rd"]
    return best["rd"]


def _adj_tgt_y(road, tgt_y, d_raw, top_y):
    """vcAdjTgtMvVecYByCurNearRoad (vc_main.c:2291-2352), verbatim.

    The settled camera y is the target y CLAMPED into the branch window
    selected by the road's mv_y_type (NOT cam_mv_type — vc_main.c:2314):
      FIX_ANG:   lo = hi = lerp(min_hy, max_hy, r)
      SETTLE:    lo = hi = lerp(max_hy, min_hy, r)   (the REVERSED lerp)
      SELF_VIEW: lo = min_hy, hi = max_hy
      CHASE/default: abs_ofs_y = max(0, (to_chara_dist - Q12(0.3)) >> 2)
                    lo = (top_y - abs_ofs_y) - 0.25
                    hi = (abs_ofs_y + top_y) - 0.25
    with r = clamp((7 - clamp(to_chara_dist, 1.2, 7)) * 706/4096, 0, 1)
    (706 = TO_FIXED(0.1724f, 12), the C's Math_MultiplyFloatPrecise
    constant; Q12(0.3f) = 1228, not 1229).

    W86-b (audit B3): the clamp is the C's CLAMP macro (arithmetic.h:47-48:
    x < min ? min : (x > max ? max : x)), NOT the python min/max pyramid.
    They differ on a table-inverted band (min_hy > max_hy — 4 CHASE/
    mv_y=SELF_VIEW zones: MAP0_S00/S01 + MAP2_S00/S03 zone 76, hy
    [+1.1875, -1.1875]): the C pins any x < min to MIN, the pyramid
    returns MAX — a 2.375 m divergence class. (None of the 4 ships in any
    current GLB; the fix is latent-exactness.)
    """
    dist = min(7.0, max(1.2, d_raw))
    r = min(1.0, max(0.0, (7.0 - dist) * (706.0 / 4096.0)))
    mn_hy, mx_hy = road["lim_rd_min_hy"], road["lim_rd_max_hy"]
    mvy = road.get("mv_y_type", "VC_MV_CHASE")
    if mvy == "VC_MV_FIX_ANG":
        lo = hi = mn_hy * (1.0 - r) + mx_hy * r
    elif mvy == "VC_MV_SETTLE":
        lo = hi = mx_hy * (1.0 - r) + mn_hy * r
    elif mvy == "VC_MV_SELF_VIEW":
        lo, hi = mn_hy, mx_hy
    else:   # VC_MV_CHASE / default (vc_main.c:2316-2326)
        abs_ofs_y = max(0.0, math.floor((d_raw * 4096.0 - 1228.0) / 4.0)
                        / 4096.0)
        lo = (top_y - abs_ofs_y) - 0.25
        hi = (abs_ofs_y + top_y) - 0.25
    # CLAMP(x, min, max) verbatim (vc_main.c:2355 + arithmetic.h:47-48)
    return lo if tgt_y < lo else (hi if tgt_y > hi else tgt_y)


def _lim_up_watch(road, cam_mv, cam, watch):
    """W128-E (the W126 pending re-emission): vcAdjustWatchYLimitHigh
    WhenFarView (vc_main.c:1817-1833, 0x800835E0) — the LIM_UP far-view
    watch-y clamp, gated by its call site (vc_main.c:348-352):

        if ((vcWork.cur_near_road.road_p->flags & VC_RD_LIM_UP_FAR_VIEW_F) &&
            (vcWork.cur_near_road.road_p->cam_mv_type == VC_MV_CHASE ||
             cur_cam_mv_type == VC_MV_SELF_VIEW))
        {
            vcAdjustWatchYLimitHighWhenFarView(&vcWork.watch_tgt_pos,
                                              &vcWork.cam_pos,
                                              vcWork.geom_screen_dist);
        }

    (cur_cam_mv_type == the road's own cam_mv_type at normal play — the
    extraViewMode config path, vc_main.c:447-465, is OFF by default — so
    the model gate is cam_mv in (VC_MV_CHASE, VC_MV_SELF_VIEW); a SETTLE
    road carrying the flag is NOT clamped, exactly the engine's gate.)

    ORDER (verbatim): the engine clamps watch_tgt_pos.vy AFTER
    vcAutoRenewalWatchTgtPosAndAngZ (the circle watch + the far blend) and
    BEFORE vcRenewalCamMatAng — vcMakeOfsCamTgtAng's base aim and
    vcAdjCamOfsAngByCharaInScreen's in-screen bias (vc_main.c:2611-2617)
    both derive from the CLAMPED watch — so the clamp runs here BEFORE
    the model's own bias re-expression. The law, decomp Y-DOWN frame (the
    Q12 domain as floats — the model's settled form):

        max_cam_ang_x = ratan2(cam_y + 5.0, 13.0) - ratan2(112.0, 224.0)
        dist          = vwRet3DLength(watch_x - cam_x, 0, watch_z - cam_z)
        cam_ang_x     = ratan2(cam_y - watch_y, dist)
        if (cam_ang_x > max_cam_ang_x)
            watch_y   = cam_y - dist * tan(max_cam_ang_x)   (ofs_y =
                          Q4(dist*sin(max)/cos(max)) — the engine's 1/16 m
                          Q4 lattice; the float model lands inside it)

    with gsScreenHeight/2 = 112 and sy = geom_screen_dist =
    SCREEN_GEOM_DIST = gsScreenHeight = 224 on the NTSC progressive
    320x224 raster (the module's own fov law, above; screen/data.h:46-49
    + draw.c:35) — the ~-14 deg camera-pitch ceiling for a 2.1 m camera.
    Reference measurement (the W126 record): THRF9FD zone 11's far watch
    settles at this formula's y = -0.994 vs the engine's -0.9978 (the Q4
    lattice), e.g. the vcam_convergence far-watch phase (vcam_convergence
    .py:311-333) already derives its expectation from the same law."""
    if "VC_RD_LIM_UP_FAR_VIEW_F" not in (road.get("flags") or ""):
        return watch
    if cam_mv not in ("VC_MV_CHASE", "VC_MV_SELF_VIEW"):
        return watch
    max_cam_ang_x = math.atan2(cam[1] + 5.0, 13.0) - math.atan2(112.0, 224.0)
    dist = math.hypot(watch[0] - cam[0], watch[2] - cam[2])
    cam_ang_x = math.atan2(cam[1] - watch[1], dist)
    if cam_ang_x > max_cam_ang_x:
        return (watch[0], cam[1] - dist * math.tan(max_cam_ang_x), watch[2])
    return watch


def settled_camera(entries, pos_glb, face_glb_xz=None, eye_yaw_dec=None,
                   enemy_near=False, head_h=1.75, side=+1):
    """The settled (converged) game camera for Harry at a spot.

    pos_glb: Harry feet position in GLB/PoC coords (x,y,z GLB).
    face_glb_xz: an (x,z) GLB point Harry looks at (derives the decomp
      eye yaw robustly — recommended), OR eye_yaw_dec: decomp yaw degrees.
    side: the cam_chara2ideal_ang_y lock side for road cams (+/-12°,
      vc_main.c:2117-2133 — the angle locks to whichever side of the
      base angle the camera entered from; +/- is the two settled states).
    head_h: the head-bone reference height above the feet (only used by
      SELF_VIEW; the C takes it from the live model, vcMakeHeroHeadPos).

    Returns a dict: road, cam_glb (eye), watch_glb (target), fovDeg,
    lens_flare, and the internal decomp-frame values for audit.
    """
    # GLB -> decomp (ipd2gltf axis map (x,-y,-z))
    hx, hy, hz = pos_glb[0], -pos_glb[1], -pos_glb[2]
    if face_glb_xz is not None:
        fx, fz = face_glb_xz[0], -face_glb_xz[1]   # GLB z -> decomp -z
        eye_yaw = math.degrees(math.atan2(fx - hx, fz - hz))
    elif eye_yaw_dec is not None:
        eye_yaw = float(eye_yaw_dec)
    else:
        eye_yaw = 0.0  # facing +Z_decomp — pass --face for the true angle
    eye_yaw = _norm360(eye_yaw)

    # Harry's geometry (vcMoveAndSetCamera, vc_util.c:125-144):
    #   position = the runtime anchor; hero_top_y = pos.y - 1.7 (Y-DOWN:
    #   the head 1.7 m ABOVE the feet anchor), hero_bottom_y = pos.y
    #   (ev_cam_rate 0 = normal play). chara_center = (b+t)/2.
    chara_pos = (hx, hy, hz)
    top_y = hy - 1.7
    bottom_y = hy
    center_y = (bottom_y + top_y) / 2.0

    road, best_dist = select_road(entries, hx, hz, enemy_near)
    if road is None:
        return None
    cam_mv = road["cam_mv_type"]
    area = road["area"]

    # ---- the ideal camera position (vcAutoRenewalCamTgtPos dispatch,
    #      vc_main.c:1838-1860) -----------------------------------------
    if cam_mv == "VC_MV_SELF_VIEW":
        # vcMakeIdealCamPosByHeadPos (vc_main.c:1925-1950), verbatim:
        # the camera at the head reference, offset Q12_ANGLE(64.8f) —
        # 64.8/360 = 0.18 m in the Q12 length domain. W86-b (the math
        # audit): the branch choice. The zone-declared VC_MV_SELF_VIEW
        # roads (map7_s00..s03, the ONLY roads that reach here through
        # the zone table) run with config.extraViewMode OFF — the option
        # toggle (options.c:459) defaults 0 (g_GameWork is BSS-zero,
        # game.c:6) and g_GameWorkConst is just &g_GameWork (game.c:12)
        # — so the game's settled camera is the +170° / +0.10 m branch
        # (vc_main.c:1942-1946). The old port used +140° / +0.07 (the
        # options-ON first-person look mode, vc_main.c:1937-1941) — a
        # 0.098 m eye error on all 4 roads (verified vs the shipped
        # ER01FC zoneCameras). vy = head.vy + 0.10: 0.10 m BELOW the
        # head reference (Y-DOWN). The head itself needs the live bone
        # matrix (vcMakeHeroHeadPos, vc_util.c:174-194) — approximated
        # by head_h.
        yaw = _rad(_norm360(eye_yaw + 170.0))
        r = 64.8 / 360.0  # Q12_ANGLE(64.8f) as a Q12 length == 0.18 m
        cam = (hx + r * math.sin(yaw),
               (hy - head_h) + 0.10, hz + r * math.cos(yaw))
        approx = "SELF_VIEW eye ≈ Harry's head (bone-driven in-game)"
    elif cam_mv == "VC_MV_FIX_ANG":
        # vcMakeIdealCamPosForFixAngCam (vc_main.c:1952-2024), verbatim:
        fix_x, fix_y = _norm360(road["fix_ang_x"]), _norm360(road["fix_ang_y"])
        # vcGetXZSumDistFromLimArea vs lim_rd, then |dx|+|dz| (the abs is
        # folded by the source's double-negation dance)
        rmin_x, rmax_x, rmin_z, rmax_z = road["rd"]
        _, dx, dz = vc_get_xz_sum_dist(hx, hz, rmin_x, rmax_x, rmin_z, rmax_z, False)
        d_x, d_z = abs(dx), abs(dz)
        offset_dist = max(d_x, d_z) / 2.0 + 1.5      # (max>>1) + Q12(1.5)
        # chara_to_cam_dist: the C measures the LIVE camera
        # (vc_main.c:1998-2000) — at settle that is this ideal itself
        # (after the lim_rd clamp, vc_main.c:2023), so cam_offset_forward
        # is a fixed point: 0 at >= 7 m, (d-7)/-5.5*0.7 in (1.5, 7),
        # else 0.7 (vc_main.c:2002-2013); iterate it out (verified
        # unique; a 2-pass stop was up to ~5.4 mm short of it).
        b_yaw = _rad(_norm360(fix_y + 180.0))
        e = _rad(eye_yaw)
        fwd = 0.7
        for _ in range(64):
            ix = hx + fwd * math.sin(e) + offset_dist * math.sin(b_yaw)
            iz = hz + fwd * math.cos(e) + offset_dist * math.cos(b_yaw)
            cx, cz = vc_adjust_xz_in_lim_area(ix, iz, road["rd"])
            c2c = math.hypot(cx - hx, cz - hz)
            fwd_new = 0.0 if c2c >= 7.0 else (
                (c2c - 7.0) / -5.5 * 0.7 if c2c > 1.5 else 0.7)
            if abs(fwd_new - fwd) < 1e-9:
                fwd = fwd_new
                break
            fwd = fwd_new
        cam = (hx + fwd * math.sin(e) + offset_dist * math.sin(b_yaw),
               hy,   # ideal_pos->vy = chara_pos.vy (vc_main.c:2021)
               hz + fwd * math.cos(e) + offset_dist * math.cos(b_yaw))
        camx, camz = vc_adjust_xz_in_lim_area(cam[0], cam[2], road["rd"])
        # W73 (the verbatim FIX_ANG camera height): the ideal y is the
        # feet, but vcAdjTgtMvVecYByCurNearRoad (vc_main.c:2291-2352)
        # clamps the settled camera y — and it DISPATCHES ON THE ROAD'S
        # mv_y_type, NOT cam_mv_type (vc_main.c:2314). A FIX_ANG camera
        # may ride any mv_y_type: 51 FIX_ANG / 22 SETTLE / 5 CHASE / 513
        # SELF_VIEW in the VER_USA tables (the SELF_VIEW ones all have
        # min==max bands, so the branches coincide there). The four
        # branches, verbatim:
        #   FIX_ANG:   min_tgt_y = lerp(min_hy, max_hy, r); max = min
        #   SETTLE:    min_tgt_y = lerp(max_hy, min_hy, r); max = min
        #              (the REVERSED lerp — vc_main.c:2329-2334)
        #   SELF_VIEW: min = min_hy, max = max_hy (a real clamp)
        #   CHASE/default: abs_ofs_y = max(0,(to_chara_dist-0.3)>>2);
        #              min = (top-abs_ofs_y)-0.25, max = (abs_ofs_y+top)-0.25
        # with r = near_ratio = clamp((7 - clamp(to_chara_dist,1.2,7)) *
        # 706/4096, 0, 1) — the C's Math_MultiplyFloatPrecise constant is
        # TO_FIXED(0.1724f,12) = 706 (Q12), not the decimal 0.1724.
        # At settle cam_tgt_pos == this ideal (x, z), so to_chara_dist is
        # the horizontal Harry->camera distance below. The old derivation
        # used the band MIDPOINT — exact only when min == max.
        d_raw = math.hypot(camx - hx, camz - hz)
        cam_y = _adj_tgt_y(road, hy, d_raw, top_y)
        cam = (camx, cam_y, camz)
        approx = None
    elif cam_mv == "VC_MV_THROUGH_DOOR":
        return {"error": "THROUGH_DOOR needs the live rail (vcSetTHROUGH"
                         "_DOOR_CAM_PARAM, vc_main.c:836-870) — use --dms "
                         "for scripted shots"}
    else:
        # vcMakeIdealCamPosUseVC_ROAD_DATA (vc_main.c:2098-2223), verbatim:
        base = _norm360(eye_yaw + 180.0)
        # the settled angle locks at base +/- 12 (vc_main.c:2117-2133)
        ang = _norm360(base + side * ANGLE_DELTA_RANGE)
        dflt = AREA_DEFAULT_CAM_DIST.get(area, 2.5)
        ix = hx + dflt * math.sin(_rad(ang))
        iz = hz + dflt * math.cos(_rad(ang))
        iy = top_y - 0.4
        # CLAMP(ideal->vy, min_hy, max_hy) (vc_main.c:2174) — the C's CLAMP
        # macro order (arithmetic.h:47-48), not the python min/max pyramid
        # (W86-b audit B3: they diverge on table-inverted hy bands).
        iy = (road["lim_rd_min_hy"] if iy < road["lim_rd_min_hy"] else
              (road["lim_rd_max_hy"] if iy > road["lim_rd_max_hy"] else iy))
        # horizontal distance chara->road (the chara position clamped into
        # the road, verbatim temp_x/temp_z pass, vc_main.c:2176-2179)
        tx, tz = vc_adjust_xz_in_lim_area(hx, hz, road["rd"])
        # W73 (audit B5'): the road camera is a FIXED POINT of the C
        # recursion — the blend's delta_y_clamped reads the LIVE camera y
        # (vc_main.c:2154-2170: |cam_pos.y - chara_pos.y| - 1.5, clamped
        # low at 0), the blend sets the ideal x/z, the lim_rd clamp sets
        # the settled x/z, and vcAdjTgtMvVecYByCurNearRoad
        # (vc_main.c:2291-2352) sets the settled y from that distance.
        # The old port fed the pre-clamp maker y to delta_y and never
        # re-read the settled y — up to 1.28 m off on the shipped
        # APUFFFE/SU00FF chase cameras. Iterate y = iy -> dy -> hd ->
        # final -> x/z -> d_raw -> y until convergence (the map is a
        # contraction; the C's own fixed point).
        y = iy
        bmin, bmax = AREA_BLEND.get(area, (2.0, 5.0))
        for _ in range(32):
            dy = max(0.0, abs(y - hy) - 1.5)
            # the 3D length incl. that y term (vc_main.c:2181-2183)
            hd = math.sqrt((tx - hx) ** 2 + dy * dy + (tz - hz) ** 2)
            if bmax >= hd:
                if bmin < hd:
                    # the far end of the ramp is Q8(6.4f) = raw 1638 =
                    # Q12(0.4f) in final_cam_dist's q19_12 domain
                    # (vc_main.c:2205) — the distance blends DOWN from
                    # dflt to 0.4, continuous with the hd > bmax branch
                    # (Q12(0.4f), vc_main.c:2214)
                    final = dflt + (0.4 - dflt) * (hd - bmin) / (bmax - bmin)
                else:
                    final = dflt
            else:
                final = 0.4
            cx = hx + final * math.sin(_rad(ang))
            cz = hz + final * math.cos(_rad(ang))
            camx, camz = vc_adjust_xz_in_lim_area(cx, cz, road["rd"])
            d_raw = math.hypot(camx - hx, camz - hz)
            y_new = _adj_tgt_y(road, iy, d_raw, top_y)
            if abs(y_new - y) < 1e-6:
                y = y_new
                break
            y = y_new
        # W75 (audit F2): the camera-exclusion push
        # (vcCamTgtMvVecIsFlipedFromCharaFront + vcFlipFromCamExclusionArea,
        # vc_main.c:2360-2515). For a CHASE camera (unless the road sets
        # VC_RD_NO_FRONT_FLIP_F) the target is pushed away from Harry until
        # it clears the exclusion radius — base 0.7/1.0 by area, scaled by
        # the excl_r_ary table over the target-vs-facing angle. At settle
        # the push converges to the character + desired_radius along the
        # target ray, re-clamped into the clamp road. The old port ignored it
        # — 25/93 shipped chase cameras sat inside the radius (up to 3.47 m).
        if cam_mv == "VC_MV_CHASE" and "VC_RD_NO_FRONT_FLIP_F" not in \
                road.get("flags", ""):
            base_r = {"VC_AREA_SMALL": 1.0, "VC_AREA_WIDE": 1.0,
                      "VC_AREA_TINY": 0.7}.get(area, 0.7)
            # the push direction is the CURRENT target ray (the C re-reads
            # it every frame); iterate to the settled fixed point. W86-b:
            # the old 8-iteration cap stopped mid-contraction on slow-
            # converging zones (SU0203 zone 17: 0.46 mm short after 8,
            # converged at ~45; MAP2_S02 zone 3: 2.8 mm short) — the game
            # re-runs vcCamTgtMvVecIsFlipedFromCharaFront every frame
            # (vc_main.c:2360-2445), so the settled state IS the fixed
            # point; cap at 512 with the 1e-9 stop (geometric
            # contraction, worst-case ~45 iterations in the corpus).
            # W86-b (audit B2): the CLAMP ROAD is the C's MARGE
            # arbitration (vc_main.c:2393-2411) — a VC_RD_MARGE_ROAD_F
            # road re-clamps into the nearest SAME-rd_type MARGE road's
            # rd bounds measured from pre_tgt_pos (vc_main.c:2397 — the
            # PRE-push would-be target; at settle that is the current
            # camera position within the <=3.7 cm per-frame step toward
            # the ideal, vcMakeBasicCamTgtMvVec vc_main.c:2270-2279),
            # i.e. (camx, camz) here — NOT the pushed point (the near
            # array at HARRY's position, VC_CHK_NEAREST_ROAD_TYPE,
            # can_ret_minus via the MARGE flag, >= keeps the LAST tie):
            # a road whose rd CONTAINS the arbitration point (dist <= 0,
            # merge-negatives included) wins, otherwise the current road;
            # the null road (rd {3616, 480, 3616, 480} m — an inverted
            # rect collapsing to its midpoint) is unreachable for a
            # selected MARGE road (it is itself in the near array) but
            # ported verbatim.
            merge = "VC_RD_MARGE_ROAD_F" in road.get("flags", "")
            marge_cands = _marge_candidates(entries, road, hx, hz) if merge \
                else None
            for _ in range(512):
                tgt_ang = math.atan2(camx - hx, camz - hz)
                rel = abs(_norm_pi(tgt_ang - _rad(eye_yaw)))
                desired = base_r * _oresen(_EXCL_R_ARY, rel, 0.0, math.pi)
                d_now = math.hypot(camx - hx, camz - hz)
                if d_now >= desired:
                    break
                nx = hx + desired * math.sin(tgt_ang)
                nz = hz + desired * math.cos(tgt_ang)
                use_rd = (_marge_clamp_road(marge_cands, road, camx, camz)
                          if merge else road["rd"])
                nx, nz = vc_adjust_xz_in_lim_area(nx, nz, use_rd)
                if abs(nx - camx) < 1e-9 and abs(nz - camz) < 1e-9:
                    break
                camx, camz = nx, nz
            d_raw = math.hypot(camx - hx, camz - hz)
            y = _adj_tgt_y(road, iy, d_raw, top_y)
        cam = (camx, y, camz)
        approx = None

    # ---- the watch target (vcMakeNormalWatchTgtPos, vc_main.c:1418-1487)
    if cam_mv == "VC_MV_FIX_ANG":
        # vwAngleToVector (vw_calc.c:851-859) with r = Q12(0.25f)
        # (vc_main.c:1436): ang.vx = fix_ang_x is the PITCH (positive aims
        # UP in the Y-DOWN frame: vec.vy = -r*sin(pitch)), ang.vy =
        # fix_ang_y is the yaw. The C then adds Q8_TO_Q12(vec)
        # (vc_main.c:1438-1440) = x16 -> the binary's watch offset is
        # 4.0 m along the ray (W73: exported VERBATIM — the old 0.25
        # shortcut kept the aim but shipped a watch point 0.25 m from
        # the eye, which reads as a degenerate camera in the editor).
        fx, fy = road["fix_ang_x"], road["fix_ang_y"]
        r = 4.0
        entou = r * math.cos(_rad(fx))
        vy = -r * math.sin(_rad(fx))
        vx = entou * math.sin(_rad(fy))
        vz = entou * math.cos(_rad(fy))
        watch = (cam[0] + vx, cam[1] + vy, cam[2] + vz)
    elif cam_mv == "VC_MV_SELF_VIEW":
        # W86-b (audit B1): for SELF_VIEW the watch target is the
        # FAR-WATCH pos, NOT the vcMakeNormalWatchTgtPos circle —
        # vcAutoRenewalWatchTgtPosAndAngZ computes far_watch_pos first
        # and takes the `else { w_p->watch_tgt_pos = far_watch_pos; }`
        # branch for cam_mv_type == VC_MV_SELF_VIEW (vc_main.c:1404-1407).
        # The no-enemy branch of vcMakeFarWatchTgtPos (vc_main.c:1695-1786):
        # use_dist 2.8/5.5/10.0 by area (:1706-1717), watch = chara +
        # use_dist*dir(chara_eye_ang_y) (:1783-1785), y = chara_pos.vy -
        # 0.8 (:1719; 0.8 m ABOVE the feet anchor in the Y-DOWN frame).
        # The old port ran the circle logic here (r=1.0/2.5 m at
        # center_y) — on the shipped ER01FC zoneCameras (the only
        # zone-declared SELF_VIEW record: map7_s00..s03 zone 64, area
        # TINY) that aimed ~34 deg below horizontal where the game aims
        # ~16 deg down (the 2.8 m far-watch point at 0.8 m height from
        # the 1.65 m eye).
        # Residual, documented: in-game the head-look mix
        # (vcMixSelfViewEffectToWatchTgtPos, vc_main.c:1490-1693, effect
        # rate Q8(16.0f)=4096=1.0 whenever the camera sits within 0.5 m
        # of the head and no enemy is within 4 m, vcRetSelfViewEffectRate
        # vc_main.c:650-722) then re-aims the watch onto the live
        # head-bone ray at the SAME distance — animation-state-dependent,
        # not statically derivable; the pre-mix far-watch pos is the
        # deterministic anchor (its pitch is within ~5 deg of every
        # anim branch's mixed result: default 0.7*vertical vs walk/idle
        # headvx+vertical/2, vc_main.c:1660-1680).
        use_dist = AREA_USE_DIST.get(area, 10.0)
        watch = (hx + use_dist * math.sin(_rad(eye_yaw)),
                 hy - 0.8,
                 hz + use_dist * math.cos(_rad(eye_yaw)))
        # W128-E: the LIM_UP far-view clamp (the engine gate's second
        # clause — cur_cam_mv_type == VC_MV_SELF_VIEW passes it even
        # though the road's own cam_mv_type is not CHASE, vc_main.c:348-352).
        watch = _lim_up_watch(road, cam_mv, cam, watch)

    else:
        # CHASE family circle logic (vc_main.c:1441-1487 + 1788-1805)
        c2c = math.hypot(hx - cam[0], hz - cam[2])
        r, r_ext = AREA_WATCH_CIR.get(area, (2.5, 5.5))
        tdist = 0.0
        if cam_mv in ("VC_MV_CHASE",) and c2c < (r + r_ext):
            tdist = (r + r_ext) - c2c
        cam2chr = math.degrees(math.atan2(hx - cam[0], hz - cam[2]))
        wx = (tdist * math.sin(_rad(cam2chr)) + r * math.sin(_rad(eye_yaw)) + hx)
        wz = (tdist * math.cos(_rad(cam2chr)) + r * math.cos(_rad(eye_yaw)) + hz)
        watch_y = bottom_y + road["ofs_watch_hy"]
        watch = (wx, watch_y, wz)
        # W128-E: the LIM_UP far-view clamp — BEFORE the in-screen bias
        # (the engine clamps watch_tgt_pos, then the aim angles derive
        # from the clamped point; the bias re-expression below consumes
        # the clamped watch exactly as vcAdjCamOfsAngByCharaInScreen
        # consumes the post-clamp base aim, vc_main.c:2611-2617).
        watch = _lim_up_watch(road, cam_mv, cam, watch)
        # W75 (audit F1): the character-in-screen aim bias for the
        # CHASE/SETTLE family (VC_VISIBLE_CHARA_F is set for exactly these
        # two cam_mv_types, vc_main.c:733-743). The biased aim is
        # re-expressed as a 4 m look-at ray (the same convention as the
        # FIX_ANG watch).
        if cam_mv in ("VC_MV_CHASE", "VC_MV_SETTLE"):
            fp, fyaw = _chara_in_screen_bias(cam, watch, (hx, hz),
                                             bottom_y, top_y)
            r = 4.0
            watch = (cam[0] + r * math.cos(fp) * math.sin(fyaw),
                     cam[1] - r * math.sin(fp),
                     cam[2] + r * math.cos(fp) * math.cos(fyaw))

    # decomp -> GLB ((x,-y,-z))
    cam_glb = (cam[0], -cam[1], -cam[2])
    watch_glb = (watch[0], -watch[1], -watch[2])
    return {
        "road": road, "cam_mv_type": cam_mv,
        "cam_glb": cam_glb, "watch_glb": watch_glb,
        "fovDeg": 53.1301,
        "lens_flare": road["lens_flare"],
        "decomp_harry": (hx, hy, hz), "decomp_eye_yaw": eye_yaw,
        "approx": approx,
    }


# ---------------------------------------------------------------------------
# 2b. THE PER-ZONE REPRESENTATIVE CAMERA (the W70 EXTRAs derivation)
# ---------------------------------------------------------------------------

def derive_zone_camera(entries, zi, spot=None, bounds=None, facing=None,
                       side=+1):
    """The game's settled camera for ONE zone at a representative spot.

    W89b (audit F-B) BRANCH PARAMETERS (additive; both default to the
    historical policy, so a default call is bit-identical to the
    pre-W89b derivation):
      facing — None (the default: FIX_ANG zones face fix_ang_y; the
               chase/road family faces the road long axis POSITIVE
               direction) or one of "+x"/"\u2212x"/"+z"/"\u2212z"
               (BRANCH_FACING_YAW — the walking direction along the
               road's long axis; the axis itself stays the road's own).
               Ignored for FIX_ANG zones (their facing IS the fix angle
               — the policy note below; the F-C facingDependent
               annotation is measured separately, it does not branch).
      side   — the cam_chara2ideal_ang_y lock side (+/- ANGLE_DELTA_
               RANGE = 12 deg, vc_main.c:2117-2133) for the chase/road
               family. Inert for FIX_ANG and SELF_VIEW (the side never
               enters their math — the SELF_VIEW offset is facing-only
               and FIX_ANG has no lock), which is exactly the case the
               emission-layer branch DEDUPE folds on.

    THE POLICY (the derivation documented in SH1X.cameras.derivation):
      spot     — Harry stands at decomp (x, z); default: the zone's lim_sw
                 CENTER (the switch zone — where the player walks when
                 this camera activates). Callers may pass a room-local
                 spot (e.g. the sw ∩ room-chunk intersection center).
      facing   — FIX_ANG zones face fix_ang_y (walking into the fixed
                 view — the classic SH back shot); the chase/road family
                 faces the zone's ROAD LONG AXIS (walking along the road —
                 the road's purpose; the settled road camera sits behind
                 at eye_yaw+180 ± 12, the locked side).
      height   — Harry's feet at the decomp world ground y=0 for every
                 family (the W69-verified dock level — the walkable
                 floors sit on the world ground; the zone table carries
                 no floor height). The CAMERA height is the SETTLED y of
                 vcAdjTgtMvVecYByCurNearRoad (vc_main.c:2291-2352), which
                 DISPATCHES ON THE ROAD'S mv_y_type, NOT cam_mv_type
                 (:2314) — the four branches: SELF_VIEW-mv_y roads clamp
                 the maker y (the chase/road family maker's own
                 chara_top-0.4 into lim_rd_min/max_hy,
                 vcMakeIdealCamPosUseVC_ROAD_DATA, vc_main.c:2151/:2174 —
                 e.g. the DR dock zone 13: feet 0, band [-4.3] -> the
                 camera 4.3 m ABOVE the walkway, the W69 reference view);
                 FIX_ANG-mv_y roads pin the settled y to lerp(min_hy,
                 max_hy, near_ratio), SETTLE-mv_y roads to the REVERSED
                 lerp (max at FAR, min at NEAR, :2329-2334), with
                 near_ratio from the Harry->camera distance; CHASE-mv_y
                 roads (the default) re-clamp into the chara_top band
                 [top-0.25-abs_ofs, top-0.25+abs_ofs] (:2316-2326).
                 W73: the old band-midpoint policy was exact only for
                 the 531 min==max bands and floated the 60 banded zones
                 by up to 1.8 m; the chase/road family's settled y is a
                 FIXED POINT of the maker's delta_y feedback (:2154-2170
                 — the W73 third wave, up to 1.28 m).
      arbitration — the FULL entries table (the game never sees one zone
                 in isolation); if the spot is won by an overlapping zone,
                 a 5x5 grid inside lim_sw is scanned for the first spot
                 THIS zone wins; a zone that wins NOWHERE in its own
                 switch area (event/shadowed data) is derived ISOLATED
                 (the game's own math on its record alone) and flagged.

    bounds   — optional (x0, x1, z0, z1) room-chunk rect (the room-local
                emission). The fallback winner scan is then confined to
                lim_sw ∩ bounds, and a zone that wins NOWHERE inside the
                room chunk returns None (its camera is not room-local —
                the old full-sw scan could place the representative spot,
                and therefore the camera, tens of metres outside the
                room: the W73 audit found 6 such chase entries, up to
                39.8 m out).

    Returns None for THROUGH_DOOR (needs the live rail — use --dms) or a
    math failure; else {**settled_camera result, "spot": (x, z), "zone": zi,
    "isolated": bool}.
    """
    e = entries[zi]
    # W89b: resolve an explicit branch facing label to the decomp yaw
    # (an unknown label fails loudly — a typo must never silently
    # degrade to the default branch).
    branch_yaw = None
    if facing is not None:
        if facing not in BRANCH_FACING_YAW:
            raise ValueError("unknown branch facing %r (expected one of "
                             "'+x', '\u2212x', '+z', '\u2212z')" % (facing,))
        branch_yaw = BRANCH_FACING_YAW[facing]
    if e["cam_mv_type"] == "VC_MV_THROUGH_DOOR":
        return None
    # W75 (audit F3): the USA build carries three all-zero, VC_RD_NOFLAG
    # padding records (map3_s00/s01/s06 camera_paths.h:601-627, inside
    # #if !VERSION_EQUAL_OR_NEWER(JAP1) — USA 990210 < JAP1 990602, so the
    # block IS compiled). They are inert in-game (a zero rect only matches
    # a player at (0,0), and the exclusion push moves the camera anyway);
    # the room filter nevertheless matched chunk (0,0) and shipped a camera
    # at the world origin (HP0000/HP00FF). Skip degenerate records.
    if e["sw"] == [0.0, 0.0, 0.0, 0.0] and e["rd"] == [0.0, 0.0, 0.0, 0.0]:
        return None
    if spot is None:
        sw = e["sw"]
        spot = ((sw[0] + sw[1]) / 2.0, (sw[2] + sw[3]) / 2.0)

    def _at(x, z):
        hy = 0.0   # the world ground (the policy note above)
        # the facing per camera family (the policy above); settled_camera
        # takes GLB coords + a GLB (x,z) face point (the (x,-y,-z) map).
        if e["cam_mv_type"] == "VC_MV_FIX_ANG":
            yaw = _norm360(e["fix_ang_y"])
            fx, fz = x + math.sin(_rad(yaw)), z + math.cos(_rad(yaw))
        else:
            # the road long axis: the bigger of the rd rect's extents
            # (x-extent -> yaw 90 = +X; z-extent -> yaw 0 = +Z). W77
            # (audit D4): a POINT rd (rx == rz == 0 — the fixed-position
            # Harry-tracking cameras) has no long axis; the old default
            # (+X) was arbitrary and swung the aim by up to 28 deg. Use
            # the switch area's long axis instead (the room layout the
            # player walks). W89b (audit F-B): an explicit branch facing
            # OVERRIDES the axis sign only (the other walking direction
            # — an equally valid game state).
            if branch_yaw is not None:
                yaw = branch_yaw
            else:
                yaw = 90.0 if zone_long_axis(e) == "x" else 0.0
            fx, fz = x + math.sin(_rad(yaw)), z + math.cos(_rad(yaw))
        return settled_camera(entries, (x, -hy, -z), (fx, -fz), side=side)

    r = _at(spot[0], spot[1])
    isolated = False
    if r is None or "error" in r or \
            not any(winner is e for winner in [select_road(
                entries, spot[0], spot[1], False)[0]]):
        # the spot is lost to an overlapping zone (or empty math) — scan
        # the zone's own sw (clamped to the room chunk when room-local)
        # for the first spot it wins
        sw = e["sw"]
        # W77 (audit D2): the decomp data carries 21 INVERTED rects
        # (min_hz > max_hz etc.); the C's hi<p / p<lo branches
        # (vc_main.c:2990-3011) treat them as a reachable band, not an
        # empty area — normalise for the scan (the emitted zones stay
        # verbatim).
        sx0, sx1 = min(sw[0], sw[1]), max(sw[0], sw[1])
        sz0, sz1 = min(sw[2], sw[3]), max(sw[2], sw[3])
        if bounds is not None:
            sx0, sx1 = max(sx0, bounds[0]), min(sx1, bounds[1])
            sz0, sz1 = max(sz0, bounds[2]), min(sz1, bounds[3])
        if sx1 < sx0 or sz1 < sz0:
            return None          # the zone never enters this room chunk
        found = False
        for i in range(5):
            for j in range(5):
                fx = sx0 + (sx1 - sx0) * (0.1 + 0.2 * i)
                fz = sz0 + (sz1 - sz0) * (0.1 + 0.2 * j)
                if select_road(entries, fx, fz, False)[0] is e:
                    r = _at(fx, fz)
                    spot = (fx, fz)
                    found = True
                    break
            else:
                continue
            break
        if not found:
            # the zone wins NOWHERE in the scanned rect: the line above
            # still holds the COMPETING zone's camera — drop it, or the
            # entry would ship another zone's view relabeled as this one
            # (the W73 audit found 244 such mislabeled emissions).
            r = None
    if r is None or "error" in r:
        if bounds is not None:
            return None          # room-local: not this room's camera
        # shadowed everywhere in its own sw (or a degenerate rect): the
        # zone's record still defines a camera — derive it ISOLATED
        isolated = True
        if e["cam_mv_type"] == "VC_MV_FIX_ANG":
            hy = 0.0
            yaw = _norm360(e["fix_ang_y"])
        else:
            hy = 0.0
            yaw = (branch_yaw if branch_yaw is not None else
                   (90.0 if zone_long_axis(e) == "x" else 0.0))
        r = settled_camera([e], (spot[0], -hy, -spot[1]),
                           None, eye_yaw_dec=yaw, side=side)
        if r is None or "error" in r:
            return None
    out = dict(r)
    out["spot"] = spot
    out["zone"] = zi
    out["isolated"] = isolated
    return out


# ---------------------------------------------------------------------------
# 2c. W89b (audit F-C) — the reachable EYE RECT of a FIX_ANG zone
# ---------------------------------------------------------------------------

def fix_ang_eye_rect(entries, zi, spot=None, grid=17, thresh=0.05):
    """The reachable EYE XZ RECT of a FIX_ANG zone, + its facing dependence.

    THE GAME MATH (verbatim, the same settled_camera port the emission
    uses — vcMakeIdealCamPosForFixAngCam, vc_main.c:1952-2023):
        offset_dist = (max(|out_dx|, |out_dz|) >> 1) + Q12(1.5)   (:1988)
        ideal_pos->vx = chara_pos.vx +
                        Q12_MULT(cam_offset_forward, Math_Sin(chara_eye_ang_y)) +
                        Q12_MULT(offset_dist, Math_Sin(fix_ang_y + 180))  (:2015)
        ... vz likewise (:2018); vy = chara_pos.vy (:2021)
        vcAdjustXzInLimAreaUsingMIN_IN_ROAD_DIST(&ideal_pos->vx,
                                                 &ideal_pos->vz, lim_rd) (:2023)
    The eye therefore MOVES with Harry's position in the zone (offset_dist
    is the out-distance to lim_rd) and — while cam_offset_forward is live
    (chara_to_cam_dist in (1.5, 7), :2002-2013) — with his FACING (the
    sin/cos(chara_eye_ang_y) term). A POINT lim_rd collapses the clamp to
    the point itself (vcAdjustXzInLimAreaUsingMIN_IN_ROAD_DIST's inverted-
    rect midpoint rule, vc_main.c:2225-2252) — the eye XZ is then pinned
    exactly and neither dependence exists.

    THIS MEASUREMENT: a uniform grid x grid lattice over the zone's lim_sw
    (the switch area — the zone's whole activation domain, NOT clamped to
    any one room chunk; the same zone legitimately serves adjacent rooms),
    keeping the points THIS zone WINS (the fresh-pick select_road — where
    an overlapping zone wins, the game never shows this zone's camera),
    and falling back to the zone's OWN record (the isolated policy of
    derive_zone_camera) when it wins nowhere in its own sw. The rect is
    the axis-aligned bbox of the settled eyes, GLB frame (x, z) — the same
    frame as the emitted eye/watch/spot; the decomp-frame rect is
    (x, -z). Returns (rect, facing_dependent):
      rect              [xmin, zmin, xmax, zmax] GLB, or None when the
                        XZ spread <= thresh (a pose-INdependent eye)
      facing_dependent  True when the eye at the representative spot
                        differs > thresh between the policy facing
                        (fix_ang_y) and its reverse (the two road
                        directions — the F-C audit class; measured on the
                        full 3D eye like the W88 facingsens probe)
    """
    e = entries[zi]
    if e["cam_mv_type"] != "VC_MV_FIX_ANG":
        return None, False
    rd = e["rd"]
    if rd[1] - rd[0] == 0.0 and rd[3] - rd[2] == 0.0:
        # a POINT rd: the clamp pins the eye XZ to the point for every
        # Harry position AND facing (the chara_to_cam_dist used by the
        # forward ramp is measured from the CLAMPED camera) — exactly
        # pose- and facing-independent, no sampling needed.
        return None, False
    sw = e["sw"]
    sx0, sx1 = min(sw[0], sw[1]), max(sw[0], sw[1])
    sz0, sz1 = min(sw[2], sw[3]), max(sw[2], sw[3])
    yaw = _norm360(e["fix_ang_y"])
    pts = [(sx0 + (sx1 - sx0) * i / (grid - 1),
            sz0 + (sz1 - sz0) * j / (grid - 1))
           for i in range(grid) for j in range(grid)]

    def _eye(x, z, yw, isolated):
        fx, fz = x + math.sin(_rad(yw)), z + math.cos(_rad(yw))
        r = (settled_camera([e], (x, 0.0, -z), None, eye_yaw_dec=yw)
             if isolated else
             settled_camera(entries, (x, 0.0, -z), (fx, -fz)))
        return r["cam_glb"] if r and "error" not in r else None

    eyes = []
    for (x, z) in pts:
        if select_road(entries, x, z, False)[0] is e:
            c = _eye(x, z, yaw, False)
            if c is not None:
                eyes.append(c)
    if not eyes:
        # wins nowhere in its own sw — the ISOLATED policy (the zone's
        # own record alone, the same fallback derive_zone_camera uses)
        for (x, z) in pts:
            c = _eye(x, z, yaw, True)
            if c is not None:
                eyes.append(c)
    rect = None
    if eyes:
        xs = [c[0] for c in eyes]
        zs = [c[2] for c in eyes]
        if math.hypot(max(xs) - min(xs), max(zs) - min(zs)) > thresh:
            rect = [round(min(xs), 4), round(min(zs), 4),
                    round(max(xs), 4), round(max(zs), 4)]
    # the facing dependence at the representative spot (default: the sw
    # center — the standalone-table policy; the emission passes the
    # room-local spot of the shipped entry)
    if spot is None:
        spot = ((sw[0] + sw[1]) / 2.0, (sw[2] + sw[3]) / 2.0)
    isolated_spot = select_road(entries, spot[0], spot[1], False)[0] is not e
    a = _eye(spot[0], spot[1], yaw, isolated_spot)
    b = _eye(spot[0], spot[1], _norm360(yaw + 180.0), isolated_spot)
    facing_dep = bool(a and b and math.dist(a, b) > thresh)
    return rect, facing_dep


# ---------------------------------------------------------------------------
# 3. THE SCENIC (CUTSCENE) CAMERAS — the DMS camera track
# ---------------------------------------------------------------------------

def parse_dms(path):
    """Parse a DMS cutscene's camera entry (the verbatim structs:
    include/bodyprog/formats/dms.h:12-18 s_DmsKeyframeCamera — 16 bytes:
    positionTarget Q7.8 (3x s16), lookAtTarget Q7.8 (3x s16), unusedAngle
    q3_12, projectionDistance; and dms.h:53-64 s_DmsHeader — segments @8,
    origin Q23.8 @0xC, characterEntries @0x18, cameraEntry @0x1C).

    The DMS file stores RELATIVE offsets that Dms_HeaderFixOffsets relocates
    at load; on-disc they are file-relative, so we use them as-is (the
    project's CUTSCENE_LOADER_DESIGN.md proved this for OPEN.DMS).

    A truncated/garbage file fails with a clean message (never a traceback).
    """
    d = open(path, "rb").read()
    if len(d) < 0x2C:  # s_DmsHeader + the INLINE camera entry = 44 B (dms.h:53-64)
        sys.exit(f"{path}: not a DMS file ({len(d)} B < the 44 B header + camera entry)")
    is_init, chr_n, seg_n = d[0], d[1], d[2]
    seg_off, = struct.unpack_from("<I", d, 8)
    ox, oy, oz = struct.unpack_from("<iii", d, 12)    # origin, Q23.8
    cam_off = 28  # 0x1C: cameraEntry is INLINE in the header (dms.h:64),
                  # not a pointer — kf_n@0x1C, pad, name@0x20, ptrs@0x24/0x28
    if seg_off + 4 * seg_n > len(d):  # s_DmsSegment = 4 B (dms.h:46-50)
        sys.exit(f"{path}: not a DMS file ({seg_n} segments @0x{seg_off:x} "
                 f"overrun the {len(d)} B file)")
    segs = []
    for i in range(seg_n):
        s, c = struct.unpack_from("<hh", d, seg_off + 4 * i)
        segs.append((s, c))
    kf_n, = struct.unpack_from("<h", d, cam_off)
    hold_n = d[cam_off + 2]
    hold_off, kf_off = struct.unpack_from("<II", d, cam_off + 8)
    # s_DmsHoldRange = 6 B (dms.h:23-28); s_DmsKeyframeCamera = 16 B (dms.h:12-18)
    if hold_off + 6 * hold_n > len(d) or kf_off + 16 * kf_n > len(d):
        sys.exit(f"{path}: not a DMS file (camera entry: {hold_n} hold ranges @0x{hold_off:x} "
                 f"+ {kf_n} keyframes @0x{kf_off:x} overrun the {len(d)} B file)")
    kfs = []
    for i in range(kf_n):
        o = kf_off + 16 * i    # s_DmsKeyframeCamera = 16 bytes (dms.h:12-18)
        px, py, pz, lx, ly, lz, ua, pj = struct.unpack_from("<8h", d, o)
        kfs.append({
            # origin is ADDED to both targets (dms.c:164-171, verbatim)
            "pos": ((ox + px) / 256.0, (oy + py) / 256.0,
                    (oz + pz) / 256.0),
            "look": ((ox + lx) / 256.0, (oy + ly) / 256.0,
                     (oz + lz) / 256.0),
            # projectionDistance passes VERBATIM to vcChangeProjectionValue
            # -> SetGeomScreen (dms.c:179-181) — the raw GTE screen-distance
            # number (224 = the NTSC default: gsScreenHeight, screen/data.h:49
            # + draw.c:35; 240 is only the PAL branch, screen/data.h:47), NOT
            # a scaled meter value.
            "proj": float(pj),
        })
    origin = (ox / 256.0, oy / 256.0, oz / 256.0)
    return origin, segs, kfs, (hold_n, hold_off)


def dms_fov_deg(proj):
    """The DMS projection distance -> the PoC vertical fovDeg.

    SetGeomScreen(proj) on the ENGINE-NATIVE NTSC progressive mode — the
    PoC's default 320x224 --res (sh1_main.c:2172): the drawing area is
    FRAMEBUFFER_HEIGHT_PROGRESSIVE = 224 lines (GsDRAWENV.clip.h,
    draw.c:42-43), so the GTE screen half-height is 224/2 = 112 (the engine's
    own half-angle math uses gsScreenHeight/2 — vc_main.c:1823):
        fovY = 2*atan(112/proj)
    The NTSC default proj = SCREEN_GEOM_DIST = gsScreenHeight = 224
    (screen/data.h:46-49 + draw.c:35 + game_main.c:81's progressive boot)
    gives 2*atan(112/224) = 53.1301 deg — the SAME 53.1301 the generic
    cameras emit. (120/240 — the 240-line SCREEN_HEIGHT raster — is the
    PAL branch of SCREEN_GEOM_DIST, screen/data.h:47; the PoC already
    rejected the stale PAL constant 120 — sh1_env.c:685, sh1_water.c:124.)"""
    return math.degrees(2.0 * math.atan(112.0 / proj)) if proj > 0 else 53.1301


# ---------------------------------------------------------------------------
# 4. CLI
# ---------------------------------------------------------------------------

AREA_TAG_TO_OVERLAY = {  # ipd2gltf.py _OVERLAY_TO_TAG, inverted
    "THR": ["MAP0_S00", "MAP0_S01", "MAP2_S00", "MAP2_S03"],
    "ER": ["MAP0_S02", "MAP2_S01", "MAP2_S04", "MAP4_S01", "MAP5_S02",
           "MAP5_S03", "MAP6_S01", "MAP7_S00", "MAP7_S01", "MAP7_S02",
           "MAP7_S03"],
    "SC": ["MAP1_S00", "MAP1_S01", "MAP1_S06"],
    "SU": ["MAP1_S02", "MAP1_S03", "MAP1_S04", "MAP1_S05"],
    "SPR": ["MAP2_S02", "MAP4_S00", "MAP4_S06"],
    "HP": ["MAP3_S00", "MAP3_S01", "MAP3_S06"],
    # V45 S1-F1: MAP4_S04 was filed under "HP" — a typo against the
    # table's own source of truth (ipd2gltf.py _OVERLAY_TO_TAG :441
    # "MAP4_S04": "HU") and the decomp ground truth (map4_s04/header.c:30
    # .mapInfo = &MAP_INFOS[MapType_HU]; every MAP4_S04-bound room in
    # room_env_table.json carries tag "HU"). Effect: --area HU scanned
    # only MAP3_S02..S05 and OMITTED MAP4_S04 — a --harry position
    # inside a MAP4_S04-only zone answered "no camera zone"; --area HP
    # wrongly scanned it.
    "HU": ["MAP3_S02", "MAP3_S03", "MAP3_S04", "MAP3_S05", "MAP4_S04"],
    "SPU": ["MAP4_S02", "MAP4_S03", "MAP4_S05"],
    "DR": ["MAP5_S00"], "RSR": ["MAP5_S01"], "RSU": ["MAP6_S00", "MAP6_S02"],
    "DRU": ["MAP6_S03"], "APU": ["MAP6_S04", "MAP6_S05"],
}


def load_overlay(decomp, overlay, version="USA"):
    # the decomp's dirs are lowercase (src/maps/map5_s00/); accept either
    for variant in (overlay, overlay.lower()):
        for name in ("camera_paths.h", "camera_paths.inc",
                     f"{overlay}.h", f"{variant}.h"):
            p = os.path.join(decomp, "src", "maps", variant, name)
            if os.path.isfile(p):
                return parse_camera_paths(
                    open(p, encoding="utf-8").read(), version), p
    sys.exit(f"camera paths not found under {decomp}/src/maps/{overlay}/")


def main():
    ap = argparse.ArgumentParser(
        description="The game's own fixed/scenic cameras -> PoC --cam specs")
    ap.add_argument("--decomp", default="/tmp/sh1_decomp",
                    help="the silent-hill-decomp checkout (default /tmp/sh1_decomp)")
    ap.add_argument("--overlay", help="e.g. MAP5_S00 (mutually exclusive with --area)")
    ap.add_argument("--area", help="2-letter area tag, e.g. DR (picks the overlay)")
    ap.add_argument("--zone-scan", action="store_true",
                    help="dump the overlay's camera zones")
    ap.add_argument("--harry", nargs=3, type=float, metavar=("X", "Y", "Z"),
                    help="Harry's FEET position in GLB/PoC coordinates")
    ap.add_argument("--face", nargs=2, type=float, metavar=("X", "Z"),
                    help="a GLB (x,z) point Harry looks at")
    ap.add_argument("--yaw", type=float,
                    help="Harry's facing, decomp yaw degrees (0=+Z, 90=+X)")
    ap.add_argument("--side", type=int, default=1, choices=(1, -1),
                    help="road-cam angle lock side (+/-12 deg, default +)")
    ap.add_argument("--version", default="USA",
                    choices=("USA", "EUR", "JAP0", "JAP1", "JAP2"),
                    help="game release to resolve the tables' #if VERSION_"
                         " conditionals (default USA, the decomp's build)")
    ap.add_argument("--dms", help="a DMS cutscene file -> the scenic cameras")
    ap.add_argument("--frame", type=int,
                    help="one DMS keyframe index, 0..kf_n-1 "
                         "(default: sample ~13 evenly spaced keyframes)")
    args = ap.parse_args()

    if args.dms:
        origin, segs, kfs, holds = parse_dms(args.dms)
        print(f"# DMS camera track: {len(kfs)} keyframes, origin "
              f"({origin[0]:.2f}, {origin[1]:.2f}, {origin[2]:.2f}) m (decomp Y-DOWN)")
        # SAMPLES ONLY: the raw keyframes — the game's per-playback-frame
        # camera is the Dms_CameraKeyframeLerp interpolation (chara/dms.c:199-218)
        # through the Dms_KeyframeIdxGet hold-range mapping (chara/dms.c:285-318)
        # at the event's per-step rates; this tool does not interpolate.
        if args.frame is not None and not 0 <= args.frame < len(kfs):
            sys.exit(f"--frame {args.frame} out of range "
                     f"(0..{len(kfs) - 1} for this file)")
        idxs = ([args.frame] if args.frame is not None
                else list(range(0, len(kfs), max(1, len(kfs) // 12))))
        for i in idxs:
            k = kfs[i]
            # decomp -> GLB (x,-y,-z)
            p = (k["pos"][0], -k["pos"][1], -k["pos"][2])
            l = (k["look"][0], -k["look"][1], -k["look"][2])
            fov = dms_fov_deg(k["proj"])
            print(f"#   kf[{i:3d}] proj={k['proj']:.3f}  fovY={fov:.4f}")
            print(f'--cam {p[0]:.3f},{p[1]:.3f},{p[2]:.3f},'
                  f'{l[0]:.3f},{l[1]:.3f},{l[2]:.3f},{fov:.4f}')
        return

    if args.overlay:
        overlays = [args.overlay]
    elif args.area:
        tag = args.area.upper()
        if tag not in AREA_TAG_TO_OVERLAY:
            sys.exit(f"unknown area tag '{tag}' (known: "
                     + " ".join(sorted(AREA_TAG_TO_OVERLAY)) + ")")
        overlays = AREA_TAG_TO_OVERLAY[tag]
    else:
        sys.exit("need one of --overlay / --area / --dms")

    results = []
    for ov in overlays:
        entries, path = load_overlay(args.decomp, ov, args.version)
        if args.zone_scan:
            # the VC_RD_END_DATA_F terminator block is not a zone: the C
            # stops at it (vc_main.c:993) and never uses it as a path
            zones = [e for e in entries if not e["end"]]
            print(f"# {ov} ({path}): {len(zones)} zones")
            for i, e in enumerate(zones):
                tag = " FIXANG" if e["cam_mv_type"] == "VC_MV_FIX_ANG" else ""
                print(f"#   [{i:2d}] {e['rd_type'][11:]:6s} {e['cam_mv_type'][6:]:9s}"
                      f"{tag} fix=({e['fix_ang_x']:6.1f},{e['fix_ang_y']:6.1f})"
                      f" sw={e['sw']} hy[{e['lim_rd_min_hy']},{e['lim_rd_max_hy']}]"
                      f" flare={e['lens_flare'][14:]}")
            continue
        if args.harry:
            r = settled_camera(entries, args.harry, args.face, args.yaw,
                               side=args.side)
            if r and "error" not in r:
                r["overlay"], r["src"] = ov, path
                results.append(r)
    if args.harry and not results:
        sys.exit("no camera zone contains that position (every overlay "
                 "checked; the vcNullNearRoad fallback would apply "
                 "in-game — pick a spot inside a zone)")
    if args.harry and results:
        r = results[0]
        c, w = r["cam_glb"], r["watch_glb"]
        print(f"# {r['overlay']} road: type={r['road']['rd_type']} "
              f"cam_mv={r['cam_mv_type']} flare={r['lens_flare']}")
        if r.get("approx"):
            print(f"# NOTE: {r['approx']}")
        print(f"# game camera (GLB): eye=({c[0]:.3f},{c[1]:.3f},{c[2]:.3f}) "
              f"watch=({w[0]:.3f},{w[1]:.3f},{w[2]:.3f})")
        print(f'--cam {c[0]:.3f},{c[1]:.3f},{c[2]:.3f},'
              f'{w[0]:.3f},{w[1]:.3f},{w[2]:.3f},{r["fovDeg"]:.4f}')


if __name__ == "__main__":
    main()
