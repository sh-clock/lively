/* ==================================================================== */
/* sh1_glyph.h — the Silent Hill 1 (PS1) map-message GLYPH RENDERER port  */
/* ==================================================================== */
/*
 * GROUND TRUTH (the game's own code, replicated 1:1 — every constant
 * below cites the decompilation file:line it came from):
 *
 *   silent-hill-decomp/src/bodyprog/text/text_draw.c        (the engine)
 *   silent-hill-decomp/include/bodyprog/text/text_draw.h    (the tables)
 *
 * The engine draws glyphs as POLY_FT4/SPRT sprite packets into the PS1
 * ordering table (Gfx_StringDraw, text_draw.c:183); this port renders the
 * SAME 12x16 FONT16.TIM glyph atlas directly into the PoC's RGB24
 * framebuffer (the same `fb->rgb` raster the HUD writes — see
 * sh1_hud.c:124-136 hud_glyph's pixel-write convention).
 *
 * THE POSITION LAW (Gfx_StringPositionSet, text_draw.c:142-163):
 *   Gfx_StringPositionSet(x, y) stores g_StringPosition = (x-160, y-112)
 *   (OFFSET_FROM_CENTER_X/Y, text_draw.c:144-145) — CENTER-relative — and
 *   the GPU's drawing offset adds the screen center back at render time.
 *   The game's own table proves the offset is the center of each draw
 *   buffer: env_effects.c:21-38 "Draw areas, and the draw offset at the
 *   centre of each", D_800AE5C0 = {(160,144),(160,368),(480,368)} (NTSC),
 *   i.e. (160, 112) relative to the 320x224 progressive buffer; the
 *   letterbox quads in cutscene_border.c:36-77 span x -160..160, y -112..112
 *   and cover the whole screen.  NET: the x/y passed to Gfx_StringPositionSet
 *   (and to sh1_glyph_string_draw) are TOP-LEFT pixels of the engine-native
 *   320x224 raster (SCREEN_WIDTH 320 / FRAMEBUFFER_HEIGHT_PROGRESSIVE 224,
 *   screen/data.h:11/:17 — the PoC's default --res, sh1_main.c:2097).
 *   Example: Gfx_StringPositionSet(40,178) -> vx=-120, vy=66 -> glyph box
 *   at screen pixel (40,178) (saveload.c:2069 is a real call site).
 *
 * SELFTEST (compiled in, env-gated): set FOGPOC_GLYPH_TEST and call
 * sh1_glyph_selftest().  It loads input/FONT16.TIM (a tracked copy of the
 * game's 1ST/FONT16.TIM), prints the parsed TIM block layout (CLUT block +
 * pixel block), renders the full ASCII glyph range, the 8 STRING_COLORS
 * palette rows and a half-height row into an engine-native 320x224 raster,
 * and writes shots/glyph16_selftest.png.  Run from the repo root, e.g. with
 * a one-file driver:
 *
 *   cat > /tmp/glyph_driver.c <<EOF
 *   extern const char *sh1_main_glb_dir(void);
 *   const char *sh1_main_glb_dir(void) { return 0; }  -- the standalone stub
 *   int sh1_glyph_selftest(void);
 *   int main(void) { return sh1_glyph_selftest(); }
 *   EOF
 *   cc -O2 -std=c99 -Isrc src/sh1_glyph.c /tmp/glyph_driver.c \
 *      -o /tmp/glyph_selftest && FOGPOC_GLYPH_TEST=1 /tmp/glyph_selftest
 *   (the sh1_main_glb_dir stub is required — the W117 rip-dir law added
 *   that extern (sh1_glyph.c:65); without it the documented one-file
 *   driver fails to LINK with an undefined reference.  W103-C.)
 *
 * FOGPOC_GLYPH_TEST=1 uses input/FONT16.TIM; FOGPOC_GLYPH_TEST=<path.TIM>
 * (any value containing '/' or '.') loads that TIM instead.
 *
 * NOTE ON THE PNG WRITER: the PoC's own write_png_rgb (sh1_platform.c:325)
 * is the engine's existing PNG writer but is TU-internal (static) — it
 * cannot be called from a module that must also compile standalone — so the
 * selftest embeds its exact no-zlib stored-deflate fallback branch
 * (sh1_platform.c:365-389) under glyph_-prefixed static names; the output
 * is a genuine 8-bit RGB PNG, byte-verified against an independent decode.
 */
#ifndef SH1_GLYPH_H
#define SH1_GLYPH_H

/* Decode FONT16.TIM (4bpp CLUT, 84-glyph 12x16 atlas) into the glyph atlas.
 * Returns 0 on success, nonzero on any parse/validation failure. */
int sh1_glyph_font16_load(const char *timPath);

/* Bind the raster the glyphs are drawn into: the SAME RGB24 framebuffer
 * the PoC's HUD uses (hud_glyph's `fb->rgb`, w*h*3 bytes, top-left origin —
 * sh1_hud.c:124-136).  [Forced interface deviation, documented in the .c:
 * the PoC has no global/extern framebuffer to reach from a module that
 * must also compile standalone; the HUD's `Frame*` arrives by parameter
 * down the window loops (sh1_main.c:1384/1666/1899 -> sh1_hud.c:235-236).]
 * Pass w, h and the rgb pointer of that frame once per frame (or once at
 * boot for a static raster). */
void sh1_glyph_target_set(int w, int h, unsigned char *rgb);

/* Draw one plain-text line into the bound framebuffer.
 *   text        control-code-free ASCII (message convention: '_' IS the
 *               space — 6px advance, nothing drawn, text_draw.c:241-243;
 *               '!'->'\\' and '&'->'^' glyph remaps, text_draw.c:231-237;
 *               a literal ' ' is a ZERO-advance no-op, text_draw.c:224-330)
 *   displayChars the rollout cutoff: how many GLYPHS are drawn (the
 *               engine's displayLength — "Number of consecutive glyphs to
 *               draw", text_draw.h:141; spaces/wide spaces don't consume
 *               it, text_draw.c:256-258 + :241-249)
 *   colorId     STRING_COLORS index 0..7 (e_StringColorId, text_draw.h:39-51)
 *   posX/posY   the Gfx_StringPositionSet convention (see THE POSITION LAW
 *               above: top-left pixels on the 320x224 engine raster)
 *   halfHeight  the g_SysWork.enableHalfHeightGlyphs law (see the .c: the
 *               glyph quad is (posX, posY*2)..(posX+12, posY*2+30) — the
 *               16-texel-row cell stretched over 30 rows, text_draw.c:270-274)
 */
void sh1_glyph_string_draw(const char *text, int displayChars, int colorId,
                            int posX, int posY, int halfHeight);

/* The glyph cell width = 12 (FONT_12X16_GLYPH_SIZE_X, text_draw.h:23).
 * NOTE: the engine's true per-glyph pen advance is VARIABLE — the
 * FONT_12X16_GLYPH_WIDTHS kerning table (text_draw.c:38-53) — applied
 * inside sh1_glyph_string_draw; 12 is the fixed cell pitch (atlas column
 * stride basis) for external layout arithmetic. */
int sh1_glyph_char_width(void);

/* V47 (W10-E F-N3): the engine's per-glyph PEN ADVANCE for layout
 * arithmetic — the widths-table law the draw walk itself uses
 * (text_draw.c:737-746 maps '!'->'\\' and '&'->'^' BEFORE the table
 * lookup; posX += widths[idx] per drawn glyph + 6 per '_',
 * text_draw.c:270-276 + :241-243). '_' returns FONT_12X16_SPACE_SIZE
 * (6 — the message space advances the pen without a glyph); a char
 * outside the atlas range returns the fixed 12px cell (never hit by
 * walked message lines — the walk emits only table-mapped chars and
 * '_'). This is what g_MapMsg_Widths accumulates per line in the
 * engine, and what the map-message position law centers on. */
int sh1_glyph_char_advance(int c);

/* Env-gated (FOGPOC_GLYPH_TEST) selftest — see the banner comment.  Returns
 * 0 when the gate is off, 0 on success, nonzero on failure. */
int sh1_glyph_selftest(void);

#endif /* SH1_GLYPH_H */
