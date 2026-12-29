/* ==================================================================== */
/* sh1_glyph.c — the Silent Hill 1 (PS1) map-message GLYPH RENDERER port  */
/* ==================================================================== */
/*
 * Ports the glyph-draw default branch of Gfx_StringDraw
 * (silent-hill-decomp/src/bodyprog/text/text_draw.c:183-335) and the
 * FONT16.TIM atlas it renders, from the game's OT packet path into the
 * PoC's RGB24 framebuffer.
 *
 * ENGINE -> RASTER TRANSLATION (no invented values — every constant cited):
 *  - The engine writes an SPRT (code 0x64 — PRIM_RECT|RECT_TEXTURE,
 *    gpu.h:34-46/psyq libgpu.h:322) per glyph: a 12x16 cell at
 *    (posX, posY) center-relative, UV0 = ((idx%21)*12, 240) + CLUT
 *    0x7FD3 + tpage (idx/21)|16 (text_draw.c:297-305).  This port samples
 *    the same texel out of the decoded TIM atlas directly.
 *  - The atlas in VRAM is 256 halfwords wide (4 texture pages x 64
 *    halfwords) x 16 rows at v=0xF0..0xFF (ATLAS_BASE_Y 240,
 *    text_draw.c:186/:300; g_Font16AtlasImg = {u=0, v=240, clut 304,511},
 *    screen/data.c:94; Fs_QueuePostLoadTim's rect override, fs_queue.c:
 *    643-681).  A 4bpp texture page spans 64 halfwords = 256 texels
 *    ("a single row with 4-pixel padding every 21st glyph" — 21*12+4=256,
 *    text_draw.h:137-138), so glyph idx's texel column =
 *    (idx/21)*256 + (idx%21)*12 (u = (idx%21)*12 within the page,
 *    text_draw.c:278/:300; tpage = (idx/21)|16 selects the page,
 *    text_draw.c:281/:305).
 *  - The SPRT is OPAQUE (RECT_BLEND, the semi-transparency flag, is NOT in
 *    the code word — gpu.h:37), modulated: out = texel * color / 128
 *    (MODULATE 2x; the neutral is 0x80 = STRING_COLORS[7] White
 *    (128,128,128), text_draw.c:66 — proof the engine's sprite path is the
 *    /128 modulate).  Ported exactly in the PS1's 5-bit domain:
 *    out5 = clamp((T5 * C8) >> 7, 0, 31), with T5 = the CLUT entry's 5-bit
 *    channel and C8 = the FULL 8-bit STRING_COLORS channel — the packet
 *    color is 8-bit end to end (see glyph_mod5's own W122 citation).
 *  - CLUT entry 0x0000 = a transparent texel (the glyph cell background —
 *    the FONT16 ramp's entry 0 is 0x0000); a texel whose fetched CLUT
 *    VALUE is 0x0000 is skipped — the GPU's own CLUT transparency rule
 *    (swanstation gpu_sw_backend.cpp:124-125: `if (texture_color.bits == 0)
 *    return;` — the CLUT value, NOT the nibble index; for FONT16 only
 *    entry 0 is 0x0000 — decoded and verified — so the skipped texels are
 *    the same either way).  Entries with STP (bit 15) are irrelevant for
 *    an opaque SPRT.
 *  - Pixels are written opaque into the bound RGB24 raster with the HUD's
 *    own convention (row = rgb + py*w*3; p[0]=r p[1]=g p[2]=b, per-pixel
 *    clip — sh1_hud.c:124-136 hud_glyph).  DITHERING: the SPRT/rect path is
 *    NOT dithered (swanstation hardwires rect dithering off,
 *    gpu_sw_backend.cpp:246, even though the font DR_TPAGE of that branch
 *    carries DTD=1, text_draw.c:288-309/:926-946); the half-height POLY_FT4
 *    path IS dithered — the standing E1h draw mode is SetDrawMode(mode,0,1,
 *    32,NULL) (bodyprog_80055028.c:164-165) and the FT4 is a textured,
 *    modulated, non-raw quad (gpu_types.h:92-93 IsDitheringEnabled;
 *    gpu_sw_backend.cpp:31/:133-138). The FT4's tpage word is page|0x10
 *    (bit 9 = 0) and is masked out (gpu_commands.cpp:355-356), so it does
 *    not carry its own dither bit.
 *
 * INTERFACE DEVIATION (forced, exactly one): sh1_glyph_target_set(w,h,rgb).
 * The task interface has no framebuffer parameter, and the PoC has NO
 * global/extern framebuffer to draw into — the HUD's `Frame*` is a LiveApp
 * member passed by pointer down the window loops (sh1_main.c:1903/2287/
 * 2557 -> live_draw_overlay(A) -> `Frame *fb = &A->fb`, sh1_hud.c:241-242).
 * The one extra function binds this module to that same raster (pass
 * fb->w, fb->h, fb->rgb).  The three specified signatures are untouched.
 */
#include "sh1_log.h" /* W155: the canonical log law */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "sh1_glyph.h"

/* W117: the booted-GLB dir accessor (sh1_main.c — the same extern the
 * audio corpus scan rides, sh1_audio.c:557).  NULL means the CWD (the
 * bare-filename boot: the dir part of "ER04FD.glb" is "."). */
extern const char *sh1_main_glb_dir(void);

/* ==================================================================== */
/* THE PORTED ENGINE TABLES                                              */
/* ==================================================================== */

/* Glyph widths of the 12x16 font. Used for kerning.
 * text_draw.c:37-53 — the non-PAL (USA) branch, text_draw.c:48-51, 84
 * entries = FONT_12X16_GLYPH_COUNT (text_draw.h:22).  Index = char - '\''
 * (GLYPH_TABLE_ASCII_OFFSET, text_draw.h:33).  Cross-check: idx 56 ('_')
 * = 0 — the message space never draws a glyph, matching the '_' branch
 * (text_draw.c:241-243). */
#define GLYPH_TABLE_ASCII_OFFSET 39 /* '\'' text_draw.h:33 */
#define FONT_12X16_GLYPH_COUNT   84  /* text_draw.h:22 */
#define FONT_12X16_SIZE_X        12  /* FONT_12X16_GLYPH_SIZE_X text_draw.h:23 */
#define FONT_12X16_SIZE_Y        16  /* FONT_12X16_GLYPH_SIZE_Y text_draw.h:24 */
#define FONT_12X16_SPACE_SIZE      6 /* FONT_12X16_SPACE_SIZE  text_draw.h:25 */
#define FONT_12X16_COLUMNS        21 /* FONT_12X16_ATLAS_COLUMN_COUNT (84/4)
                                         text_draw.h:26 */
#define FONT_12X16_PAGE_TEXELS   256 /* one 4bpp texture page = 64 halfwords
                                         = 256 texels (see the banner) */
static const uint8_t FONT_12X16_GLYPH_WIDTHS[FONT_12X16_GLYPH_COUNT] = {
    3,  7,  7,  11, 11, 4,  10, 4,  6,  10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 4,  4,
    10, 11, 10, 8,  13, 12, 12, 12, 13, 11, 11, 13, 12, 9,  9,  12, 12, 13, 12, 13, 11,
    13, 12, 10, 11, 13, 12, 12, 12, 11, 12, 6,  4,  6,  8,  0,  3,  9,  10, 9,  9,  9,
    7,  11, 11, 6,  6,  10, 6,  13, 11, 10, 11, 10, 8,  8,  7,  10, 10, 12, 10, 10, 9
};

/* STRING_COLORS — the e_StringColorId table (text_draw.c:55-67, non-PAL
 * branch :58-66; COLOR_RGBC packs PRIM_RECT|RECT_TEXTURE as the SPRT code
 * word — irrelevant for the raster, only the RGB is ported).  Indices:
 * e_StringColorId, text_draw.h:39-51 (0 Gold .. 7 White, Count 8). */
#define STRING_COLOR_COUNT 8 /* StringColorId_Count, text_draw.h:50 */
static const uint8_t STRING_COLORS[STRING_COLOR_COUNT][3] = {
    { 160, 128,  64 }, /* 0 StringColorId_Gold        text_draw.c:59 */
    {  32,  32,  32 }, /* 1 StringColorId_DarkGrey    text_draw.c:60 */
    {  24, 128,  40 }, /* 2 StringColorId_Green       text_draw.c:61 */
    {   8, 184,  96 }, /* 3 StringColorId_Nuclear     text_draw.c:62 */
    { 128,   0,   0 }, /* 4 StringColorId_Red         text_draw.c:63 */
    {  24, 128,  40 }, /* 5 StringColorId_GreenUnused text_draw.c:64 */
    { 100, 100, 100 }, /* 6 StringColorId_LightGrey   text_draw.c:65 */
    { 128, 128, 128 }  /* 7 StringColorId_White        text_draw.c:66 */
};

/* The position law (Gfx_StringPositionSet, text_draw.c:142-163):
 * caller x/y -> center-relative (x-160, y-112) — OFFSET_FROM_CENTER_X 160 /
 * OFFSET_FROM_CENTER_Y 112, text_draw.c:144-145.  The GPU drawing offset is
 * the draw-buffer center — env_effects.c:21-38 ("Draw areas, and the draw
 * offset at the centre of each" :21; the areas {0,32,320,224} / {0,256,
 * 320,224} :22-26 — the two display buffers of GsDefDispBuff2(0,32,0,256),
 * draw.c:40; D_800AE5C0 = {(160,144),(160,368),(480,368)} :28-38 — the
 * CENTERS of those areas, e.g. 32+224/2 = 144) — so primitive (0,0) is
 * the screen center, y in [-112,111] (SCREEN_FRAMEBUFFER_EDGE_TOP/-112,
 * _BOTTOM/+112, screen/data.h:53-54).  On the engine-native 320x224
 * raster the caller x/y ARE the glyph box's top-left pixels (the two
 * constants cancel).  The engine's own full-screen letterbox quads use
 * exactly this center-origin space (cutscene_border.c:36-77, x -160..160,
 * y -112..112). */
#define SCREEN_CENTER_X 160 /* OFFSET_FROM_CENTER_X, text_draw.c:144     */
#define SCREEN_CENTER_Y 112 /* OFFSET_FROM_CENTER_Y, text_draw.c:145     */

/* Gfx_StringDraw's local defines (text_draw.c:185-186). */
#define WIDE_SPACE_SIZE 10 /* the '\v' advance, text_draw.c:246-248 */
#define ATLAS_BASE_Y  240 /* the atlas texel row base (= v0 0xF0,
                             text_draw.c:186/:280/:300) */

/* ==================================================================== */
/* MODULE STATE                                                          */
/* ==================================================================== */
static uint8_t  g_glyphAtlas[FONT_12X16_SIZE_Y * 4 * FONT_12X16_PAGE_TEXELS];
                            /* 16 rows x 1024 texels of 4bpp-expanded indices */
static uint16_t g_glyphClut[16];
static int      g_glyphLoaded;

/* the bound raster (the HUD's framebuffer — see the .c banner) */
static uint8_t *g_glyphFbRgb;
static int      g_glyphFbW, g_glyphFbH;

/* parsed TIM layout, kept for the selftest's printout (the loader
 * verification requested in the port task) */
static int g_glyphTimClutX, g_glyphTimClutY, g_glyphTimClutW, g_glyphTimClutH;
static int g_glyphTimPixX, g_glyphTimPixY, g_glyphTimPixHW, g_glyphTimPixH;
static long g_glyphTimBytes;

/* own whole-file reader (the PoC's read_whole_file is TU-internal to
 * sh1_platform.c; same read discipline, distinct static name) */
static uint8_t *glyph_read_file(const char *path, long *lenOut) {
    struct stat rst;
    FILE *f;
    long sz;
    uint8_t *d;
    if (stat(path, &rst) != 0 || !S_ISREG(rst.st_mode)) return NULL;
    f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    d = (uint8_t *)malloc((size_t)sz);
    if (!d) { fclose(f); return NULL; }
    if (fread(d, 1, (size_t)sz, f) != (size_t)sz) { free(d); fclose(f); return NULL; }
    fclose(f);
    if (lenOut) *lenOut = sz;
    return d;
}

/* ==================================================================== */
/* W117: the FONT16.TIM PATH LAW — the rip-dir probe order.               */
/*                                                                        */
/* THE BUG (the owner's log): "glyph16 input/anim/FONT16.TIM: cannot read  */
/* file" printed 3x before the load succeeds — sh1_main.c's probe loop   */
/* (:528-544) probed the PoC-repo layouts (input/anim, input, .) before   */
/* the booted-GLB dir, so a RIP-layout boot (the GLB beside glbs_chara/, */
/* the TIM assets under <glbdir>/TIM/) logged 3 failures before the      */
/* 4th probe hit.  THE LAW (the disc layout, file_table.USA.inc:8):       */
/* FONT16.TIM is 1ST/FONT16.TIM — the ripper's TIM staging carries it as  */
/* <glbdir>/TIM/FONT16.TIM (the rip's own TIM/ dir law) or beside the    */
/* GLB itself.  THE FIX: the loader resolves the path INTERNALLY — the    */
/* rip-dir law FIRST (the booted GLB's TIM/, the GLB's own dir, the       */
/* 1ST/ disc law, the CWD-relative rip staging), the caller's own path    */
/* and the legacy PoC-repo layouts last — so ONE call resolves and ONE    */
/* clean line prints.  The failure line is latched once per process      */
/* (the sh1_main loop may call up to 4x; the owner's log counted 3).     */
/* ==================================================================== */
static int glyph_tim_find(const char *given, char *out, size_t outSz) {
    /* W122: the caller-given value may be a FULL FILE PATH — the selftest
     * contract (sh1_glyph.h:48-49: FOGPOC_GLYPH_TEST=<path.TIM> loads that
     * TIM) and sh1_main.c's probe loop (:504) both pass one.  Appending
     * /FONT16.TIM to it probed <path.TIM>/FONT16.TIM — never a file — and
     * the walk then silently fell through to the input/ layouts (the WRONG
     * file: a FOGPOC_GLYPH_TEST copy loaded input/FONT16.TIM instead).
     * Stat the given value FIRST: a regular file is used verbatim;
     * everything else stays a DIRECTORY candidate below (the documented
     * probe order is otherwise unchanged). */
    if (given && given[0]) {
        struct stat gst;
        if (stat(given, &gst) == 0 && S_ISREG(gst.st_mode)) {
            snprintf(out, outSz, "%s", given);
            return 1;   /* the given file IS the candidate                 */
        }
    }
    /* the booted GLB dir — "." (the CWD) when the accessor says NULL    */
    const char *glbDir = sh1_main_glb_dir();
    if (!glbDir || !glbDir[0]) glbDir = ".";
    const char *cands[9];
    int n = 0;
    static char timDir[600], baseDir[600], fstDir[600];
    snprintf(timDir, sizeof timDir, "%s/TIM", glbDir);   /* the rip law  */
    snprintf(baseDir, sizeof baseDir, "%s", glbDir);
    snprintf(fstDir, sizeof fstDir, "%s/1ST", glbDir);   /* the disc law
                                 * (1ST/FONT16.TIM, file_table.USA.inc:8) */
    cands[n++] = timDir;      /* <glbdir>/TIM/  — the rip's TIM staging    */
    cands[n++] = baseDir;     /* <glbdir>/     — beside the booted GLB    */
    cands[n++] = fstDir;      /* <glbdir>/1ST/ — the disc file's own dir  */
    cands[n++] = "TIM";      /* TIM/ relative to the working dir (rip)   */
    cands[n++] = "1ST";      /* 1ST/ relative to the working dir (disc) */
    if (given && given[0]) cands[n++] = given;  /* the caller's own probe
                                 * (a DIRECTORY here — a regular file was
                                 * consumed by the W122 file-first check) */
    cands[n++] = "input/anim";   /* the legacy PoC repo layouts — the    */
    cands[n++] = "input";
    cands[n++] = ".";
    for (int i = 0; i < n; i++) {
        snprintf(out, outSz, "%s/FONT16.TIM", cands[i]);
        struct stat st;
        if (stat(out, &st) == 0 && S_ISREG(st.st_mode))
            return 1;      /* the first readable candidate wins            */
    }
    return 0;
}

/* ==================================================================== */
/* THE TIM LOADER — a real 4bpp/CLUT parse of FONT16.TIM                 */
/* ==================================================================== */
/* Mirrors the game's own load path: ReadTIM reads ONE clut block + ONE
 * pixel block (Fs_QueuePostLoadTim, fs_queue.c:643-681) and LoadImage
 * transfers the pixel block's 256-halfword x 16-row rect into VRAM at
 * g_Font16AtlasImg's override rect (screen/data.c:94); the trailing 196
 * bytes of the file (a second, truncated TIM image) are never read — our
 * loader likewise consumes only the first clut + pixel block.
 * The parse/validation discipline follows the PoC's existing TIM decoder
 * (sh1_tim_viewer.c:12-118: magic/flag gates, block bounds vs the file
 * length, "w counts VRAM halfwords" -> texel width = pw*4 for 4bpp,
 * nibble order = 4 texels/halfword, low nibble first — verified against
 * the game atlas by decoding 'A','S','\\','^' as ASCII art). */
int sh1_glyph_font16_load(const char *timPath)
{
    char resolved[600];
    long len = 0;
    uint8_t *d;
    uint32_t magic, flag, blen, plen;
    uint16_t cx, cy, cw, ch, px, py, pw, ph;
    size_t p;

    /* W117: resolve the path through the rip-dir law FIRST (see
     * glyph_tim_find's banner) — one call, one clean log line. */
    if (!glyph_tim_find(timPath, resolved, sizeof resolved)) {
        static int s_failReported = 0;   /* once per process (the sh1_main
         * probe loop may call up to 4x — the owner's log counted 3      */
        if (!s_failReported) {
            s_failReported = 1;
            LOG_WARN("glyph16: FONT16.TIM not found (probed the rip "
                    "law <glbdir>/TIM|<glbdir>|<glbdir>/1ST|TIM|1ST, then "
                    "%s, input/anim, input, .)\n", timPath ? timPath : "-");
        }
        return 1;
    }
    d = glyph_read_file(resolved, &len);
    if (!d) {
        static int s_failReported2 = 0;
        if (!s_failReported2) {
            s_failReported2 = 1;
            LOG_ERR("glyph16: FONT16.TIM unreadable at %s\n", resolved);
        }
        return 1;
    }
    /* the ONE clean success line — the resolved path + the file size    */
    LOG_INFO("glyph16: FONT16.TIM loaded from %s (%ld bytes)\n", resolved, len);
    if (len < 8) {
        LOG_ERR("glyph16 %s: truncated header (%ld bytes)\n", resolved, len);
        free(d);
        return 1;
    }
    memcpy(&magic, d, 4);
    memcpy(&flag, d + 4, 4);
    if (magic != 0x10u) { /* the TIM magic (sh1_tim_viewer.c:14) */
        LOG_ERR("glyph16 %s: bad TIM magic %08x\n", resolved, magic);
        free(d);
        return 1;
    }
    if ((flag & 3u) != 0u) { /* must be PMODE=0: 4bpp (flag 0x8, the file's own) */
        LOG_ERR("glyph16 %s: not a 4bpp TIM (flag %08x)\n", resolved, flag);
        free(d);
        return 1;
    }
    if ((flag & 8u) == 0u) { /* must carry a CLUT block */
        LOG_ERR("glyph16 %s: no CLUT block (flag %08x)\n", resolved, flag);
        free(d);
        return 1;
    }

    /* --- the CLUT block: [bnum][dx,dy][w,h][w*h u16 entries] --- */
    p = 8;
    if ((size_t)len < p + 12) {
        LOG_ERR("glyph16 %s: truncated CLUT block header\n", resolved);
        free(d);
        return 1;
    }
    memcpy(&blen, d + p, 4);
    memcpy(&cx, d + p + 4, 2); memcpy(&cy, d + p + 6, 2);
    memcpy(&cw, d + p + 8, 2); memcpy(&ch, d + p + 10, 2);
    if ((uint64_t)blen < 12ull + 2ull * cw * ch ||
        (uint64_t)p + blen > (uint64_t)len) {
        LOG_ERR("glyph16 %s: CLUT block (%u bytes) exceeds file (%ld)\n",
                resolved, blen, len);
        free(d);
        return 1;
    }
    if ((int)cw * (int)ch < 16) { /* the 4bpp font needs 16 entries */
        LOG_ERR("glyph16 %s: CLUT too small (%ux%u)\n", resolved,
                (unsigned)cw, (unsigned)ch);
        free(d);
        return 1;
    }
    for (int i = 0; i < 16; i++)
        memcpy(&g_glyphClut[i], d + p + 12 + (size_t)i * 2, 2);
    g_glyphTimClutX = cx; g_glyphTimClutY = cy;
    g_glyphTimClutW = cw; g_glyphTimClutH = ch;

    /* --- the pixel block: [bnum][dx,dy][w,h][w*h/2 bytes] ---
     * w counts VRAM halfwords (RECT units — LoadImage's rect, fs_queue.c:
     * 672-674): 256 hw = 512 bytes/row = 1024 texels at 4bpp, h = 16
     * rows — exactly the 4-tpage atlas the engine addresses via tpage
     * (idx/21)|16, v 0xF0..0xFF (text_draw.c:280-283/:300). */
    p += blen;
    if ((size_t)len < p + 12) {
        LOG_ERR("glyph16 %s: truncated pixel block header\n", resolved);
        free(d);
        return 1;
    }
    memcpy(&plen, d + p, 4);
    memcpy(&px, d + p + 4, 2); memcpy(&py, d + p + 6, 2);
    memcpy(&pw, d + p + 8, 2); memcpy(&ph, d + p + 10, 2);
    if ((int)pw * 4 < 4 * FONT_12X16_PAGE_TEXELS || (int)ph < FONT_12X16_SIZE_Y) {
        /* the atlas must cover 4 pages x 256 texels x 16 rows */
        LOG_ERR("glyph16 %s: pixel block %ux%u is not a FONT16 atlas "
                        "(need %d x %d texels)\n",
                resolved, (unsigned)(pw * 4), (unsigned)ph,
                4 * FONT_12X16_PAGE_TEXELS,
                FONT_12X16_SIZE_Y);
        free(d);
        return 1;
    }
    if ((uint64_t)p + 12 + 2ull * pw * FONT_12X16_SIZE_Y > (uint64_t)len) {
        LOG_ERR("glyph16 %s: pixel block (%ux%u) exceeds file (%ld)\n",
                resolved, (unsigned)pw, (unsigned)ph, len);
        free(d);
        return 1;
    }
    (void)plen; /* advisory-only, like the PoC's decoder (sh1_tim_viewer.c:117) */

    /* decode 16 rows x 1024 texels of 4bpp indices; row stride = pw*2
     * bytes, 4 texels per halfword, LOW nibble first (sh1_tim_viewer.c:
     * 107-112 — the same packing this file's ASCII-art verification used) */
    for (int ty = 0; ty < FONT_12X16_SIZE_Y; ty++) {
        for (int tx = 0; tx < 4 * FONT_12X16_PAGE_TEXELS; tx++) {
            size_t byteOff = p + 12 + (size_t)ty * pw * 2 + (size_t)(tx >> 2) * 2;
            uint16_t hw;
            memcpy(&hw, d + byteOff, 2);
            g_glyphAtlas[(size_t)ty * 4 * FONT_12X16_PAGE_TEXELS + tx] =
                (uint8_t)((hw >> ((tx & 3) * 4)) & 0xF);
        }
    }
    g_glyphTimPixX = px;  g_glyphTimPixY = py;
    g_glyphTimPixHW = pw;  g_glyphTimPixH = ph;
    g_glyphTimBytes = len;
    g_glyphLoaded = 1;
    free(d);
    return 0;
}

/* ==================================================================== */
/* THE RASTER TARGET + PIXEL WRITES                                       */
/* ==================================================================== */
void sh1_glyph_target_set(int w, int h, unsigned char *rgb)
{
    g_glyphFbW = w; g_glyphFbH = h; g_glyphFbRgb = rgb;
}

/* one texel of glyph `idx` (cell column gx 0..11, row gy 0..15):
 * the atlas position derived in the banner — page (idx/21)*256 texels +
 * column (idx%21)*12 (text_draw.c:278/:281/:300/:305) */
static uint8_t glyph_texel(int idx, int gx, int gy)
{
    int tx = (idx / FONT_12X16_COLUMNS) * FONT_12X16_PAGE_TEXELS +
             (idx % FONT_12X16_COLUMNS) * FONT_12X16_SIZE_X + gx;
    return g_glyphAtlas[(size_t)gy * 4 * FONT_12X16_PAGE_TEXELS + tx];
}

/* MODULATE 2x in the PS1's 5-bit domain: out5 = clamp((T5*C8)>>7, 0, 31)
 * (the neutral C8=128 <-> STRING_COLORS 128 — White (128,128,128),
 * text_draw.c:66 — is the identity, (31*128)>>7 = 31, pinning the /128
 * modulate).  W122: C8 is the FULL 8-bit packet color, NOT a pre-truncated
 * 5-bit one — swanstation's software backend (the reference GPU):
 * DrawRectangle unpacks the packet color at 8 bits (UnpackColorRGB24,
 * gpu_sw_backend.cpp:224) and passes r/g/b to ShadePixel verbatim
 * (:246-247); ShadePixel's modulate index is (texture_color.r * color_r)
 * >> 4 (:136-138) and the LUT computes clamp((value + DITHER_MATRIX[i][j])
 * >> 3, 0, 31) (ComputeDitherLUT, :69-70) with rects hardwired
 * dithering_enable=false (:246 — dither row/col 2/3, DITHER_MATRIX[2][3]
 * = 0, gpu_types.h:207-210), so the net is (T5*C8)>>7 clamped.  The LUT
 * is 512 wide because the index runs to (31*255)>>4 = 494
 * (gpu_sw_backend.h:19-20) — proof the color is not pre-truncated (a
 * 5-bit color would cap the index at (31*31)>>4 = 60).  LightGrey 100 —
 * the one STRING_COLORS channel where it shows — is (31*100)>>7 = 24
 * (the old (31*(100>>3))>>4 = 23).  The 5-bit result carries to the
 * PoC's 8-bit raster with <<3. */
static unsigned glyph_mod5(unsigned t5, unsigned color8)
{
    unsigned v = (t5 * color8) >> 7;
    if (v > 31u) v = 31u;
    return v << 3;
}

/* the half-height POLY_FT4's DITHER (swanstation gpu_types.h:207-210
 * DITHER_MATRIX, gpu_sw_backend.cpp:69-70/:133-138): the textured,
 * modulated, non-raw quad takes the ordered dither from the standing E1h
 * draw mode SetDrawMode(mode,0,1,32,NULL) (bodyprog_80055028.c:164-165),
 * while the SPRT/rect path is hardwired off (:246). The font DR_TPAGE's
 * DTD=1 belongs to the mutually-exclusive SPRT branch (text_draw.c:
 * 288-309/:926-946); the FT4 tpage word is page|0x10 and is masked out
 * (gpu_commands.cpp:355-356), so it does not carry its own dither bit.
 * The LUT index is (T5*C8)>>4; the result is
 * clamp((index + D[y&3][x&3]) >> 3, 0, 31). */
static const int kGlyphDither[4][4] = {
    { -4,  0, -3,  1 },
    {  2, -2,  3, -1 },
    { -3,  1, -4,  0 },
    {  3, -1,  2, -2 },
};

static unsigned glyph_mod5_dither(unsigned t5, unsigned color8,
                                 int x, int y)
{
    unsigned v = (t5 * color8) >> 4;
    int q = (int)v + kGlyphDither[y & 3][x & 3];
    q >>= 3;
    if (q < 0) q = 0;
    if (q > 31) q = 31;
    return (unsigned)q << 3;
}

/* the HUD's own pixel-write convention (sh1_hud.c:131-141): RGB24 row
 * rgb + py*w*3, opaque store, per-pixel clip */
static void glyph_put_px(int x, int y, unsigned r8, unsigned g8, unsigned b8)
{
    uint8_t *p;
    if (x < 0 || y < 0 || x >= g_glyphFbW || y >= g_glyphFbH) return;
    p = g_glyphFbRgb + ((size_t)y * (size_t)g_glyphFbW + (size_t)x) * 3;
    p[0] = (uint8_t)r8; p[1] = (uint8_t)g8; p[2] = (uint8_t)b8;
}

/* one glyph cell, all 12x16 texels — the SPRT branch
 * (text_draw.c:288-309: setWHFast(12,16), setXY0Fast(posX,posY),
 * setUV0AndClutSum(u, 240, 0x7FD3) with 0x7FD3 = getClut(304,511)
 * (psyq libgpu.h:263 getClut(x,y) = (y<<6)|((x>>4)&0x3f) — demystifying
 * text_draw.c:300's "TODO: Demagic CLUT arg" — + g_Font16AtlasImg's
 * clutX/Y 304/511, screen/data.c:94) */
static void glyph_draw_cell(int idx, int sx, int sy,
                            unsigned colR, unsigned colG, unsigned colB)
{
    for (int ty = 0; ty < FONT_12X16_SIZE_Y; ty++) {
        for (int tx = 0; tx < FONT_12X16_SIZE_X; tx++) {
            unsigned n = glyph_texel(idx, tx, ty);
            uint16_t c = g_glyphClut[n];
            if (c == 0u) continue; /* the GPU's CLUT transparency rule: the
                                    * fetched VALUE 0x0000 is the hole
                                    * (swanstation gpu_sw_backend.cpp:124-125
                                    * — texture_color.bits, not the index) */
            glyph_put_px(sx + tx, sy + ty,
                         glyph_mod5(c & 31u, colR),
                         glyph_mod5((c >> 5) & 31u, colG),
                         glyph_mod5((c >> 10) & 31u, colB));
        }
    }
}

/* the half-height branch (text_draw.c:261-286): the POLY_FT4 quad
 *   (posX, posY*2) .. (posX+12, posY*2+30) mapping the cell's v range
 * 0xF0..0xFF over 30 screen rows (text_draw.c:270-274 + :280-283) — the
 * 16 texel rows are STRETCHED over a 30-row box (the engine's own law;
 * on the interlaced 448-row screens this is the fix that restores the
 * 16-game-row glyph height).  W122: the v law is the GPU's own polygon
 * DDA, not nearest-rounding.  The quad splits into triangles (v0,v1,v2)
 * + (v2,v1,v3) (swanstation gpu_sw_backend.cpp:36-38); BOTH seed their
 * attribute DDA at the core vertex — the leftmost-x vertex after the
 * y-sort, the BL corner (posX, posY*2+30), v=0xFF — with the +0.5-texel
 * bias (ig.v = (v<<12 + 2048)<<12, DrawTriangle :491-492) and step
 * dv_dy = +0.5 texel/row EXACTLY (CalcIDeltas :315-316: 180*4096/360 =
 * 2048 Q12, no truncation for this geometry; dv_dx = 0 — u is the same
 * plane, 1:1), and DrawSpan evaluates at the integer pixel row,
 * truncating >>24 (:392-393):  v(r) = trunc(240.5 + 0.5r)  ->  texel
 * row ty = trunc(0.5 + 0.5r) = (r+1)/2 — the same +0.5-bias
 * integer-lattice law as the PoC's own audited rasterizer
 * (sh1_raster.c:372-396).  The old (r*16+15)/30 (nearest) matched only
 * r<=15 and sat one row high at r=16,18,..,28; the pixel-center
 * (r*16+8)/30 is wrong at r=1,3,5,22,24,26,28.  X and the per-glyph
 * widths are unchanged (text_draw.c:270-276). */
static void glyph_draw_half(int idx, int sx, int quadTopY,
                            unsigned colR, unsigned colG, unsigned colB)
{
    for (int r = 0; r < 30; r++) { /* the quad's 30-row span */
        int ty = (r + 1) / 2; /* the DDA law: trunc(0.5 + 0.5r) — above */
        for (int tx = 0; tx < FONT_12X16_SIZE_X; tx++) {
            unsigned n = glyph_texel(idx, tx, ty);
            uint16_t c = g_glyphClut[n];
            if (c == 0u) continue; /* the CLUT VALUE 0x0000 is the hole —
                                    * the same gpu_sw_backend.cpp:124-125
                                    * rule as glyph_draw_cell above */
            glyph_put_px(sx + tx, quadTopY + r,
                         glyph_mod5_dither(c & 31u, colR,
                                           sx + tx, quadTopY + r),
                         glyph_mod5_dither((c >> 5) & 31u, colG,
                                           sx + tx, quadTopY + r),
                         glyph_mod5_dither((c >> 10) & 31u, colB,
                                           sx + tx, quadTopY + r));
        }
    }
}

/* ==================================================================== */
/* Gfx_StringDraw — the default-branch port (text_draw.c:183-335)         */
/* ==================================================================== */
void sh1_glyph_string_draw(const char *text, int displayChars, int colorId,
                            int posX, int posY, int halfHeight)
{
    static int warnedLoad, warnedId;
    const unsigned char *s;
    int vx, vy, sx, sy, sizeCpy;
    unsigned colR, colG, colB;

    if (!text) return;
    if (!g_glyphLoaded) {
        if (!warnedLoad) {
            warnedLoad = 1;
            LOG_WARN("glyph16: font not loaded "
                            "(sh1_glyph_font16_load first)\n");
        }
        return;
    }
    if (colorId < 0 || colorId >= STRING_COLOR_COUNT) {
        if (!warnedId) {
            warnedId = 1;
            LOG_ERR("glyph16: colorId %d out of range 0..%d, "
                            "clamped to White\n", colorId, STRING_COLOR_COUNT - 1);
        }
        colorId = 7; /* StringColorId_White, text_draw.h:48 */
    }
    colR = STRING_COLORS[colorId][0];
    colG = STRING_COLORS[colorId][1];
    colB = STRING_COLORS[colorId][2];

    /* Gfx_StringPositionSet (text_draw.c:142-163): center-relative storage
     * (x-160, y-112) + the GPU's center drawing offset
     * (env_effects.c:21-38) = identity on the engine-native 320x224
     * raster: the glyph box lands at the caller's (posX, posY). */
    vx = posX - SCREEN_CENTER_X;
    vy = posY - SCREEN_CENTER_Y;
    sx = SCREEN_CENTER_X + vx; /* = posX (see the position law above) */
    sy = SCREEN_CENTER_Y + vy; /* = posY */

    /* Gfx_StringDraw's loop (text_draw.c:224-331) — branch order and
     * semantics preserved exactly, including the quirks:
     *   '_'  = the 6px message space (text_draw.c:241-243)
     *   '\v' = the 10px wide space (WIDE_SPACE_SIZE, text_draw.c:246-248)
     *   '\x01' = posX-- (text_draw.c:251-253)
     *   ' '   = falls through every branch: ZERO advance, invisible
     *           (text_draw.c:224-330 — the engine draws spaces as '_')
     *   '\n'  = posX = line start, posY += 16 (text_draw.c:312-315)
     *   1..7  = in-line STRING_COLORS switch (text_draw.c:318-321)
     *   '\0'  = terminator (text_draw.c:324-327)
     * Only a DRAWN glyph consumes the displayLength budget
     * (sizeCpy--, text_draw.c:256-258) — the rollout cutoff counts
     * glyphs, not spaces. */
    s = (const unsigned char *)text;
    sizeCpy = displayChars;
    /* W210: the engine adds each glyph packet with addPrim (a HEAD insert)
     * and the OT walk is LIFO — the LAST (rightmost) glyph is drawn FIRST
     * and the LEFTMOST glyph wins any overlap. The old port drew the cells
     * in walk order (leftmost first), so a later glyph's non-transparent
     * texel overwrote the earlier one wherever two 12-px cells share a
     * pixel. Collect the drawn glyphs and emit them in reverse. */
    struct { int idx, x, y; unsigned r, g, b; } draws[512];
    int nDraws = 0;
    while (sizeCpy > 0) {
        unsigned charCode = *s;

        /* text_draw.c:231-237: '!' and '&' have no atlas glyphs — remap
         * to the representative '\\' and '^' cells. */
        if (charCode == '!') charCode = '\\';
        else if (charCode == '&') charCode = '^';

        if (charCode == '_') {
            sx += FONT_12X16_SPACE_SIZE;          /* text_draw.c:241-243 */
        } else if (charCode == '\v') {
            sx += WIDE_SPACE_SIZE;                /* text_draw.c:246-248 */
        } else if (charCode == '\x01') {
            sx--;                                 /* text_draw.c:251-253 */
        } else if (charCode >= (unsigned)GLYPH_TABLE_ASCII_OFFSET &&
                   charCode <= (unsigned)'z') {  /* text_draw.c:256 */
            int glyphIdx = (int)charCode - GLYPH_TABLE_ASCII_OFFSET;
            sizeCpy--;                            /* text_draw.c:258 */
            if (nDraws < (int)(sizeof(draws) / sizeof(draws[0]))) {
                draws[nDraws].idx = glyphIdx;
                draws[nDraws].x = sx;
                draws[nDraws].y = halfHeight
                    ? SCREEN_CENTER_Y + vy * 2 : sy;
                draws[nDraws].r = colR;
                draws[nDraws].g = colG;
                draws[nDraws].b = colB;
                nDraws++;
            } else if (halfHeight) {
                /* the 400-glyph budget never reaches this; an overflow is
                 * drawn immediately = the LIFO head, then the first 512
                 * reverse below — still the engine's order. */
                glyph_draw_half(glyphIdx, sx, SCREEN_CENTER_Y + vy * 2,
                                colR, colG, colB);
            } else {
                glyph_draw_cell(glyphIdx, sx, sy, colR, colG, colB);
            }
            sx += FONT_12X16_GLYPH_WIDTHS[glyphIdx]; /* text_draw.c:298 */
        } else if (charCode == '\n') {
            sx = SCREEN_CENTER_X + (posX - SCREEN_CENTER_X); /* line start:
                g_StringPositionX1 (text_draw.c:314, set at :150) */
            vy += FONT_12X16_SIZE_Y;              /* text_draw.c:315 */
            sy = SCREEN_CENTER_Y + vy;
        } else if (charCode > 0u && charCode <= 7u) { /* text_draw.c:318-321 */
            colR = STRING_COLORS[charCode][0];
            colG = STRING_COLORS[charCode][1];
            colB = STRING_COLORS[charCode][2];
        } else if (charCode == '\0') {
            break;                                /* text_draw.c:324-327 */
        }
        s++;
    }
    /* the OT walk: the last-added glyph is drawn first (the head insert),
     * the leftmost last — it wins the overlap. */
    for (int i = nDraws - 1; i >= 0; i--) {
        if (halfHeight)
            glyph_draw_half(draws[i].idx, draws[i].x, draws[i].y,
                           draws[i].r, draws[i].g, draws[i].b);
        else
            glyph_draw_cell(draws[i].idx, draws[i].x, draws[i].y,
                            draws[i].r, draws[i].g, draws[i].b);
    }
}

int sh1_glyph_char_width(void)
{
    return FONT_12X16_SIZE_X; /* 12 — FONT_12X16_GLYPH_SIZE_X, text_draw.h:23 */
}

/* V47 (W10-E F-N3): the per-glyph pen advance — the widths-table law the
 * engine's draw walk uses (the '!'/'&' mapping at text_draw.c:737-746
 * precedes the table lookup; posX += widths[idx] per drawn glyph,
 * text_draw.c:270-276; '_' advances 6 with no glyph, :241-243).
 * W103-C (W139-corrected): byte 0x01 is the START-OF-HEADER pen step —
 * Gfx_StringDraw's '\x01' branch runs posX-- (text_draw.c:251-253, the
 * same branch this file's own draw walk ports at :577-578); bytes 2..7
 * are the in-line STRING_COLORS switch (text_draw.c:318-321) and advance
 * the pen ZERO (the color branch never touches posX). sh1_mapmsg's walk
 * carries the ~C colors via linecol[][]/colorId and never emits raw
 * 0x01..0x07 bytes into walked lines (sh1_mapmsg.c:299-303), so this
 * lookup is the public API's own contract — byte 0x01 must predict its
 * own sibling draw walk: -1, the engine's pen step. */
int sh1_glyph_char_advance(int c)
{
    unsigned char ch = (unsigned char)c;
    if (ch == '_') return FONT_12X16_SPACE_SIZE; /* 6 — the message space */
    if (ch == '\v')
        return WIDE_SPACE_SIZE; /* 10 — the wide-space pen step
                                 * (text_draw.c:245-248; the sibling
                                 * sh1_glyph_string_draw's sx += 10) */
    if (ch == 1u)
        return -1;    /* the start-of-header pen step (text_draw.c:251-253:
                       * posX--; the sibling sh1_glyph_string_draw's sx--) */
    if (ch >= 2u && ch <= 7u)
        return 0;    /* the in-line color bytes: no pen move, no glyph
                      * (text_draw.c:318-321 — posX untouched)            */
    if (ch == '!') ch = '\\';   /* the engine's own atlas mapping  */
    else if (ch == '&') ch = '^';
    if (ch < GLYPH_TABLE_ASCII_OFFSET ||
        ch - GLYPH_TABLE_ASCII_OFFSET >= FONT_12X16_GLYPH_COUNT)
        return FONT_12X16_SIZE_X; /* the fixed cell — never hit by walked lines */
    return FONT_12X16_GLYPH_WIDTHS[ch - GLYPH_TABLE_ASCII_OFFSET];
}

/* ==================================================================== */
/* SELFTEST (env-gated FOGPOC_GLYPH_TEST) — see sh1_glyph.h for the docs  */
/* ==================================================================== */
/* a tiny stored-deflate PNG writer — the SAME algorithm as the PoC's own
 * write_png_rgb no-zlib fallback branch (sh1_platform.c:374-400: 8-bit
 * RGB IHDR, zlib stored blocks <= 65535 with len/~len, adler32 BE,
 * crc32 chunks).  The engine's write_png_rgb itself is TU-internal
 * (static, sh1_platform.c:342) — unreachable from a module that must
 * also compile standalone, so the identical fallback is embedded here
 * under glyph_-prefixed static names (no unity-build collisions). */
static void glyph_put_u32be(FILE *f, uint32_t v)
{
    fputc((int)((v >> 24) & 255), f); fputc((int)((v >> 16) & 255), f);
    fputc((int)((v >> 8) & 255), f);  fputc((int)(v & 255), f);
}
/* W186-D: the running-CRC split (the sh1_platform.c form) — the old
 * glyph_png_chunk malloc'd a len+4 scratch and memcpy'd into it
 * UNCHECKED (an OOM NULL-deref); the two-span feed is the same
 * polynomial, allocation-free, byte-identical CRCs. */
static uint32_t glyph_crc32b_run(uint32_t c, const uint8_t *p, size_t n)
{
    static uint32_t tab[256];
    static int init;
    size_t i;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++)
                v = (v & 1u) ? (0xEDB88320u ^ (v >> 1)) : (v >> 1);
            tab[i] = v;
        }
        init = 1;
    }
    for (i = 0; i < n; i++) c = tab[(c ^ p[i]) & 255] ^ (c >> 8);
    return c;
}
static void glyph_png_chunk(FILE *f, const char *type, const uint8_t *data, size_t len)
{
    glyph_put_u32be(f, (uint32_t)len);
    fwrite(type, 1, 4, f);
    if (len) fwrite(data, 1, len, f);
    /* W186-D: CRC over type||data via the two-span feed — allocation-free */
    {
        uint32_t c = glyph_crc32b_run(0xFFFFFFFFu, (const uint8_t *)type, 4);
        if (len) c = glyph_crc32b_run(c, data, len);
        glyph_put_u32be(f, c ^ 0xFFFFFFFFu);
    }
}
static int glyph_png_write_rgb(const char *path, const uint8_t *rgb, int w, int h)
{
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    FILE *f = fopen(path, "wb");
    size_t rawlen, o, off;
    uint8_t *raw, *zbuf;
    uint32_t a, b;
    if (!f) return 0;
    fwrite(sig, 1, 8, f);
    {
        uint8_t ihdr[13];
        ihdr[0] = (uint8_t)((w >> 24) & 255); ihdr[1] = (uint8_t)((w >> 16) & 255);
        ihdr[2] = (uint8_t)((w >> 8) & 255);  ihdr[3] = (uint8_t)(w & 255);
        ihdr[4] = (uint8_t)((h >> 24) & 255); ihdr[5] = (uint8_t)((h >> 16) & 255);
        ihdr[6] = (uint8_t)((h >> 8) & 255);  ihdr[7] = (uint8_t)(h & 255);
        ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
        glyph_png_chunk(f, "IHDR", ihdr, 13);
    }
    rawlen = (size_t)h * (1 + (size_t)w * 3);
    raw = (uint8_t *)malloc(rawlen);
    if (!raw) { fclose(f); return 0; }   /* W186-D: OOM — the platform writer's law */
    for (int y = 0; y < h; y++) {
        raw[(size_t)y * (1 + (size_t)w * 3)] = 0; /* filter type 0 */
        memcpy(raw + (size_t)y * (1 + (size_t)w * 3) + 1,
               rgb + (size_t)y * w * 3, (size_t)w * 3);
    }
    /* stored deflate (sh1_platform.c:374-400) */
    {
        size_t nblocks = (rawlen + 65534) / 65535;
        zbuf = (uint8_t *)malloc(rawlen + nblocks * 5 + 6);
        if (!zbuf) { free(raw); fclose(f); return 0; }   /* W186-D: OOM */
        o = 0;
        zbuf[o++] = 0x78; zbuf[o++] = 0x01;
        off = 0;
        while (off < rawlen) {
            size_t blk = rawlen - off;
            int final;
            if (blk > 65535) blk = 65535;
            final = (off + blk >= rawlen);
            zbuf[o++] = (uint8_t)(final ? 1 : 0);
            zbuf[o++] = (uint8_t)(blk & 255);
            zbuf[o++] = (uint8_t)((blk >> 8) & 255);
            zbuf[o++] = (uint8_t)((~blk) & 255);
            zbuf[o++] = (uint8_t)(((~blk) >> 8) & 255);
            memcpy(zbuf + o, raw + off, blk); o += blk; off += blk;
        }
        a = 1; b = 0;
        for (size_t i = 0; i < rawlen; i++) {
            a = (a + raw[i]) % 65521u;
            b = (b + a) % 65521u;
        }
        {
            uint32_t ad = (b << 16) | a;
            zbuf[o++] = (uint8_t)((ad >> 24) & 255);
            zbuf[o++] = (uint8_t)((ad >> 16) & 255);
            zbuf[o++] = (uint8_t)((ad >> 8) & 255);
            zbuf[o++] = (uint8_t)(ad & 255);
        }
        glyph_png_chunk(f, "IDAT", zbuf, o);
        free(zbuf);
    }
    free(raw);
    glyph_png_chunk(f, "IEND", NULL, 0);
    fclose(f);
    return 1;
}

int sh1_glyph_selftest(void)
{
    const char *env = getenv("FOGPOC_GLYPH_TEST");
    const char *timPath = "input/FONT16.TIM";
    const char *outPath = "shots/glyph16_selftest.png";
    static uint8_t raster[320 * 224 * 3]; /* the engine-native raster:
        SCREEN_WIDTH 320 x FRAMEBUFFER_HEIGHT_PROGRESSIVE 224
        (screen/data.h:11/:17 — the PoC default --res, sh1_main.c:4475) */
    int ok;

    if (!env || !*env) return 0; /* the gate: off unless set */
    if (strchr(env, '/') || strchr(env, '.')) timPath = env;

    ok = sh1_glyph_font16_load(timPath);
    if (ok != 0) return 1;

    /* the parsed TIM layout — the loader verification */
    printf("glyph16 selftest: %s (%ld bytes)\n", timPath, g_glyphTimBytes);
    printf("  CLUT block: dx=%d dy=%d w=%d h=%d (16 BGR555 entries; entry 0 "
           "= 0x%04x transparent, entry 15 = 0x%04x)\n",
           g_glyphTimClutX, g_glyphTimClutY, g_glyphTimClutW, g_glyphTimClutH,
           g_glyphClut[0], g_glyphClut[15]);
    printf("  pixel block: dx=%d dy=%d w=%d halfwords x h=%d -> %d x %d texels "
           "(4 texture pages of %d, 21 glyphs of %dpx + 4px pad)\n",
           g_glyphTimPixX, g_glyphTimPixY, g_glyphTimPixHW, g_glyphTimPixH,
           g_glyphTimPixHW * 4, g_glyphTimPixH, FONT_12X16_PAGE_TEXELS,
           FONT_12X16_SIZE_X);
    printf("  atlas: %d glyphs, cell %dx%d, space %dpx, widths: '\\''=%d "
           "'A'=%d '_'=%d\n",
           FONT_12X16_GLYPH_COUNT, FONT_12X16_SIZE_X, FONT_12X16_SIZE_Y,
           FONT_12X16_SPACE_SIZE,
           FONT_12X16_GLYPH_WIDTHS[0],
           FONT_12X16_GLYPH_WIDTHS['A' - GLYPH_TABLE_ASCII_OFFSET],
           FONT_12X16_GLYPH_WIDTHS['_' - GLYPH_TABLE_ASCII_OFFSET]);

    memset(raster, 0, sizeof(raster)); /* black background */
    sh1_glyph_target_set(320, 224, raster);

    /* the full ASCII glyph range ('\''..'z', 84 cells) — 4 rows of 21
     * (the atlas's own 21-per-page geometry), drawn as one-glyph calls
     * through the public interface, White (the neutral modulate) */
    for (int idx = 0; idx < FONT_12X16_GLYPH_COUNT; idx++) {
        char one[2];
        int col = idx % FONT_12X16_COLUMNS, row = idx / FONT_12X16_COLUMNS;
        one[0] = (char)(GLYPH_TABLE_ASCII_OFFSET + idx);
        one[1] = '\0';
        sh1_glyph_string_draw(one, 1, 7, 4 + col * 15, 8 + row * 18, 0);
    }
    /* the STRING_COLORS palette — all 8 ids (x=4..31, y=96..223) */
    for (int id = 0; id < STRING_COLOR_COUNT; id++)
        sh1_glyph_string_draw("012", 3, id, 4, 96 + id * 16, 0);
    /* the two REAL engine call positions as grounding demos (x>=40 keeps
     * clear of the palette column): Gfx_StringPositionSet(40,160) — the
     * port task's map-message anchor — and (40,178) — saveload.c:2069 */
    sh1_glyph_string_draw("AT_40_160_GOLD", 14, 0, 40, 160, 0);
    sh1_glyph_string_draw("AT_40_178_WHITE", 15, 7, 40, 178, 0);
    /* the '!'/'\\' and '&'/'^' atlas remaps + the '_' space law, in the
     * free right column (x=64.., y=96..144) */
    sh1_glyph_string_draw("WHITE_TEXT_LINE", 15, 7, 64, 96, 0);
    sh1_glyph_string_draw("BANG_!_AMP_&", 12, 6, 64, 112, 0);
    sh1_glyph_string_draw("GREY_TEXT_LINE", 14, 6, 64, 128, 0);
    /* W210: the overdraw-order probe — '^' (advance 8, texels to col 11)
     * followed by '(' at x+8: the cells overlap at col 10..11. The engine's
     * addPrim LIFO draws '^' last, so the overlap keeps '^'s white texel. */
    sh1_glyph_string_draw("^(", 2, 7, 64, 144, 0);
    /* the half-height law (text_draw.c:270-274): the quad top is
     * posY*2 center-relative — posY=136 -> screen y0 = 2*136-112 = 160,
     * 12x30 stretched cells at x=240 (clear of every band above) */
    sh1_glyph_string_draw("HALF", 4, 3, 240, 136, 1);

#ifdef _WIN32
    _mkdir("shots");
#else
    mkdir("shots", 0777);
#endif
    if (!glyph_png_write_rgb(outPath, raster, 320, 224)) {
        fprintf(stderr, "glyph16 selftest: failed to write %s\n", outPath);
        return 2;
    }
    printf("  wrote %s (320x224 RGB24)\n", outPath);
    return 0;
}
