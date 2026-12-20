#!/usr/bin/env python3
"""camera_limup_gate.py — W128-E: the LIM_UP far-view watch clamp gate.

The W126 record left the camera LIM_UP re-emission unfinished: "the
camera_roads.py LIM_UP watch-y clamp port + the ~13-room camera
re-emission (Class A 13/17 = the missing LIM_UP watch-y clamp in the
MODEL... the engine applies vcAdjustWatchYLimitHighWhenFarView on every
VC_RD_LIM_UP_FAR_VIEW_F chase tick; the model emits the unclamped aim)"
(WORKLOG.md, the W124 T17 triage + the W126 REMAINS list). W128-E landed
the port (tools/camera_roads.py _lim_up_watch + the two insertion points
— the CHASE circle watch BEFORE the in-screen bias, the SELF_VIEW
far-watch anchor) and the re-emission; THIS is the gate proving the model
now carries the engine's law verbatim.

WHAT IT GATES
  1. THE LAW (every zone of every overlay table with camera_paths): the
     model's clamp helper is the verbatim vcAdjustWatchYLimitHighWhenFarView
     (vc_main.c:1817-1833, 0x800835E0) --
         max_cam_ang_x = ratan2(cam_y + 5.0, 13.0) - ratan2(112.0, 224.0)
         dist          = vwRet3DLength(watch_x - cam_x, 0, watch_z - cam_z)
         cam_ang_x     = ratan2(cam_y - watch_y, dist)
         if (cam_ang_x > max_cam_ang_x)
             watch_y   = cam_y - dist * tan(max_cam_ang_x)
     (decomp Y-DOWN; gsScreenHeight/2 = 112, sy = SCREEN_GEOM_DIST =
     gsScreenHeight = 224 on the NTSC progressive raster — the module's
     own fov law, camera_roads.py:52-66; the engine's Q4 ofs_y lattice is
     1/16 m, the float model lands inside it) — verified by RECORDING the
     helper's (cam, watch_in, watch_out, cam_mv, flags) at the exact
     pipeline stage the engine clamps (vc_main.c:348-352 sits between
     vcAutoRenewalWatchTgtPosAndAngZ and vcRenewalCamMatAng, so the
     CHASE clamp sees the pre-bias circle watch) and recomputing the law
     independently. At least one clamp must FIRE (no vacuous pass).
  2. THE SCOPE (the engine's own gate, vc_main.c:348-352): the clamp
     fires ONLY for roads whose flags carry VC_RD_LIM_UP_FAR_VIEW_F and
     (the road's cam_mv_type == VC_MV_CHASE or the effective cam_mv_type
     == VC_MV_SELF_VIEW): a SETTLE/FIX_ANG-typed road carrying the flag
     is NOT clamped (synthetic retypes of a real LIM_UP zone — the shipped
     tables carry 444 CHASE + 12 FIX_ANG LIM_UP zones, no SETTLE/SELF_VIEW
     one), and a CHASE road with the flag stripped is not clamped either.
  3. THE ANCHORS (the engine-measured settled watches): THRF9FD zone 11
     (the W126 record's reference — the engine settles far watch
     y = -0.9978; cam y 2.1016, fd 12.46 -> the law's -0.994, inside the
     Q4 lattice) and DRU0100 zone 5 (the W128-E witness — the engine
     settles y = 0.0117 with the LIM_UP road; cam y 1.5625, fd 7.457 ->
     the law's 0.016). Tolerance 0.01 m — the Q4 lattice bound.
  4. THE EMISSION E2E (--glb-dir, optional): every SH1X.cameras entry
     (fixedAngles + zoneCameras) of every room GLB in the dir equals the
     model's fresh settled_camera at the emitted spot/facing/branch
     (tol 2e-4 — the schema's 4-decimal rounding) — the emitted fields
     MATCH the (now clamped) model, the content-side contract.

usage: python3 tools/tests/camera_limup_gate.py [--decomp DIR]
       [--glb-dir DIR]
       (decomp defaults: $SH1_DECOMP or /tmp/sh1_decomp; no glb-dir skips
        the E2E phase — pass the freshly re-emitted corpus)
exit:  0 all PASS, 1 any FAIL
"""
import argparse
import importlib.util
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

spec = importlib.util.spec_from_file_location(
    'camera_roads', os.path.join(ROOT, 'tools', 'camera_roads.py'))
cr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cr)

results = []
def check(name, ok, detail=''):
    results.append([name, ok, detail])
    print(f"{'PASS' if ok else 'FAIL'}  {name}{(' — ' + detail) if detail else ''}")

# the verbatim law, INDEPENDENTLY transcribed from vc_main.c:1817-1833
# (decomp Y-DOWN, floats — the model's settled form; the engine's Q4
# ofs_y = Q4(dist*sin(max)/cos(max)) lattice is 1/16 m)
def engine_law(cam, watch):
    """vcAdjustWatchYLimitHighWhenFarView (vc_main.c:1817-1833)."""
    max_cam_ang_x = math.atan2(cam[1] + 5.0, 13.0) - math.atan2(112.0, 224.0)
    dist = math.hypot(watch[0] - cam[0], watch[2] - cam[2])
    cam_ang_x = math.atan2(cam[1] - watch[1], dist)
    if cam_ang_x > max_cam_ang_x:
        return (watch[0], cam[1] - dist * math.tan(max_cam_ang_x), watch[2])
    return watch


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--decomp', default=os.environ.get(
        'SH1_DECOMP', '/tmp/sh1_decomp'))
    ap.add_argument('--glb-dir', default=None)
    args = ap.parse_args()
    decomp = args.decomp
    if not os.path.isdir(decomp):
        print(f'no decomp checkout at {decomp} (set --decomp or $SH1_DECOMP)')
        return 1

    # ---- phases 1+2: record the helper's every call over the tables -----
    pairs = []          # (cam, watch_in, watch_out, cam_mv, flags)
    real = cr._lim_up_watch
    def recording(road, cam_mv, cam, watch):
        out = real(road, cam_mv, cam, watch)
        pairs.append((cam, watch, out, cam_mv, road.get('flags') or ''))
        return out
    cr._lim_up_watch = recording

    n_tables = 0
    for ov in sorted(os.listdir(os.path.join(decomp, 'src', 'maps'))):
        if not ov.upper().startswith('MAP'):
            continue
        try:
            entries, _ = cr.load_overlay(decomp, ov.upper())
        except SystemExit:
            continue                       # no camera_paths table here
        if not [e for e in entries if not e.get('end')]:
            continue
        n_tables += 1
        for i, e in enumerate(entries):
            if e.get('end'):
                continue
            # the standalone-table policy: the sw-center spot, no bounds
            cr.derive_zone_camera(entries, i, spot=None, bounds=None)
    cr._lim_up_watch = real

    if n_tables == 0:
        check('overlay tables found', False, 'none under src/maps/')
        return 1

    bad_law, fired, gated_calls = [], 0, 0
    for cam, w_in, w_out, mv, flags in pairs:
        gated = ('VC_RD_LIM_UP_FAR_VIEW_F' in flags and
                 mv in ('VC_MV_CHASE', 'VC_MV_SELF_VIEW'))
        if gated:
            gated_calls += 1
        exp = engine_law(cam, w_in) if gated else w_in
        if tuple(round(v, 9) for v in w_out) != tuple(round(v, 9) for v in exp):
            bad_law.append((mv, flags[:40]))
        if gated and w_out != w_in:
            fired += 1
    check(f'the clamp law verbatim on {gated_calls} gated helper calls',
          not bad_law,
          f'{len(bad_law)} divergent' if bad_law else '')
    check('the clamp FIRES on the corpus (no vacuous pass)', fired > 0,
          f'{fired} clamps moved a watch')

    # ---- the SCOPE (synthetic retypes of a real LIM_UP zone) -------------
    entries, _ = cr.load_overlay(decomp, 'MAP2_S00')      # THRF9FD's own
    lim_zone = next(e for e in entries
                    if 'VC_RD_LIM_UP_FAR_VIEW_F' in (e.get('flags') or '')
                    and e['cam_mv_type'] == 'VC_MV_CHASE')
    base = dict(lim_zone)
    scope_bad = []
    # the synthetic probe point: a watch 1 m ABOVE a 2 m camera (the
    # clamp's trigger geometry — cam_ang_x = atan2(1, 5) > max_cam_ang_x)
    PROBE_CAM, PROBE_WATCH = (0.0, -2.0, 0.0), (5.0, -3.0, 0.0)
    for mv in ('VC_MV_SETTLE', 'VC_MV_FIX_ANG'):
        # a retyped road carrying the flag: the engine gate (road
        # cam_mv_type == VC_MV_CHASE || cur == VC_MV_SELF_VIEW) rejects it
        z = dict(base); z['cam_mv_type'] = mv
        w = cr._lim_up_watch(z, mv, PROBE_CAM, PROBE_WATCH)
        if w != PROBE_WATCH:
            scope_bad.append(f'{mv}: clamped without the engine gate')
    # a CHASE road with the flag STRIPPED: no clamp
    z = dict(base)
    z['flags'] = (z.get('flags') or '').replace('VC_RD_LIM_UP_FAR_VIEW_F', '')
    z['flags'] = z['flags'].replace('| ', '').strip()
    w = cr._lim_up_watch(z, 'VC_MV_CHASE', PROBE_CAM, PROBE_WATCH)
    if w != PROBE_WATCH:
        scope_bad.append('flag-stripped CHASE: clamped')
    # the SAME zone UNretyped: the clamp FIRES (the positive control)
    w = cr._lim_up_watch(base, 'VC_MV_CHASE', PROBE_CAM, PROBE_WATCH)
    if w == PROBE_WATCH:
        scope_bad.append('positive control did not clamp')
    check('the engine gate scope (SETTLE/FIX_ANG/stripped: no clamp; '
          'CHASE: clamps)', not scope_bad,
          '; '.join(scope_bad) if scope_bad else '')

    # ---- the anchors (engine-measured settled watches) -------------------
    # THRF9FD z11 (the W126 record): the engine settles far watch y -0.9978
    # GLB (cam y 2.1016 GLB, fd 12.46); the law: -0.994 GLB
    a1 = engine_law((0.0, -2.1016, 0.0), (12.46, -0.8, 0.0))
    check('anchor THRF9FD z11 (engine GLB -0.9978)',
          abs(-a1[1] + 0.9978) <= 0.01, f'law y={-a1[1]:.4f} (GLB)')
    # DRU0100 z5 (the W128-E witness): the engine settles y 0.0117 GLB
    # (cam y 1.5625 GLB, fd 7.457); the law: 0.016 GLB
    a2 = engine_law((0.0, -1.5625, 0.0), (7.457, -0.8, 0.0))
    check('anchor DRU0100 z5 (engine GLB 0.0117)',
          abs(-a2[1] - 0.0117) <= 0.01, f'law y={-a2[1]:.4f} (GLB)')

    # ---- the EMISSION E2E (optional --glb-dir) ---------------------------
    if args.glb_dir:
        e2e_bad, n_room, n_ent = [], 0, 0
        for f in sorted(os.listdir(args.glb_dir)):
            if not f.endswith('.glb'):
                continue
            try:
                d = open(os.path.join(args.glb_dir, f), 'rb').read()
                jlen = struct.unpack_from('<I', d, 12)[0]
                js = json.loads(d[20:20 + jlen])
                cams = js['scenes'][0]['extras']['SH1X']['cameras']
            except Exception:
                continue
            if not cams or not cams.get('zones'):
                continue
            n_room += 1
            zones = [dict(z, flags=z['flags'] or 'VC_RD_NOFLAG')
                     for z in cams['zones']]
            for key in ('fixedAngles', 'zoneCameras'):
                for ent in cams.get(key, []):
                    if not ent.get('spot'):
                        continue
                    n_ent += 1
                    sp = ent['spot']           # GLB (x, z)
                    feet = (sp[0], 0.0, sp[1])
                    road = zones[ent['zone']]
                    if road['cam_mv_type'] == 'VC_MV_FIX_ANG':
                        yaw = cr._norm360(float(road['fix_ang_y']))
                    else:
                        br = ent.get('branch') or {}
                        yaw = (cr.BRANCH_FACING_YAW[br['facing']]
                               if br.get('facing') in cr.BRANCH_FACING_YAW
                               else None)
                        if yaw is None:
                            yaw = 90.0 if cr.zone_long_axis(road) == 'x' else 0.0
                    # the face point: spot + dir(yaw) in decomp, GLB-mapped
                    fx = sp[0] + math.sin(math.radians(yaw))
                    fz = -sp[1] + math.cos(math.radians(yaw))
                    side = (ent.get('branch') or {}).get('side', 1)
                    r = cr.settled_camera(zones, feet, (fx, -fz), side=side)
                    if r is None or 'error' in r:
                        e2e_bad.append(f'{f} z{ent["zone"]}: derivation failed')
                        continue
                    de = max(abs(a - b) for a, b in
                             zip(r['cam_glb'], ent['eye']))
                    dw = max(abs(a - b) for a, b in
                             zip(r['watch_glb'], ent['watch']))
                    if de > 2e-4 or dw > 2e-4:
                        e2e_bad.append(f'{f} z{ent["zone"]} '
                                       f'(eye {de:.5f} watch {dw:.5f})')
        check(f'emitted cameras == the model re-derivation ({n_ent} entries '
              f'in {n_room} rooms)', not e2e_bad,
              '; '.join(e2e_bad[:4]) if e2e_bad else '')

    n_pass = sum(1 for x in results if x[1])
    print(f'\ncamera LIM_UP gate: {n_pass}/{len(results)} PASS')
    return 0 if n_pass == len(results) else 1


if __name__ == '__main__':
    sys.exit(main())
