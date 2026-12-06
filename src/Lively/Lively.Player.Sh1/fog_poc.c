/* ============================================================================
 * fog_poc.c — UNITY BUILD (the W66 core separation, branch cleanup/fog-poc-split)
 *
 * The engine is physically organized into the sh1_*.c components in
 * this directory (the lively twin of PoC's src/sh1_*.c — no sh1_preview.c
 * here; the preview rides inside sh1_playback_selfview.c) — this file's
 * former sections, cut VERBATIM: 22 of the 23 cuts at the original
 * top-level section-banner boundaries (the sh1_hud.c->sh1_main.c cut is a
 * plain function boundary — the pre-split file had no banner there).
 * This file stays the SINGLE translation unit every build system compiles
 * (the zig cc Lively player build — SH1_PORT.md 'Verify locally' + CI
 * sh1-app.yml; the lively twin has no Makefile/CMakeLists; the PoC and
 * wallpaper twins compile their own copies of this same TU), so the
 * compiled engine is unchanged by construction:
 *   cat sh1_*.c (in include order) == the pre-split fog_poc.c
 * (byte-identical, md5-proven at split time; gcc -E -P and the object file
 * are unchanged — comments and #include lines aside, the TU text is the
 * same text).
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
#include "sh1_fire.c"
#include "sh1_raster.c"
#include "sh1_lens_flare.c"
#include "sh1_render.c"
#include "sh1_tvnoise.c"
#include "sh1_fx_pass.c"
#include "sh1_water.c"
#include "sh1_tim_viewer.c"
#include "sh1_playback_selfview.c"
#include "sh1_hud.c"
#include "sh1_main.c"
