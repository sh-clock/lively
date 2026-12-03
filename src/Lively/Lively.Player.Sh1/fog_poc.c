/* ============================================================================
 * fog_poc.c — UNITY BUILD (the W66 core separation, branch cleanup/fog-poc-split)
 *
 * The engine is physically organized into src/sh1_*.c components —
 * this file's former sections, cut VERBATIM at the original top-level
 * section-banner boundaries. This file stays the SINGLE translation unit
 * every build system compiles (Makefile / CMakeLists / the Lively player),
 * so the compiled engine is unchanged by construction:
 *   cat src/sh1_*.c (in include order) == the pre-split fog_poc.c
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
#include "sh1_billboard.c"
#include "sh1_snow.c"
#include "sh1_rain.c"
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
