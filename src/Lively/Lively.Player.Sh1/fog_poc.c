/* ============================================================================
 * fog_poc.c — UNITY BUILD (the W66 core separation, branch cleanup/fog-poc-split)
 *
 * The engine is physically organized into the sh1_*.c components in
 * this directory — the W87 resync made the layout 1:1 with PoC's
 * src/sh1_*.c (the REALTIME-PREVIEW section moved out of
 * sh1_playback_selfview.c into its own sh1_preview.c TU, exactly like
 * the PoC and the wallpaper twin; the W80/W82/W83 TUs — DMS, glass,
 * acid, smoke, mapData, vcam — joined at the PoC's own stub order).
 * This file stays the SINGLE translation unit every build system
 * compiles (the zig cc Lively player build — SH1_PORT.md 'Verify
 * locally' + CI sh1-app.yml; the lively twin has no Makefile/CMakeLists;
 * the PoC and wallpaper twins compile their own copies of this same
 * TU), so the compiled engine is unchanged by construction:
 *   cat sh1_*.c (in include order) == the pre-split fog_poc.c
 * (byte-identical, md5-proven at split time — W67: both sides
 * c6f9a06de5349fdbb5112a70672ad91b; comments and #include lines aside,
 * the TU text is the same text).
 * ============================================================================ */
#include "sh1_platform.c"
#include "sh1_json.c"
#include "sh1_inflate.c"
#include "sh1_math.c"
#include "sh1_scene.c"
#include "sh1_sh1x_ot.c"
#include "sh1_camdat.c"
#include "sh1_camera.c"
#include "sh1_fog.c"
#include "sh1_env.c"
#include "sh1_gte.c"
#include "sh1_billboard.c"
#include "sh1_snow.c"
#include "sh1_rain.c"
#include "sh1_dms.c"
#include "sh1_fire.c"
#include "sh1_glass.c"     /* W82 (glass): the GLASS particle family (glass.c) — after the fire
                          * (its own RNG/fixed-point helpers; forward-declares the
                          * TU's r2_ratan2 + sh1x_rot_matrix_zxy_neg like the rain) */
#include "sh1_acid.c"      /* W83: the ACID family (acid.c) — the same post-pass
                          * quad architecture as the fire/glass */
#include "sh1_smoke.c"     /* W83: the SMOKE family (smoke.c) */
#include "sh1_raster.c"
#include "sh1_lens_flare.c"
#include "sh1_render.c"
#include "sh1_tvnoise.c"
#include "sh1_fx_pass.c"
#include "sh1_water.c"
#include "sh1_tim_viewer.c"
#include "sh1_playback_selfview.c"
#include "sh1_preview.c"
#include "sh1_hud.c"
#include "sh1_mapdata.c"   /* W80 (MapDataRun): the SH1X.mapData runtime
                              * consumption — after sh1_hud.c (the overlay
                              * legend uses hud_text), before sh1_main.c */
#include "sh1_vcam.c"      /* W82 (camsys): the game's per-tick camera
                              * runtime (vcExecCamera port) — after the
                              * render/self-view components it reuses
                              * (sh1x_rot_matrix_zxy_neg, r2_cam_mat_noise),
                              * before sh1_main.c (--vcam) */
#include "sh1_main.c"
