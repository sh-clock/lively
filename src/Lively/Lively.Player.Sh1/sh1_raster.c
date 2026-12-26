/* ==================================================================== */
/* RASTERIZER — PS1-style software GPU                                   */
/* ==================================================================== */
typedef struct {
    int w, h;
    uint8_t *rgb;      /* w*h*3 */
    float   *z;        /* w*h, view depth (or 1e30 sentinel) */
} Frame;

static void frame_alloc(Frame *fb, int w, int h) {
    fb->w = w; fb->h = h;
    fb->rgb = (uint8_t *)malloc((size_t)w * h * 3);
    fb->z   = (float *)malloc((size_t)w * h * 4);
}

/* ---- W78: THE AUTHENTIC 4:3 PRESENTATION (the PS1 display pixel aspect) ---
 * THE PS1 DISPLAY FACTS: the console's NTSC progressive mode is a 320x224
 * framebuffer (SCREEN_WIDTH=320 x FRAMEBUFFER_HEIGHT_PROGRESSIVE=224 —
 * screen/data.h:11/:17; Screen_Init(SCREEN_WIDTH,false) at game_main.c:81 ->
 * gsScreenHeight=224 (draw.c:35); BOTH GsDISPENV.screen.h and GsDRAWENV.clip.h
 * are 224 — draw.c:42-43; SetGeomScreen(gsScreenHeight) at vc_util.c:22) shown
 * on a 4:3 TV. The GTE
 * projection is SQUARE-PIXEL — ONE focal length H = gsScreenHeight serves
 * both axes (RTPS: Sx = UNR*IR1 + OFX, Sy = UNR*IR2 + OFY; the horizontal
 * extent simply follows from the 320 columns), so the stored image has the
 * storage aspect 320/224 = 10/7 = 1.4286 and the 4:3 display stretches it:
 *     pixel aspect ratio PAR = (4/3) / (320/224) = 0.9333
 * i.e. every displayed pixel is 240/224 = 1.0714x (7.14 %) TALLER than wide.
 * A 320x224 PNG viewed 1:1 (or stretched to its own 10:7 shape) and a 16:9
 * render are therefore NOT the authentic presentation.
 *
 * THE PRESENTATION: the engine raster STAYS 320x224 (the renderer is not
 * touched — the projection above is the engine's own); this resampler puts
 * that frame onto a 4:3 canvas with NEAREST sampling (the crisp console
 * pixels — no filtering, no new colors). Output pixel (X,Y) takes source
 * pixel (floor(X*w/outW), floor(Y*h/outH)) — the integer-exact nearest
 * neighbor. At the default 640x480: sx = 640/320 = 2.0, sy = 480/224 =
 * 2.1428 — every source column becomes 2 output columns, every source row
 * 2 or 3 output rows (480 = 224*2 + 32: 32 of the 224 rows take a third
 * row) — the pixels are taller than wide, exactly the console display.    */
static int frame_scale_nearest(const Frame *fb, int outW, int outH,
                                uint8_t *outRgb) {
    if (!fb || !fb->rgb || outW < 1 || outH < 1 || !outRgb) return 0;
    int *colMap = (int *)malloc(sizeof(int) * (size_t)outW);
    if (!colMap) return 0;    /* W80-a2: caller falls back to the raw frame */
    for (int x = 0; x < outW; x++)
        colMap[x] = (int)((int64_t)x * fb->w / outW);
    for (int y = 0; y < outH; y++) {
        const uint8_t *srcRow = fb->rgb +
            (size_t)((int64_t)y * fb->h / outH) * (size_t)fb->w * 3;
        uint8_t *dstRow = outRgb + (size_t)y * (size_t)outW * 3;
        for (int x = 0; x < outW; x++) {
            const uint8_t *s = srcRow + (size_t)colMap[x] * 3;
            dstRow[0] = s[0]; dstRow[1] = s[1]; dstRow[2] = s[2];
            dstRow += 3;
        }
    }
    free(colMap);
    return 1;
}

/* W80 — THE AUTHENTIC 480i INTERLACED PRESENTATION (--interlace).
 *
 * THE EVIDENCE (does SH1 ever ship 480i? YES — but never for the 3D
 * rooms): the game's own Screen_Init(w, isInterlaced) switches the GPU
 * between the progressive room framebuffer and a 448-row interlaced
 * framebuffer — GsInitGraph2(w, FRAMEBUFFER_HEIGHT_INTERLACED=448,
 * isInterlaced|(1<<2) [GsINTER|GsOFSGPU], 1, 0) + GsDefDispBuff2(0, 32,
 * 0, isInterlaced ? 32 : 256) (draw.c:32-44); the interlaced height is
 * FRAMEBUFFER_HEIGHT_INTERLACED = 224*2 = 448 rows at VRAM y=32
 * (SCREEN_FRAMEBUFFER_Y_INTERLACED/SCREEN_DISPBUFF_Y_INTERLACED = 32,
 * data.h:17/20/26/33).  SH1's 480i screens: the Konami boot logo at
 * 640x448 (b_konami.c:33 Screen_Init(SCREEN_WIDTH*2, true)), the
 * staff-roll credits at 512x448 (credits.c:215), the item inspection
 * screens at 320x448 (item_screens_2.c:115-117/278-280 — entering even
 * clears the 448-row buffer to black first, Screen_RectInterlacedClear),
 * the title (title.c:104), the intro map0_s01 events (:798) and the FMV
 * stream screens — every one a UI/FMV screen (60 Hz ticks,
 * g_IntervalVBlanks=1, item_screens_2.c:119).  THE ROOMS stay
 * progressive 320x224 for the whole game (game_main.c:81
 * Screen_Init(SCREEN_WIDTH, false) in GameState_Init_Update; 30 Hz
 * ticks, g_IntervalVBlanks=2, game_sys_states.c:90) — so the DEFAULT
 * presentation stays 240p; --interlace is an opt-in mode.
 *
 * THE MODEL (the PS1 odd/even line behavior, swanstation):
 *  - the display field toggles every VSync frame start in interlace
 *    mode (gpu.cpp:933-937: m_crtc_state.interlaced_field ^= 1), and
 *    the field scanned out during a frame is interlaced_field^1 with
 *    the drawing phase's active_line_lsb = (Y + field)&1 (gpu.cpp:
 *    918-921/:951-952; the display Y base 32 is even, so the parity IS
 *    the field bit);
 *  - the game's DR_MODE-class packets leave draw-to-displayed-field
 *    disabled wherever it matters.  SetDrawMode(p, dfe, dtd, tpage,
 *    tw)'s THIRD arg ("dtd" in PSY-Q's libgpu.h:766) is DITHER
 *    (GP0(E1h) bit 9 / GPUSTAT bit 9) — the draw-to-displayed-field
 *    allowance is the SECOND arg dfe (GP0(E1h) bit 10 / GPUSTAT bit 10;
 *    SetDrawTPage(p, dfe, dtd, tpage), libgpu.h:767, packs the same E1
 *    bits).  Every SetDrawMode site passes dfe=0, dtd=1 (dither on):
 *    fade.c:37/41, bodyprog_80055028.c:130/:164, bodyprog_80056D8C.c:
 *    117, title.c:671, map5_s00.c:480, map6_s04_2.c:1377, map7_s03_3.c:
 *    344/708/1119/1524/5180, monster_incubator.c:212 — and the shipped
 *    DR_MODE code words show it directly (fade.c:20-23: 0xE1000240 =
 *    the dither bit set, bit 10 CLEAR).  (W141-R1: NOT a universal law
 *    — the two SetDrawTPage sites differ: light_overlap.c:90-91 passes
 *    dfe=1, the room light-overlap ring/edge prims, a PROGRESSIVE-mode
 *    world effect where the bit is inert; lens_flare.c:826 passes the
 *    VARIABLE dfe=temp, which is 0 at runtime, lens_flare.c:771.  dfe
 *    takes effect only in 480i interleaved mode; the rooms are
 *    progressive and the 480i screens' own DR_MODEs keep dfe=0 —
 *    title.c:671 — so the model below stands.)  So in the 480i mode the
 *    GPU skips the DISPLAYED field's
 *    lines (swanstation gpu.h:325-330 SkipDrawingToActiveField =
 *    480i && !(GPUSTAT bit 10); the skip itself gpu_sw_backend.cpp:
 *    230-233 `interlaced_rendering && active_line_lsb == (y & 1)`, fed
 *    to every draw command, gpu_sw.cpp:628-634): each VSync's drawing
 *    lands ONLY on the HIDDEN field's lines — the classic no-tear
 *    interlaced flip-flop — and is scanned out at the NEXT VSync;
 *  - each field's scanout reads every OTHER VRAM row: field F displays
 *    the 224 lines from rows 32+F, 32+F+2, ... (gpu_sw.cpp:592-609
 *    CopyOut15Bit(src_y = vram_top + field, ..., rows = h>>1, src_step
 *    = 2 rows — :344-360, the interleaved-480i readout).
 *
 * THE PRESENTATION: the engine raster STAYS 320x224 (rooms are
 * progressive — the renderer is untouched); the interlaced presentation
 * is the 448-row buffer modeling VRAM rows 32..479, zeroed black at
 * boot = the game's own entry state (Screen_RectInterlacedClear(0, 32,
 * 320, 448, 0,0,0), item_screens_2.c:115).  Each written engine frame
 * is one VSync drawing pass onto the HIDDEN field's lines:
 *   frame k (VSync k, displayed field D = k&1, toggling like gpu.cpp:937):
 *     draw  : fb line i -> buffer row 2i + (D^1)     (the dfe=0 skip)
 *     field : the just-drawn field (D^1) is what VSync k+1 displays —
 *             written as the 224-line field PNG `<base>_even.png` /
 *             `<base>_odd.png` (rows (D^1), (D^1)+2, ...), named by ITS
 *             row parity;
 *     weave : each even-field pass completes the 448-row interleave
 *             (the newest pass on its parity, the previous pass on the
 *             other) — written as `<base>_480i.png`, the full interlaced
 *             frame an emulator shows for the interlaced mode.  Two
 *             consecutive VSyncs carrying two engine ticks interleave
 *             them per line parity — the hardware's 480i combing.   */
static unsigned char *g_intBuf = NULL;   /* w x (2h) content rows    */
static int g_intW = 0, g_intH = 0;        /* the engine frame size     */
static int g_intField = 0;                /* the DISPLAYED field parity
                                          * (toggles per VSync, gpu.cpp:937) */

static void frame_interlace_reset(void) {
    g_intField = 0;          /* a fresh session starts at VSync 0
                              * (displayed field parity 0)          */
}

/* draw-to-HIDDEN-field: write fb's h lines onto the 2h-row buffer's
 * lines of parity D^1 (VRAM rows 32+2i+(D^1) — the 32-row base is even,
 * so the VRAM-row parity IS D^1; the dfe=0 displayed-field skip,
 * gpu_sw_backend.cpp:230-233 with SkipDrawingToActiveField, gpu.h:325).
 * Returns the parity of the field just drawn (= the field the NEXT
 * VSync scans out). */
static int frame_interlace_blit(const Frame *fb) {
    if (!fb || !fb->rgb || fb->w < 1 || fb->h < 1) return g_intField ^ 1;
    if (g_intW != fb->w || g_intH != fb->h || !g_intBuf) {
        free(g_intBuf);
        g_intBuf = (unsigned char *)malloc((size_t)fb->w * fb->h * 2 * 3);
        if (!g_intBuf) { g_intW = g_intH = 0; return g_intField ^ 1; }
        memset(g_intBuf, 0, (size_t)fb->w * fb->h * 2 * 3);
        g_intW = fb->w; g_intH = fb->h;
    }
    int F = g_intField ^ 1;  /* the HIDDEN field this pass draws on  */
    for (int y = 0; y < fb->h; y++) {
        memcpy(g_intBuf + (size_t)((2 * y + F) * fb->w) * 3,
               fb->rgb + (size_t)y * fb->w * 3, (size_t)fb->w * 3);
    }
    g_intField ^= 1;         /* the next VSync's field (gpu.cpp:937)  */
    return F;
}

/* the field scanout: 224 lines, every other buffer row starting at F
 * (gpu_sw.cpp CopyOut15Bit: src_y = vram_top + field, rows = h>>1,
 * src_step = 2 rows — the interleaved-480i readout). */
static int frame_interlace_scanout(Frame *out, int field) {
    if (!out || !g_intBuf || g_intW < 1 || g_intH < 1) return 0;
    out->w = g_intW; out->h = g_intH;
    out->rgb = (uint8_t *)malloc((size_t)g_intW * g_intH * 3);
    out->z = (float *)malloc((size_t)g_intW * g_intH * 4);
    if (!out->rgb || !out->z) {
        free(out->rgb); free(out->z);
        out->rgb = NULL; out->z = NULL; return 0;
    }
    for (int i = 0; i < g_intH; i++) {
        memcpy(out->rgb + (size_t)i * g_intW * 3,
               g_intBuf + (size_t)((2 * i + field) * g_intW) * 3,
               (size_t)g_intW * 3);
    }
    return 1;
}

/* the 480i weave: the full interlaced frame = the 2h-row buffer with
 * the newest pass's lines on its own parity rows and the previous
 * pass's on the other — exactly the buffer the alternating blits built
 * (the emulator's interlaced output frame interleaves the field pair
 * the same way, gpu_sw.cpp CopyOut15Bit's field-offset dst rows). */
static int frame_interlace_weave(Frame *out) {
    if (!out || !g_intBuf || g_intW < 1 || g_intH < 1) return 0;
    out->w = g_intW; out->h = g_intH * 2;
    out->rgb = g_intBuf;
    out->z = NULL;
    return 1;
}

static void frame_interlace_weave_release(Frame *out) {
    /* the weave aliases the persistent buffer — release the alias only */
    out->rgb = NULL; out->z = NULL;
}

/* ---- W89: THE COMBINED 480i + 4:3 PRESENTATION (--interlace --aspect43) ----
 * W80 fixed the field geometry (the block above); this block derives the
 * 4:3 pixel geometry of its three PNG outputs — the residual the W80
 * landing documented ("combining them needs its own 480i resampler",
 * sh1_main.c) is closed by it.
 *
 * THE DISPLAYED IMAGE IS THE WEAVE. Swanstation's interlaced scanout never
 * presents a lone field: CopyOut15Bit(interlaced=true) writes each VSync's
 * field into a DOUBLE-HEIGHT display texture at the field's own parity
 * rows — `dst_ptr = m_display_texture_buffer.data() + (field != 0 ?
 * dst_stride : 0)` (gpu_sw.cpp:340), `rows = height >> interlaced_shift`
 * with `dst_stride <<= interlaced_shift` (:350-351) — and the CRTC sizes
 * that texture at the visible raster DOUBLED: `cs.display_height =
 * (vertical_visible_end - vertical_visible_start) << height_shift`
 * (gpu.cpp:717; the NTSC active raster is 240 lines — gpu.h:55
 * NTSC_VERTICAL_ACTIVE_START 16 / NTSC_VERTICAL_ACTIVE_END 256 — so the
 * 480i texture is 480 rows). The host stretches the whole texture into
 * the window (host_display.cpp:86-138 CalculateDrawRect), whose aspect is
 * the Native/Auto (visible/NTSC_ACTIVE)*(4/3) = 4:3 (gpu.cpp:515-541).
 * The image on the emulated 4:3 screen is therefore exactly the PoC's
 * 448-row weave — both fields at their VRAM-row parity — filling the 4:3
 * raster (the W78 "content fills the canvas" convention, the same choice
 * the 224-row progressive presentation made).
 *
 * THE PIXEL GEOMETRY (two PARs, one resampler):
 *   weave: w x 2h = 320x448 storage over the 4:3 raster ->
 *          PAR = (4/3)/(320/448) = 1.8667 — every VRAM pixel 1.8667x
 *          WIDER than tall: exactly HALF the height of the 240p pixel
 *          (0.9333 = (4/3)/(320/224); the same column width, one
 *          scanline instead of the double-strike pair). At the default
 *          640x480 canvas: x 640/320 = 2.0, y 480/448 = 1.0714.
 *   field: the 224-line scanout is a full-raster image (every other VRAM
 *          row — gpu_sw.cpp:592-609), so it presents at the 240p PAR
 *          0.9333: the exact W78 mapping (x 2.0 / y 2.1428 at 640x480).
 * frame_scale_nearest is SIZE-driven (out (X,Y) <- src (floor(X*w/outW),
 * floor(Y*h/outH))), so feeding it the field and the weave Frames IS the
 * field-geometry-aware 480i resampler — the geometry lives in the sizes.
 *
 * THE STATIC IDENTITY (the exactness proof): two passes with identical
 * content put frame row i on weave rows 2i and 2i+1, and
 * floor(floor(Y*448/480)/2) = floor(Y*224/480) (floor(floor(2x)/2) =
 * floor(x)) — so the combined weave presentation of a static pair is
 * PIXEL-IDENTICAL to the plain W78 presentation of the same frame. A
 * static two-shot run must md5-match a plain --aspect43 shot (the W89
 * verification does exactly that).
 *
 * (The game's wider 480i screens present through the same size-driven
 * mapping at their own PAR — the 640x448 Konami logo (b_konami.c:33) at
 * (4/3)/(640/448) = 0.9333, the 512x448 credits (credits.c:215) at
 * (4/3)/(512/448) = 1.1667; the PoC's engine raster is 320x224, so its
 * weave is always the 320x448 item-screen geometry, item_screens_2.c:
 * 115-117 Screen_Init(SCREEN_WIDTH, true) over the 448-row buffer.)    */

typedef struct {
    int ps1;            /* GTE integer snap + affine UV + 15-bit   */
    int dither;         /* ordered dither when quantizing     */
    int linear;         /* perspective-correct UV + no snap   */
} RenderOpts;

/* w77 — the PS1 GPU's primitive size limits, verbatim from swanstation
 * (gpu_types.h:16: MAX_PRIMITIVE_WIDTH = 1024, MAX_PRIMITIVE_HEIGHT = 512,
 * enforced in gpu_sw_backend.cpp:452-455 — a polygon with any pairwise
 * |dx| >= 1024 or a top-to-bottom span >= 512 is NOT drawn). In GPU screen
 * pixels (the engine lattice), consumed by raster_tri. */
#define GPU_MAX_PRIMITIVE_WIDTH  1024
#define GPU_MAX_PRIMITIVE_HEIGHT 512

/* transformed vertex carrying the engine's per-vertex fog outputs */
typedef struct {
    float sx, sy;          /* screen px                       */
    float z;               /* view depth (m, positive fwd)   */
    float u, v;
    /* engine per-vertex fog outputs (Gfx_MeshDraw path B) */
    int   vcol[3];         /* tintEff * T     -> GT4 v.color  */
    int   ocol[3];         /* fogColor * (1-T)-> overlay col */
} RVert;

static const int DITHER4[4][4] = {
    { -4,  0, -3,  1 },
    {  2, -2,  3, -1 },
    { -3,  1, -4,  0 },
    {  3, -1,  2, -2 },
};

static inline int quantize8(int c, int dither, int x, int y) {
    c = clampi(c, 0, 255);
    if (!dither) return c;
    int d = DITHER4[y & 3][x & 3];
    return clampi(c + d, 0, 255);
}

/* W94-A (item 3): the E-10-1 TOP-LEFT coverage test, shared by the four
 * legacy fx blitters (fx_blit_gouraud_tri / fx_blit_sprite_quad /
 * fx_blit_water_quad / fx_blit_wsheet_q4).  VERBATIM the W79 particle
 * form (sh1_render.c fire_blit_tri:1937-1942/:1962-1964 /
 * rain_blit_splash_tri:1699-1704/:1715-1717 — the
 * same tie-break tuple, canonicalization first) = the GPU's own span
 * rule for integer-corner triangles: swanstation MakePolyXFP's
 * (1 - 2^-21) bias + GetPolyXFP_Int's >>32 + DrawSpan's half-open
 * [x_start, x_bound) spans over rows [y_top, y_bottom)
 * (gpu_sw_backend.cpp:260-263/:281-284/:360-402) — a pixel exactly ON
 * a left/top boundary is drawn, ON a right/bottom boundary is not; the
 * caller evaluates its UV/color at the SAME integer sample (the GPU's
 * DDAs run on the integer lattice — DrawSpan shades (x, y), :389-398).
 * Equivalence to the literal span walker PROVEN exhaustively at W94-A
 * (all 117,649 lattice triangles of [0,6]^2 in every input order +
 * 200,000 random triangles in [-16,48]^2 — 0 mismatches; the proof
 * script rode download/w94evidence/, purged with those fixtures in the
 * W115 Tier-A cleanup — the law above is the swanstation citation,
 * which stands on its own).  The GPU has no backface
 * cull: negative-area triangles canonicalize by the V1/V2 swap (the
 * raster_tri / fire_blit_tri form) — the swap is value-neutral for the
 * caller's own affine solve (same geometric plane).  Replaces the old
 * pixel-center all-inclusive test (the (px+0.5, py+0.5) any-sign rule
 * — the W11-era deferred E-10-1 port, WORKLOG "OPEN FOLLOW-UPS"): the
 * center test over-includes on left/top edges, under-includes on
 * right/bottom, and accepts on-edge centers on ALL edges — an
 * engine-split quad's shared v1-v2 diagonal double-blended under the
 * additive/subtractive ABRs (the W79 D3 defect class — 97.5% of
 * integer triangles divergent vs the GPU span walker, the W79
 * reference-harness measurement).  */
static int fx_tri_covers_px(int px, int py,
                            int x0, int y0, int x1, int y1,
                            int x2, int y2) {
    long area = (long)(x1 - x0) * (y2 - y0) - (long)(x2 - x0) * (y1 - y0);
    if (area == 0) return 0;             /* degenerate: GPU paints 0 px */
    if (area < 0) {           /* canonicalize: swap V1/V2 (no GPU cull) */
        int sx = x1, sy = y1;
        x1 = x2; y1 = y2; x2 = sx; y2 = sy;
    }
    long w0 = (long)(x1 - px) * (y2 - py) - (long)(x2 - px) * (y1 - py);
    long w1 = (long)(x2 - px) * (y0 - py) - (long)(x0 - px) * (y2 - py);
    long w2 = (long)(x0 - px) * (y1 - py) - (long)(x1 - px) * (y0 - py);
    if (w0 < 0 || w1 < 0 || w2 < 0) return 0;
    /* accept w == 0 only on TOP (dy == 0, dx > 0) and LEFT (dy < 0)
     * edges; reject on RIGHT (dy > 0) and BOTTOM (dy == 0, dx < 0)   */
    if (w0 == 0 && (y2 > y1 || (y2 == y1 && x2 < x1))) return 0;
    if (w1 == 0 && (y0 > y2 || (y0 == y2 && x0 < x2))) return 0;
    if (w2 == 0 && (y1 > y0 || (y1 == y0 && x1 < x0))) return 0;
    return 1;
}

static inline uint8_t rgb_to_15bit_expand(int c) {
    /* 8 -> 5 -> 8 bit replication (PS1 15-bit framebuffer readback).
     * W141-R5 (presentational note): the expansion form is a DISPLAY
     * convention, not GPU law — the GPU's arithmetic sees only the
     * 5-bit value, and expand(v) >> 3 == v round-trips exactly, so this
     * never feeds back into any blend.  It differs from both of
     * swanstation's own forms: the SW renderer's display scanout is a
     * bare (v & 31) << 3 with the 3 low bits ZERO (VRAM16ToOutput,
     * gpu_sw.cpp:107-126), and the HW-renderer VRAM readback uses
     * E5TO8(c) = (c*527+23)>>6 (VRAMRGBA5551ToRGBA8888, gpu_types.h:
     * 105-117) — the replication differs from E5TO8 on 4 of 32 levels
     * (v=3: 24 vs 25; v=7: 57 vs 58; v=24: 198 vs 197; v=28: 231 vs
     * 230) and from the SW scanout on every v >= 4.  Presentation-only
     * (visible only in PNG/md5 comparisons vs emulator screenshots);
     * "the emulator form" is not one target, so the replication stays
     * (same convention at every expand site in this file). */
    int v = c >> 3;
    return (uint8_t)((v << 3) | (v >> 2));
}

static inline void fb_put(Frame *fb, int x, int y, int r, int g, int b,
                          int quantize, int dither) {
    if (quantize) {
        r = rgb_to_15bit_expand(quantize8(r, dither, x, y));
        g = rgb_to_15bit_expand(quantize8(g, dither, x, y));
        b = rgb_to_15bit_expand(quantize8(b, dither, x, y));
    } else {
        r = clampi(r, 0, 255); g = clampi(g, 0, 255); b = clampi(b, 0, 255);
    }
    uint8_t *p = fb->rgb + ((size_t)y * fb->w + x) * 3;
    p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b;
}

/* W141-R6 (audit annotation): the raster_tri passes implement the GPU's
 * ABR-1 (BackgroundPlusForeground, min(31,B5+F5)) and ABR-2
 * (BackgroundMinusForeground, max(0,B5-F5)) only — ABR-0 (B/2+F/2) and
 * ABR-3 (B+F/4) have NO implementation in this file.  Corpus-safe for
 * every raster_tri caller: each DR_MODE/SetDrawTPage site that sets a
 * quad's tpage is a constant ABR-1/ABR-2 word (32/42 -> ABR-1, 64 ->
 * ABR-2: fade.c:37/41, bodyprog_80055028.c:130/:164, bodyprog_80056D8C.
 * c:117, title.c:671, map5_s00.c:480, map6_s04_2.c:1377, map7_s03_3.c:
 * 344/708/1119, monster_incubator.c:212), and the only two VARIABLE-ABR
 * sites both resolve to ABR-1 (func_800D8738's sole caller
 * map7_s03_3.c:1544 passes abr=1; func_800E2C28's sole caller :5004
 * passes arg4=1 -> tpage bits (1&3)<<5).  ABR-0/ABR-3 ARE live in the
 * shipped corpus — but only in the particle families' direct tpage
 * words (fire smoke tpage 0x0D = ABR-0, fire.c:354; the flame tiers
 * and the drool sheets tpages 0x6B/0x6D = ABR-3, fire.c:179 /
 * drool.c:118/:494), served by fire_abr's four-mode switch in
 * sh1_render.c — never via raster_tri.
 * W179 (chara-transparency audit) AMENDS this: ABR-0 now ALSO lives
 * here (RP_AVG_TEX/RP_AVG_TEX_STP) — the CHARACTER draw path's own
 * blend classes (WorldGfx_CharaModelTransparentSet's CHARA_FILE_INFOS
 * ABRs + the one MaterialSet(0) call), never a DR_MODE tpage word; the
 * mesh-quad corpus law above is unchanged.
 * W179 extends the set with the CHARA semi-transparency classes
 * (draw.c:1034-1070's WorldGfx_CharaModelTransparentSet — the whole-
 * model ABE flag — and :1072-1079's MaterialSet ABR): RP_ADD_TEX_STP =
 * ABR-1 additive with EVERY non-hole texel the blend class (the
 * TransparentSet(true) CLUT STP rewrite — the all-256-entry
 * `data[i] |= 1 << 15` makes even the STP-clear-decoded alpha-255
 * texels blend), RP_AVG_TEX = ABR-0 B/2+F/2 with the per-texel STP
 * gate (the file-shipped stp=1 + BlendMode_Average class —
 * MonsterIncubator's MAR.ILM, 369/369 prims AB-flagged +
 * CHARA_FILE_INFOS :31 Average), RP_AVG_TEX_STP = the forced average
 * (the one MaterialSet(0) call, LAST4 case 19, map7_s03_3.c:6762 —
 * fired after :6761's TransparentSet(true) whose CLUT rewrite already
 * made every entry STP-set). The ABR-0 average is the blargg
 * per-5-bit-channel HalfBackgroundPlusHalfForeground form fire_abr
 * implements verbatim ((F5+B5-((F5^B5)&1))>>1 — gpu_sw_backend.cpp:
 * 163-167, numeric-verified over all 1024 pairs). */
typedef enum { RP_OPAQUE, RP_BLEND_TEX, RP_ADD_TEX, RP_MASK_TEX, RP_SUB_TEX,
               RP_ADD_TEX_STP, RP_AVG_TEX, RP_AVG_TEX_STP } PassMode;

/* texture sample: nearest, wrap (glTF sampler wrapS/T = REPEAT; the PS1
 * GPU has no linear filtering — engine-identical sampling).                 */
static inline const uint8_t *tex_sample(const uint8_t *tex, int tw, int th, float u, float v) {
    int iu = (int)floorf(u * (float)tw);
    int iv = (int)floorf(v * (float)th);
    iu %= tw; if (iu < 0) iu += tw;
    iv %= th; if (iv < 0) iv += th;
    return tex + ((size_t)iv * tw + iu) * 4;
}

/* v21 — GPU-VERBATIM TEXEL SAMPLING (swanstation gpu_sw_backend.cpp; the
 * UVStepper/ATTRIB_STEP names below are mainline DuckStation's
 * gpu_sw_rasterizer.inl, ABSENT from this tree — local-tree anchors:
 * the shifts COORD_FBS=12/COORD_POST_PADDING=12 at :256/:258, the
 * steps CalcIDeltas :286-322, the i_group init :491-500, the readout
 * :389-393):
 * the PSX GPU evaluates texture coordinates with an INTEGER-position DDA
 * in fixed point — NOT float barycentric at pixel centers. DuckStation:
 *   UVStepper::Init(u,v)   = ((u << ATTRIB_SHIFT) + (1 << (ATTRIB_SHIFT-1)))
 *                            << ATTRIB_POST_SHIFT          — a +0.5-TEXEL
 *                            constant bias in Q12 attribute space;
 *   ATTRIB_STEP(x,y)       = (u32)(det_attr * (1<<ATTRIB_SHIFT) / det)
 *                            << ATTRIB_POST_SHIFT           — TRUNCATING
 *                            s32 division, negatives wrap through u32;
 *   accumulation           = exact u32 adds (wrapping) per integer pixel;
 *   GetU()                 = Truncate8(u >> (ATTRIB_SHIFT+POST_SHIFT)) —
 *                            the GPU's u8 texcoord wrap at 256;
 * then the texture-window mask (and_x/or_x) folds the coordinate into the
 * texture's own region — for the converter's standalone textures that is
 * the modulo-tw wrap this PoC already used. ATTRIB_SHIFT=12,
 * ATTRIB_POST_SHIFT=12 (the local tree's COORD_FBS/COORD_POST_PADDING,
 * gpu_sw_backend.cpp:256/258), so the readout is
 * u >> 24 and the init bias is +2048 in Q12 texel units.
 * This matters exactly for HIGH-FREQUENCY binary-alpha textures (the
 * fence wire/hole pattern): a half-texel shift or float-rounding at pixel
 * centers flips wire<->hole texels at ~2x the engine's rate (v20 measured
 * 41.6% sustained fence toggling vs the reference pair's ~21.6%). The
 * DDA reproduces the engine's own crawl. The evaluation position is the
 * PIXEL'S integer coordinate (DuckStation DrawSpan steps current_x and
 * reads the accumulator AT current_x — the cell's left/top edge, no
 * +0.5 center): at native 320x224 (scale 1.0) that is exactly (x, y).     */
static inline const uint8_t *tex_sample_engine(const uint8_t *tex, int tw, int th,
                                               uint32_t uq24, uint32_t vq24) {
    int iu = (int)((uq24 >> 24) & 0xFFu);  /* Truncate8 — the u8 texcoord   */
    int iv = (int)((vq24 >> 24) & 0xFFu);
    iu %= tw; if (iu < 0) iu += tw;        /* identity TWIN fold at tw=256;  */
    iv %= th; if (iv < 0) iv += th;        /* tw<256: the W103 :515-517 bend */
    return tex + ((size_t)iv * tw + iu) * 4;
}

/* ---- W130: THE TEXWINDOW REGISTER SEMANTICS (gpu.cpp:1480-1499 verbatim) ----
 * SetTextureWindow(value) — the GP0(0xE3)/DR_TWIN decode law the W103 twin
 * masks are DERIVED from (swanstation gpu.cpp, the register setter the
 * command handler calls at gpu_commands.cpp:249-256):
 *   value &= TEXTURE_WINDOW_MASK (0xFFFFF);
 *   mask_x   = value & 0x1F;          offset_x = (value>>10) & 0x1F;
 *   mask_y   = (value>>5) & 0x1F;     offset_y = (value>>15) & 0x1F;
 *   and_x = ~(mask_x * 8);            (u8 truncated)
 *   and_y = ~(mask_y * 8);
 *   or_x  = (offset_x & mask_x) * 8;  — the offset is ANDed with the mask
 *   or_y  = (offset_y & mask_y) * 8;    BEFORE the shift (gpu.cpp:1488-1496)
 * i.e. the window is a 5-bit mask/offset pair per axis, in units of 8
 * texels (the TW register's block granularity — one "1-stbpp stride" step
 * = 8 u8 texel rows/cols): the mask CLEARS the selected 8-texel blocks of
 * the u8 texel coordinate and the offset ORs its own masked blocks back in
 * — the coordinate FOLDS into the window, it never bends through a
 * modulo-tw wrap. The power-on default (value 0, gpu.cpp:121) is the
 * identity window and=0xFF/or=0. The game NEVER queues a DR_TWIN (no
 * SetTexWindow call in the decomp — W103's finding), so every shipped GLB
 * carries reg 0; this port makes the ENGINE derive the masks from the
 * register word itself (the GLB's rawTex.twin.reg field, ipd2gltf.py's
 * emission) instead of trusting hand-written and/or fields.            */
void sh1_gpu_texwindow(uint32_t value,
                       uint8_t *andX, uint8_t *orX,
                       uint8_t *andY, uint8_t *orY) {
    value &= 0xFFFFFu;                          /* gpu.cpp:1482            */
    const uint8_t mask_x   = (uint8_t)(value & 0x1Fu);
    const uint8_t mask_y   = (uint8_t)((value >> 5) & 0x1Fu);
    const uint8_t offset_x = (uint8_t)((value >> 10) & 0x1Fu);
    const uint8_t offset_y = (uint8_t)((value >> 15) & 0x1Fu);
    *andX = (uint8_t)~(uint8_t)(mask_x * 8);    /* gpu.cpp:1493            */
    *andY = (uint8_t)~(uint8_t)(mask_y * 8);
    *orX  = (uint8_t)((offset_x & mask_x) * 8u); /* gpu.cpp:1495 — the      */
    *orY  = (uint8_t)((offset_y & mask_y) * 8u); /* masked-offset AND law   */
}

/* W103 — THE GPU'S OWN TEXEL PIPELINE (the runtime CLUT decode + the
 * texture-window mask law), verbatim from swanstation's software backend
 * (gpu_sw_backend.cpp:87-124, ShadePixel's texture step):
 *   texcoord_x = (texcoord_x & window.and_x) | window.or_x;      (:87-88)
 *   Palette4Bit:  index = (VRAM(page_x+u/4, page_y+v)
 *                        >> ((u%4)*4)) & 0xF;                     (:93-102)
 *   Palette8Bit:  index = (VRAM(page_x+u/2, page_y+v)
 *                        >> ((u%2)*8)) & 0xFF;                    (:105-113)
 *   entry = VRAM(clut_x + index, clut_y) — the FIXED row, the u
 *           address alone wrapping % VRAM_WIDTH                   (:101/:112)
 * The converter folds the page base away (the standalone sheet at the
 * TIM's own origin — the page-local coordinate IS the sheet coordinate),
 * so the fetch reads the material's raw sheet bytes directly: the 4bpp
 * nibble at (u,v) is row[v] byte [u>>1] nibble (u&1)*4 (the LOW nibble =
 * the even texel — the TIM's own packing, TimFile.decode's law), the 8bpp
 * index is row[v] byte [u] (the low byte = the even texel).
 *
 * THE TWO BEHAVIOR LAWS THIS REPLACES (the pre-W103 RGBA8 route):
 *   1. The CLUT lookup ran OFFLINE in the converter (the RGBA8 blob);
 *      the runtime 4bpp decode existed only for the particle/fx sheets
 *      and the 8bpp decode NOWHERE. Here the 16/256-entry row lookup is
 *      live, on the packet's own clut word (the material's cba row).
 *   2. The wrap was `iu %= tw` — a bend back into the sheet's own left
 *      edge that the GPU NEVER performs. The GPU law is the TWIN mask
 *      above; the engine NEVER writes the register (no SetTexWindow/
 *      DR_TWIN call anywhere in the decomp src — the mesh packets of
 *      func_8005AC50 bodyprog_80056D8C.c:1923-1931 carry only their own
 *      cba/tpage words), so it holds the power-on default
 *      (gpu.cpp:121 SetTextureWindow(0) -> and_x=~0=0xFF, or_x=0) — the
 *      IDENTITY on the u8 coordinate (the extras carry the same 255/0).
 *      A coordinate that steps OUTSIDE the sheet — only possible for
 *      TIMs narrower than the u8 texel range (the 128-wide half-page
 *      sheets; the full-page 256x256 corpus is always in-range) — reads
 *      the REST of the tpage on hardware (whatever stale VRAM/neighbor
 *      texture the load left there). The PoC models that read as 0x0000
 *      (the established stale-VRAM-as-0 convention — the TV-paint plane
 *      sh1_scene.c sh_tvpaint_vram and TimFile.palette's out-of-block
 *      row): the texel is a transparent hole.                       */
static inline uint16_t rawtex_entry(const RawTexInfo *rt, int tu, int tv) {
    tu = (tu & rt->andX) | rt->orX;         /* the TWIN mask law        */
    tv = (tv & rt->andY) | rt->orY;
    if ((unsigned)tu >= (unsigned)rt->sheetW ||   /* the neighbor-VRAM  */
        (unsigned)tv >= (unsigned)rt->sheetH)     /* read -> the hole    */
        return 0x0000;
    int idx;
    if (rt->bpp == 8)
        idx = rt->sheet[(size_t)tv * (size_t)rt->sheetW + (size_t)tu];
    else
        idx = (rt->sheet[(size_t)tv * (size_t)(rt->sheetW >> 1)
                         + (size_t)(tu >> 1)] >> ((tu & 1) * 4)) & 0xF;
    return (unsigned)idx < (unsigned)rt->clutN ? rt->clut[idx] : 0x0000;
}

/* W103: the raw texel's RGBA unpack — the converter TimFile.decode's own
 * alpha law, applied LIVE: the full-16-bit 0x0000 texel is the
 * transparent hole (DuckStation `texture_color.bits == 0 -> return`,
 * gpu_sw_backend.cpp:124); the STP bit (bit 15) marks the blend-class
 * texel for the material's stp variant (alpha 127); every other entry is
 * opaque (255). Color is 5-bit BGR555 with the DAC's bit replication
 * (v<<3 | v>>2) — bit-identical to the pre-expanded RGBA8 blob texel. */
static inline void rawtex_unpack(uint16_t entry, int stp,
                                 int *tr, int *tg, int *tb, int *ta) {
    if (entry == 0x0000) {
        *tr = *tg = *tb = *ta = 0;
        return;
    }
    int r5 = entry & 31, g5 = (entry >> 5) & 31, b5 = (entry >> 10) & 31;
    *tr = (r5 << 3) | (r5 >> 2);
    *tg = (g5 << 3) | (g5 >> 2);
    *tb = (b5 << 3) | (b5 >> 2);
    *ta = (stp && (entry & 0x8000u)) ? 127 : 255;
}


/* W182 (#823): the quad-split diagonal coverage law — see the note at
 * raster_tri's head.  DIAG_OFF = the pure GPU top-left rule (every
 * non-quad caller); DIAG_A_INCL = the emission-contract tri1
 * (v0,v2,v1) — the shared v1-v2 diagonal is the edge opposite the
 * packet-A vertex, always drawn; DIAG_B_EXCL = tri2 (v2,v3,v1) — the
 * diagonal is opposite the packet-B vertex, never drawn.            */
enum { DIAG_OFF = 0, DIAG_A_INCL, DIAG_B_EXCL };

static void raster_tri(Frame *fb, const RVert *vA, const RVert *vB, const RVert *vC,
                       const uint8_t *tex, int tw, int th,
                       const RawTexInfo *rt,   /* W103: NULL = the RGBA8 blob */
                       PassMode pass, const RenderOpts *opts, int quantize, int dither,
                       float engScaleX, float engScaleY,
                       float zSlab, int diagRule) {
    /* W182 (#823) — THE QUAD-SPLIT DIAGONAL LAW.  The PS1 GPU draws a
     * POLY_GT4 as ONE primitive: one span walk over the quad's outline,
     * so the interior diagonal between the two halves is not subject to
     * any edge rule and can never crack.  The PoC rasterizes each engine
     * quad as the two GLB triangles of the v11 EMISSION CONTRACT —
     * tri1 = (v0,v2,v1), tri2 = (v2,v3,v1) (ipd2gltf.py, the consumer
     * reconstructs vi=(v0,v2,v1,v3) from idx[k+3]==idx[k+1] &&
     * idx[k+5]==idx[k+2]) — and applies the top-left span rule to the
     * SHARED diagonal like any other edge.  That rule is crack-free iff
     * the two halves land on opposite sides of it; a non-planar or
     * folded (grazing floor) quad can put BOTH halves on the same side
     * and BOTH exclude the diagonal — a 1-px crack along the quad's
     * diagonal, the background layer showing through (HP0202 --fixcam 1:
     * 42 exact fogColour pixels in thin runs, 0 with --nofog).  The GPU-
     * faithful reproduction: the diagonal is INCLUSIVE on exactly one
     * half and EXCLUSIVE on the other, deterministically — tri1
     * (DIAG_A_INCL: the diagonal v1-v2 is the edge opposite the packet-A
     * vertex, w0 — unaffected by the V1/V2 canonicalization swap) draws
     * it, tri2 (DIAG_B_EXCL: the diagonal is opposite the packet-B
     * vertex — w1, w2 after the swap) never does.  Exactly one half
     * covers every on-diagonal pixel: no crack, no double-draw (the
     * additive-water classes stay single-covered).  DIAG_OFF at every
     * non-quad caller keeps the pure top-left law.                    */
    /* W128-D (D3-F2) — THE FLAT PER-QUAD OTZ SLAB. The engine resolves
     * quad-vs-quad visibility ENTIRELY by the Ordering Table: Gfx_MeshDraw
     * computes ONE OTZ per quad — the MAX of the 4 vertex SZs (Q8),
     * `<=0 -> skip', `<=32 -> 32', `> field_1C -> skip' — and addPrim's the
     * WHOLE quad at tag[(OTZ >> otShift) >> 2] (bodyprog_80056D8C.c:706-738
     * verbatim: the four keep-the-max ifs, the three culls, the :856/:859/
     * :874/:993 addPrim sites); GsDrawOt paints far bucket -> near bucket
     * LIFO, and the GPU has NO per-pixel depth anywhere. The PoC's only
     * per-pixel depth residue is this fb->z write (the PoC-internal
     * snow/rain/flare occlusion reference — see the v15 note below): it was
     * the interpolated per-pixel z (plus the per-TRIANGLE front-depth
     * substitution for behind corners), i.e. one gradient value per pixel
     * where the engine orders the quad by ONE flat OTZ. The flat slab makes
     * the reference read exactly the quad's own OT depth — the same integer
     * the entry's OT bucket came from (render_frame's creation site) — so
     * the flare gate's bucket comparison (sh1_fx_pass.c V43 E-14-4: the
     * occluder covers the tile iff its bucket is <= the flare's) now reads
     * the engine's own per-quad MAX-corner OT rule (closing that audit's
     * "per-pixel fb->z cannot model the per-quad MAX-corner OT rule"
     * residual). zSlab < 0 = the caller has no per-quad OTZ (the 2D fx
     * families) — the legacy per-pixel reference, unchanged. */
    /* accept BOTH windings (the glTF converter emits either order, matching
     * the engine's dual gte_nclip test which accepts a quad either way)     */
    RVert V0 = *vA, V1 = *vB, V2 = *vC;

    /* w90e — THE GPU PACKET BOUNDARY: the 11-bit signed vertex wrap. The GP0
     * polygon packet stores each vertex X/Y as s16 words, and the GPU reads
     * the low 11 bits of EACH AXIS sign-extended (swanstation gpu_types.h:
     * 128-134 GPUVertexPosition: BitField<uint32_t,int32_t,0,11> x /
     * BitField<uint32_t,int32_t,16,11> y — BOTH axes 11-bit signed, loaded
     * per vertex in gpu_sw.cpp:671-678 `GPUVertexPosition vp{word};
     * vert->x = m_drawing_offset.x + vp.x` — the wrap happens at load, the
     * drawing offset is added AFTER it). A coordinate outside [-1024,1023]
     * therefore wraps by TWO'S-COMPLEMENT TRUNCATION of bit 10: the authored
     * billboard diamond corner at center-relative x=+1066 (the CPU's
     * `sxy.vx + temp_v1_4`, billboard.c:294-301, setXY4's s16 store) lands
     * at 1066-2048 = -982 — the corner MIRRORS across the screen center and
     * the sprite explodes, the notorious PS1 close-sprite blowup. GTE-fed
     * mesh vertices NEVER wrap: PushSXY saturates SXY2 to [-1024,1023]
     * before the store (gte.cpp:353-380 — the w77 no-near-clip stretch
     * window; gte_snap_screen the float twin), so for every mesh/water
     * quad this is the identity; only the CPU-AUTHORED screen-space quads
     * (the w77 billboard sprite rebuild, sh1_render.c:1325-1385 — the ONE
     * PoC family that authors packet coords in screen space) can exceed
     * the window. The wrap runs on the ENGINE lattice (the packet's own
     * integer, sx/engScale - the 160/112 center) BEFORE the w77
     * size-limit test below, exactly the load-then-cull order of
     * gpu_sw.cpp:671-678 -> :683-699 (bbox tick test) and the backend
     * re-test gpu_sw_backend.cpp:452-455 (all on the wrapped+offset
     * coords). The drawing-area clip below is the post-offset span clip
     * (swanstation DrawSpan gpu_sw_backend.cpp:363-382: left<=x<=right,
     * the rows gated top<=y<=bottom in the DrawTriangle walk :563-589,
     * the engine's area {0,SCREEN_FRAMEBUFFER_Y_INTERLACED,
     * 320,224}, screen/data.h:7-17 + draw.c:42-43 — the PoC's own FB). */
    if (quantize && engScaleX > 0.5f && engScaleY > 0.5f) {
        RVert *W[3] = { &V0, &V1, &V2 };
        for (int k = 0; k < 3; k++) {
            int rx = (int)lrintf(W[k]->sx / engScaleX) - 160;  /* packet X   */
            int ry = (int)lrintf(W[k]->sy / engScaleY) - 112;  /* packet Y   */
            int wx = ((rx & 0x7FF) ^ 0x400) - 0x400;   /* sext11 — the      */
            int wy = ((ry & 0x7FF) ^ 0x400) - 0x400;   /* BitField load     */
            if (wx != rx || wy != ry) {                /* wrapped: the GPU  */
                W[k]->sx = (float)(160 + wx) * engScaleX; /* boundary fired */
                W[k]->sy = (float)(112 + wy) * engScaleY;
                if (getenv("FOGPOC_WRAPDBG"))
                    fprintf(stderr, "[WRAPDBG] v%d (%d,%d) -> (%d,%d)\n",
                            k, rx, ry, wx, wy);
            }
        }
    }

    /* the area/canonicalization runs on the POST-WRAP geometry — a wrapped
     * corner can flip the winding (and degenerate a quad to area 0, which
     * the hardware's own edge walker likewise draws as nothing) — exactly
     * the console's load-then-rasterize order (the wrap at gpu_sw.cpp:
     * 671-678 precedes the backend's y-sort, gpu_sw_backend.cpp:428-446). */
    float area = (V1.sx - V0.sx) * (V2.sy - V0.sy) - (V2.sx - V0.sx) * (V1.sy - V0.sy);
    if (area == 0.0f) return;
    /* W125-R3: remember the canonicalization swap — the DDA's core-vertex
     * chain below must see the PACKET order (vA,vB,vC), which the swap
     * exchanges (see the W125-R3 note at the core selection).            */
    int canonicalSwapped = 0;
    if (area < 0.0f) {                     /* canonicalize to CCW in screen space */
        RVert t = V1; V1 = V2; V2 = t;
        area = -area;
        canonicalSwapped = 1;
    }
    float x0 = V0.sx, y0 = V0.sy, x1 = V1.sx, y1 = V1.sy, x2 = V2.sx, y2 = V2.sy;
    float inv = 1.0f / area;

    /* w77 — THE GPU PRIMITIVE SIZE LIMITS. The PS1 GPU draws no polygon
     * wider than 1024 or taller than 512 screen pixels: swanstation's
     * software rasterizer returns WITHOUT drawing when any pairwise
     * |dx| >= MAX_PRIMITIVE_WIDTH (1024) or the top-to-bottom span
     * >= MAX_PRIMITIVE_HEIGHT (512) (gpu_sw_backend.cpp:452-455, the
     * constants gpu_types.h:16), and the hardware behaves the same (an
     * oversized primitive is dropped, not clipped). The old code only
     * clamped the bounding box to the framebuffer, so an over-wide polygon
     * was drawn cropped — a wall spanning both GTE saturation edges
     * (-864..1183 = 2047 engine px, the near-plane stretch) painted where
     * the console shows nothing. The test is in ENGINE pixels (the GPU's
     * own lattice: the PoC's sx/sy divided by the engine scale — exactly
     * the integer GPU coordinates swanstation compares) and runs on the
     * canonicalized (CCW-sorted) corner set like the reference's y-sorted
     * v0/v1/v2: the three pairwise x spans and the full y span. */
    {
        float sX = engScaleX > 1e-6f ? engScaleX : 1.0f;
        float sY = engScaleY > 1e-6f ? engScaleY : 1.0f;
        float ex0 = x0 / sX, ex1 = x1 / sX, ex2 = x2 / sX;
        float eyTop = fminf(y0, fminf(y1, y2)) / sY;
        float eyBot = fmaxf(y0, fmaxf(y1, y2)) / sY;
        if (fabsf(ex1 - ex0) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            fabsf(ex2 - ex1) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            fabsf(ex2 - ex0) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            (eyBot - eyTop) >= (float)GPU_MAX_PRIMITIVE_HEIGHT) {
            /* W93-A evidence probe (FOGPOC_LIMITDBG): count the rejected
             * oversized primitives — the console drops them, it does not
             * clip them (swanstation gpu_sw_backend.cpp:452-455).       */
            if (getenv("FOGPOC_LIMITDBG")) {
                static int nRej;
                nRej++;
                fprintf(stderr, "[LIMITDBG] rejected prim #%d "
                        "(spanX %.0f/%.0f/%.0f spanY %.0f)\n", nRej,
                        fabsf(ex1 - ex0), fabsf(ex2 - ex1), fabsf(ex2 - ex0),
                        eyBot - eyTop);
            }
            return;
        }
    }

    int minx = (int)floorf(fminf(x0, fminf(x1, x2)));
    int maxx = (int)ceilf (fmaxf(x0, fmaxf(x1, x2)));
    int miny = (int)floorf(fminf(y0, fminf(y1, y2)));
    int maxy = (int)ceilf (fmaxf(y0, fmaxf(y1, y2)));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= fb->w) maxx = fb->w - 1;
    if (maxy >= fb->h) maxy = fb->h - 1;
    if (minx > maxx || miny > maxy) return;

    float z0 = V0.z, z1 = V1.z, z2 = V2.z;
    /* w77 (the no-near-clip stretch companion): a behind-camera corner
     * carries the GTE's saturated SZ3 = 0 (transform_item2). The GPU has
     * no depth buffer at all — fb->z is ONLY the PoC's snow/rain/flare
     * occlusion reference — so the stretched part of the polygon must not
     * reference a depth that dips to 0 at the behind corner (it would
     * occlude every flake in front of the wall): the saturated corner takes
     * the triangle's FRONT depth on the legacy per-pixel path, and the
     * quad's own flat OTZ slab (the MAX vertex SZ the engine orders the
     * quad by, W128-D D3-F2) when the caller passes one. A front vertex
     * never has z == 0 (cw > 1e-6 -> z > 1e-6), so the substitution is
     * exact for the stretched class. */
    {
        float zmax = fmaxf(z0, fmaxf(z1, z2));
        if (z0 <= 0.0f) z0 = zmax;
        if (z1 <= 0.0f) z1 = zmax;
        if (z2 <= 0.0f) z2 = zmax;
    }
    int persp = opts->linear; /* perspective-correct in modern mode */

    /* ---- v21: the DuckStation UV DDA (affine/ps1 path only) -------------- */
    uint32_t ddaU0 = 0, ddaV0 = 0, ddaDudx = 0, ddaDudy = 0,
             ddaDvdx = 0, ddaDvdy = 0;
    int64_t ddaX0 = 0, ddaY0 = 0;
    double ddaKX = 0.0, ddaKY = 0.0;
    int ddaValid = 0;
    /* W125-R4: the six gouraud planes (vcol rgb + the folded veil ocol rgb)
     * ride the SAME truncated integer DDA — see the init in the block.     */
    uint32_t ddaCsx[6] = {0}, ddaCsy[6] = {0}, ddaC0[6] = {0};
    int ddaCValid = 0;
    if (!persp && tex && tw > 0 && th > 0 && tw <= 256 && th <= 256 &&
        engScaleX > 0.5f && engScaleY > 0.5f) {
        /* engine-space integer vertex coords: the PoC's sx/sy are the GTE
         * screen coords scaled onto the output lattice (gte_snap_screen
         * floors to exact multiples), so sx/engScaleX recovers DuckStation's
         * integer GPU vertex position (lrintf kills the float round-trip). */
        int32_t ex[3], ey[3], iu[3], iv[3];
        for (int k = 0; k < 3; k++) {
            const RVert *V = (k == 0) ? &V0 : (k == 1) ? &V1 : &V2;
            ex[k] = (int32_t)lrintf(V->sx / engScaleX);
            ey[k] = (int32_t)lrintf(V->sy / engScaleY);
            /* the packet's integer texel UVs (the converter wrote u_norm =
             * u_texel / tex_w, so u_norm * tw round-trips the integer)      */
            iu[k] = (int32_t)lrintf(V->u * (float)tw);
            iv[k] = (int32_t)lrintf(V->v * (float)th);
        }
        /* ATTRIB_DETERMINANT on the sorted-triangle basis — sort-invariant
         * (numerator and denominator flip together), so anchoring at V0 is
         * exact. det==0 cannot happen for a triangle that passed the area
         * test (output area = scaleX*scaleY*engine det), guarded anyway.   */
        int32_t det = (ex[1]-ex[0])*(ey[2]-ey[1]) - (ex[2]-ex[1])*(ey[1]-ey[0]);
        if (det != 0) {
            int32_t det_ux = (ex[1]-ex[0])*(iu[2]-iu[1]) - (ex[2]-ex[1])*(iu[1]-iu[0]); /* det(x,u) = du/dy num */
            int32_t det_uy = (iu[1]-iu[0])*(ey[2]-ey[1]) - (iu[2]-iu[1])*(ey[1]-ey[0]); /* det(u,y) = du/dx num */
            int32_t det_vx = (ex[1]-ex[0])*(iv[2]-iv[1]) - (ex[2]-ex[1])*(iv[1]-iv[0]); /* det(x,v) = dv/dy num */
            int32_t det_vy = (iv[1]-iv[0])*(ey[2]-ey[1]) - (iv[2]-iv[1])*(ey[1]-ey[0]); /* det(v,y) = dv/dx num */
            /* ATTRIB_STEP: (u32)(det_attr * 4096 / det) << 12 — truncating
             * division toward zero (C s32/s64 semantics), the negative
             * gradients wrap through u32 exactly like the hardware.
             * DuckStation's axis assignment (gpu_sw_backend.cpp:312-316:
             * dudx = CALCIS(u, y); dudy = CALCIS(x, u)) — the
             * along-SPAN step uses det(attr, y), the along-EDGE step uses
             * det(x, attr). Verified by solving the attribute plane
             * directly: du/dx = det(u,y)/det, du/dy = det(x,u)/det.       */
            ddaDudx = (uint32_t)(int32_t)((int64_t)det_uy * 4096 / det) << 12;
            ddaDudy = (uint32_t)(int32_t)((int64_t)det_ux * 4096 / det) << 12;
            ddaDvdx = (uint32_t)(int32_t)((int64_t)det_vy * 4096 / det) << 12;
            ddaDvdy = (uint32_t)(int32_t)((int64_t)det_vx * 4096 / det) << 12;
            /* W2-B2 F1: anchor at the CORE VERTEX, DuckStation's own choice
             * (gpu_sw_backend.cpp:409-447 + the i_group init at :491-500).
             * The cvtemp network — decode: every branch of the comparison
             * chain marks the slot holding the x-MINIMUM vertex (v1<=v0 &&
             * v2<=v1 -> slot 2; v1<=v0 && v2>v1 -> slot 1, v1 is min;
             * v1>v0 && v2<v0 -> slot 2, v2 is min; else slot 0, v0 is min),
             * and the y-sort swap network that follows permutes the cvtemp
             * bits so the FINAL core_vertex = cvtemp>>1 still indexes that
             * same x-min vertex (verified by tracing the permutations).
             * Why the anchor matters: the steps are the TRUNCATED s32
             * quotients (slope error < 1 Q12 unit each); u(x) = u_anchor +
             * S*(x - x_anchor) is exact from ANY anchor, but the VALUE at
             * any far vertex differs per anchor by slope_err * lever_arm —
             * anchoring at V0 (a corner) left the whole triangle's sampling
             * offset vs the emulator by up to slope_err * full_span (~0.24
             * texel on a 1000-px span). Anchoring at DuckStation's own
             * vertex removes the constant offset: with the same truncated
             * steps and the same +2048 rounding, the Q24 accumulator at
             * every pixel is now bit-identical (the per-pixel readout here
             * is exact i64 math + a u32 cast; DuckStation's u32 wrapping
             * adds/multiplies give the same mod-2^32 value — ring
             * homomorphism, no inner truncating shifts on either side).
             *
             * W125-R3: the chain runs on the PACKET order (vA,vB,vC), not
             * on the canonicalized (V0,V1,V2). SwanStation computes cvtemp
             * on the three pointers EXACTLY as DrawPolygon passed them
             * (gpu_sw_backend.cpp:410-417) and only THEN y-sorts, the swap
             * network permuting the cvtemp bits so the tracked vertex —
             * the x-MINIMUM, with the packet order's tie-break — is
             * preserved (:418-447). This rasterizer canonicalizes FIRST
             * (the area<0 V1<->V2 swap above) and ran the same chain on
             * the swapped order, which re-orders the x-tie breaks: with
             * A(5,0) B(5,400) C(10,200) (negative area) the GPU anchors at
             * B (packet slot 1: v1.x<=v0.x && v2.x>v1.x) while the
             * canonicalized chain (A,C,B) anchors at A (slot 0) — two
             * different vertices, both x-minimal. The steps are
             * permutation-invariant (numerator and denominator flip
             * together), but the truncated step times the lever arm
             * shifts the whole plane by a CONSTANT: 70/715 doubly-covered
             * px of that triangle sample a different texel
             * (tools/tests/w125_raster_lens_harness.c FINDING 3; 0 with the
             * packet-order chain). So: evaluate the chain on the packet
             * order's x's and map the chosen slot back through the
             * canonicalization swap. */
            int core;
            {
                int p1x = canonicalSwapped ? ex[2] : ex[1];   /* packet slot 1 */
                int p2x = canonicalSwapped ? ex[1] : ex[2];   /* packet slot 2 */
                if (p1x <= ex[0]) {
                    if (p2x <= p1x) core = 2;
                    else            core = 1;
                } else if (p2x < ex[0]) core = 2;
                else                      core = 0;
                if (canonicalSwapped) {          /* packet slot -> canonical slot */
                    if (core == 1)      core = 2;
                    else if (core == 2) core = 1;
                }
            }
            /* UVStepper::Init: (u << 12) + (1 << 11), all << 12 -> Q24 texel */
            ddaU0 = ((uint32_t)(uint8_t)iu[core] << 24) + (2048u << 12);
            ddaV0 = ((uint32_t)(uint8_t)iv[core] << 24) + (2048u << 12);
            ddaX0 = (int64_t)ex[core] * 4096;   /* anchor pos, Q12 engine px */
            ddaY0 = (int64_t)ey[core] * 4096;
            ddaKX = 4096.0 / (double)engScaleX; /* output px -> Q12 engine px */
            ddaKY = 4096.0 / (double)engScaleY;
            ddaValid = 1;
            /* W125-R4: the six gouraud planes (vcol rgb + the folded veil
             * ocol rgb — the engine's separate fog G4 rides the same corners
             * and the same split, so its color plane is the same DDA with
             * other corner values) take the GPU's own interpolator, not the
             * exact float barycentric: swanstation derives r/g/b with
             * CalcIDeltas' TRUNCATING s32 quotients (gpu_sw_backend.cpp:
             * 300-307 — the same CALCIS(attr,y)/CALCIS(x,attr) numerators and
             * the same denom as the UVs), initializes ig.r/g/b at the core
             * vertex with the same +2048 Q12 half-unit bias (:495-500) and
             * reads ig.r >> 24 per pixel (:389-392, uint8_t). The exact
             * plane + 0.5f rounding this replaces differs wherever the
             * truncated step times the lever arm carries the accumulator
             * across a level boundary: on a 280x190 gradient triangle
             * 801/873/402 channel samples flip one 8-bit level and 254
             * final 5-bit modulated channels differ
             * (tools/tests/w125_raster_lens_harness.c FINDING 4 — 0/0/0 and 0
             * with this DDA, i.e. bit-exact). The corner colors are the
             * packet's u8 values (gte_dpcl_fc0 clamps 0..255, sh1_env.c:
             * 381-398), so the (uint8_t) init cast is lossless. Same gating
             * as the UV DDA (ps1/affine + textured + native scale); the
             * untextured and modern paths keep the float form. */
            {
                int chan[6][3];
                for (int c = 0; c < 3; c++) {
                    chan[c][0] = V0.vcol[c]; chan[c][1] = V1.vcol[c]; chan[c][2] = V2.vcol[c];
                    chan[3 + c][0] = V0.ocol[c]; chan[3 + c][1] = V1.ocol[c]; chan[3 + c][2] = V2.ocol[c];
                }
                for (int c = 0; c < 6; c++) {
                    int32_t det_cx = (chan[c][1] - chan[c][0]) * (ey[2] - ey[1])
                                   - (chan[c][2] - chan[c][1]) * (ey[1] - ey[0]); /* det(c,y) = dc/dx num */
                    int32_t det_cy = (ex[1] - ex[0]) * (chan[c][2] - chan[c][1])
                                   - (ex[2] - ex[1]) * (chan[c][1] - chan[c][0]); /* det(x,c) = dc/dy num */
                    ddaCsx[c] = (uint32_t)(int32_t)((int64_t)det_cx * 4096 / det) << 12;
                    ddaCsy[c] = (uint32_t)(int32_t)((int64_t)det_cy * 4096 / det) << 12;
                    ddaC0[c] = ((uint32_t)(uint8_t)chan[c][core] << 24) + (2048u << 12);
                }
                ddaCValid = 1;
            }
        }
    }

    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            /* v43 E-10-1: GPU-verbatim sample position — the PS1 GPU walks
             * INTEGER pixel coordinates (swanstation gpu_sw_backend.cpp
             * DrawSpan: x from x_start to x_bound at row y — no +0.5 center
             * offset anywhere; the UV DDA below already used this lattice).
             * The old +0.5f center sampling overfilled every near-horizontal
             * edge by ~0.5*(dx/dy) px per row (the (0,10),(100,11),(45,30)
             * wedge: +49 px on row 10 alone, GPU row 10 = 0 px).           */
            float px = (float)x, py = (float)y;
            /* barycentric — w2 from its own edge cross product (NOT
             * 1-w0-w1): the on-edge test below needs w_i == 0 EXACTLY,
             * and 1-w0-w1 carries an ulp of rounding (area*fl(1/area)
             * != 1 exactly) that would blur the fill rule.            */
            float w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) * inv;
            float w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) * inv;
            float w2 = ((x0 - px) * (y1 - py) - (x1 - px) * (y0 - py)) * inv;
            /* v43 E-10-1: the GPU fill rule — top-left INCLUSIVE,
             * right/bottom EXCLUSIVE (the Mednafen convention swanstation
             * implements). gpu_sw_backend.cpp:260-263 MakePolyXFP(x) =
             * (x<<32) + (1 - 2^-21) biases every span boundary, :281-284
             * GetPolyXFP_Int reads back via >>32, :360-402 DrawSpan draws
             * x in [x_start, x_bound) over rows [y_top, y_bottom)
             * (:544-595): an integer point exactly ON the left/top boundary
             * is drawn, exactly ON the right/bottom boundary is not. In
             * edge-function terms for the canonicalized positive-area
             * order (w_i == 0 <-> P on edge V_i->V_j, interior w > 0,
             * dE/dx = -dy so dy < 0 is the left boundary): accept w == 0
             * only on TOP (dy == 0 && dx > 0) and LEFT (dy < 0) edges;
             * reject on RIGHT (dy > 0) and BOTTOM (dy == 0 && dx < 0).
             * The old all-inclusive test double-drew every shared diagonal
             * (10 centers on a 10x10 quad split engine-style) — additive
             * RP_ADD_TEX water double-brightened each one.                    */
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            /* W182 (#823): the shared v1-v2 diagonal of a reconstructed
             * quad — INCLUSIVE on tri1 (the w_i rejection skipped for the
             * diagonal's own weight), EXCLUSIVE on tri2 (the trailing
             * catch below rejects it unconditionally).  The outer edges
             * keep the pure top-left law on both halves.                */
            const int diagInclW = (diagRule == DIAG_A_INCL) ? 0 : -1;
            const int diagExclW = (diagRule == DIAG_B_EXCL)
                ? (canonicalSwapped ? 2 : 1) : -1;
            if (w0 == 0.0f && diagInclW != 0 &&
                (y2 > y1 || (y2 == y1 && x2 < x1))) continue;
            if (w1 == 0.0f && diagInclW != 1 &&
                (y0 > y2 || (y0 == y2 && x0 < x2))) continue;
            if (w2 == 0.0f && diagInclW != 2 &&
                (y1 > y0 || (y1 == y0 && x1 < x0))) continue;
            if (diagExclW >= 0 &&
                (diagExclW == 0 ? w0 : diagExclW == 1 ? w1 : w2) == 0.0f)
                continue;   /* the exclusive half: the diagonal never draws */

            float z = w0 * z0 + w1 * z1 + w2 * z2;
            size_t pi = (size_t)y * fb->w + x;

            /* v15 — THE Z-FIGHTING FIX (engine-verbatim): the PSX GPU has NO
             * depth buffer (swanstation's software backend rasterizes in
             * pure GP0 command order — ShadePixel/DrawSpan,
             * gpu_sw_backend.cpp:79-217/:358-403, no per-pixel depth
             * anywhere), and the
             * engine resolves quad-vs-quad visibility ENTIRELY by the
             * Ordering Table: every prim of Gfx_MeshDraw — STP or not — is
             * addPrim'd into tag[(MAX_vertex_SZ_Q8 >> otShift) >> 2]
             * (bodyprog_80056D8C.c:854-873, all fog/enum branches), and
             * GsDrawOt walks the buckets far -> near with addPrim head-
             * insertion LIFO within a bucket. The v11-v14 per-pixel float
             * depth comparison (`z >= fb->z[pi]`) between two overlapping
             * quads whose interpolated z crossed under the GTE vertex snap
             * was the reported texture/model flickering: the per-pixel
             * winner flipped frame to frame (measured: clean two-state
             * 24<->107 alternation on the road seams and thin overhead
             * features — see worklog v15-1). The quads now draw in the
             * engine's per-quad OT order (render_frame); the depth WRITE
             * below stays ONLY as the snow/rain occlusion reference (the
             * v4-era documented PoC refinement — the engine has no such
             * test; flakes there ride the OT buckets alone): the painter
             * walk leaves fb->z holding the nearest-bucket covering quad's
             * depth at each pixel, a stable deterministic value. */

            /* interpolate attributes */
            float u, v;
            if (persp) {
                float iw0 = w0 / z0, iw1 = w1 / z1, iw2 = w2 / z2;
                float iw = iw0 + iw1 + iw2;
                u = (iw0 * V0.u + iw1 * V1.u + iw2 * V2.u) / iw;
                v = (iw0 * V0.v + iw1 * V1.v + iw2 * V2.v) / iw;
            } else {
                u = w0 * V0.u + w1 * V1.u + w2 * V2.u;
                v = w0 * V0.v + w1 * V1.v + w2 * V2.v;
            }
            /* v43 E-10-3: the GPU gouraud DDA evaluates the color plane at
             * the span's INTEGER position — gpu_sw_backend.cpp DrawSpan:
             * x_ig_adjust = x_start; AddIDeltas_DX(ig, idl, x_ig_adjust);
             * AddIDeltas_DY(ig, idl, y) (:366/384-385), initialized at the
             * core vertex with the +2048 Q12 (+0.5-unit) rounding bias
             * (:495-497 — the +0.5f below) and stepped per integer x
             * (:389-391) — the SAME integer lattice the UV DDA below
             * already evaluates at, NOT the pixel center (x+0.5, y+0.5).
             * All six gouraud interpolations (vcol + the folded veil
             * ocol) move to the integer-position weights; the +0.5f
             * rounding bias stays (it is the GPU's own init bias).
             * Coverage keeps the pixel-center test here; E-10-1's
             * fill-rule fix lands the integer sample position for
             * coverage and then shares these same weights.
             *
             * W125-R4: on the DDA path the colors are no longer the exact
             * float barycentric + 0.5f — they are the GPU's own truncated
             * color DDA (the block init above), read out at the same Q12
             * displacement from the same core-vertex anchor as the UVs.
             * The float form stays for the paths without the DDA
             * (untextured / modern / non-native scale).                     */
            int64_t dxq = (int64_t)(x * ddaKX) - ddaX0;
            int64_t dyq = (int64_t)(y * ddaKY) - ddaY0;
            int vr, vg, vb, orr, og, ob;
            if (ddaCValid) {
                int cout[6];
                for (int c = 0; c < 6; c++) {
                    int64_t csum = (int64_t)ddaC0[c]
                                 + (((int64_t)(int32_t)ddaCsx[c] * dxq) >> 12)
                                 + (((int64_t)(int32_t)ddaCsy[c] * dyq) >> 12);
                    cout[c] = (int)((uint32_t)csum >> 24) & 0xFF;
                }
                vr = cout[0]; vg = cout[1]; vb = cout[2];
                orr = cout[3]; og = cout[4]; ob = cout[5];
            } else {
                float gx = (float)x, gy = (float)y;
                float gw0 = ((x1 - gx) * (y2 - gy) - (x2 - gx) * (y1 - gy)) * inv;
                float gw1 = ((x2 - gx) * (y0 - gy) - (x0 - gx) * (y2 - gy)) * inv;
                float gw2 = 1.0f - gw0 - gw1;
                vr = (int)(gw0 * V0.vcol[0] + gw1 * V1.vcol[0] + gw2 * V2.vcol[0] + 0.5f);
                vg = (int)(gw0 * V0.vcol[1] + gw1 * V1.vcol[1] + gw2 * V2.vcol[1] + 0.5f);
                vb = (int)(gw0 * V0.vcol[2] + gw1 * V1.vcol[2] + gw2 * V2.vcol[2] + 0.5f);
                orr = (int)(gw0 * V0.ocol[0] + gw1 * V1.ocol[0] + gw2 * V2.ocol[0] + 0.5f);
                og = (int)(gw0 * V0.ocol[1] + gw1 * V1.ocol[1] + gw2 * V2.ocol[1] + 0.5f);
                ob = (int)(gw0 * V0.ocol[2] + gw1 * V1.ocol[2] + gw2 * V2.ocol[2] + 0.5f);
            }

            /* ---- the texel sample: W103's TWO SOURCES ----------------------
             * rt (the material's raw payload) = the GPU's own texel pipeline
             * (rawtex_entry + rawtex_unpack — the LIVE nibble/byte -> CLUT
             * row lookup + the TWIN mask law) on the SAME u8 lattice the DDA
             * evaluates; rt == NULL = the converter's pre-expanded RGBA8
             * blob (tex_sample_engine / tex_sample — the legacy paths,
             * byte-identical). The DDA accumulators are computed ONCE
             * (the v21 block) and read out by whichever source samples. */
            uint32_t uq24 = 0, vq24 = 0;
            if (ddaValid) {
                /* v21 GPU-verbatim UV: evaluate the Q24 accumulator at the
                 * PIXEL'S OWN coordinate (cell start — DuckStation's integer
                 * current_x/current_y; exactly (x, y) at native scale 1.0).
                 * displacement in Q12 engine px; each gradient term is
                 * (Q24-texel/px * Q12-px) >> 12 = Q24 texel — identical to
                 * DuckStation's integer-pixel accumulation when the output
                 * lattice IS the engine grid, its natural extension when
                 * the presentation supersamples it. All adds wrap in u32
                 * exactly like the hardware stepper.                            */
                /* (int32_t) re-widens the u32-wrapped gradients with their
                 * TWO'S-COMPLEMENT SIGN — DuckStation accumulates them in
                 * u32 modular arithmetic, where the wrapped bit pattern of a
                 * negative step ADDS as negative; a plain (int64_t)u32
                 * widening would read it as a huge positive and race the
                 * accumulator through the whole texture page (the v21-blob
                 * bug). The final (uint32_t) cast restores the mod-2^32 wrap
                 * of the u32 stepper exactly.                                   */
                int64_t usum = (int64_t)ddaU0
                             + (((int64_t)(int32_t)ddaDudx * dxq) >> 12)
                             + (((int64_t)(int32_t)ddaDudy * dyq) >> 12);
                int64_t vsum = (int64_t)ddaV0
                             + (((int64_t)(int32_t)ddaDvdx * dxq) >> 12)
                             + (((int64_t)(int32_t)ddaDvdy * dyq) >> 12);
                uq24 = (uint32_t)usum;
                vq24 = (uint32_t)vsum;
            }
            int tr, tg, tb, ta;
            if (rt) {
                /* W103: the RAW decode — the GPU's own CLUT lookup on the
                 * Truncate8 texel coordinate (the DDA accumulator's own u8
                 * readout; the float fallback keeps the plane's texel
                 * coordinate through the same u8 wrap). The TWIN mask +
                 * the out-of-sheet hole law live in rawtex_entry.           */
                int tu, tv;
                if (ddaValid) {
                    tu = (int)((uq24 >> 24) & 0xFFu);
                    tv = (int)((vq24 >> 24) & 0xFFu);
                } else {
                    tu = (int)floorf(u * (float)rt->sheetW);
                    tv = (int)floorf(v * (float)rt->sheetH);
                    tu %= 256; if (tu < 0) tu += 256;   /* the u8 texcoord  */
                    tv %= 256; if (tv < 0) tv += 256;   /* wrap             */
                }
                rawtex_unpack(rawtex_entry(rt, tu, tv), rt->stp,
                              &tr, &tg, &tb, &ta);
                /* W103 evidence probe (FOGPOC_RAWTEXDBG, A/B proof only):
                 * count the LIVE rawtex samples — the path's liveness proof
                 * (the render itself must stay byte-identical to the RGBA8
                 * fallback for in-range quads). */
                /* W103 evidence probe (FOGPOC_RAWTEXDBG, A/B proof only):
                 * dump the first LIVE rawtex samples — the path's liveness
                 * proof (the render itself must stay byte-identical to the
                 * RGBA8 fallback for in-range quads, the md5 A/B gate). */
                if (getenv("FOGPOC_RAWTEXDBG")) {
                    static long nRaw;
                    if (nRaw < 8)
                        fprintf(stderr, "[RAWTEX] sample #%ld uv=(%d,%d) "
                                "bpp=%d sheet=%dx%d\n", nRaw, tu, tv,
                                rt->bpp, rt->sheetW, rt->sheetH);
                    nRaw++;
                }
            } else {
                const uint8_t *tp = ddaValid
                    ? tex_sample_engine(tex, tw, th, uq24, vq24)
                    : tex_sample(tex, tw, th, u, v);
                tr = tp[0]; tg = tp[1]; tb = tp[2]; ta = tp[3];
            }

            /* engine two-layer fog, identical formula for OPAQUE and STP
             * quads (Gfx_MeshDraw path B computes the same per-vertex
             * vcolor/overlay colors for both; only the per-texel STP alpha
             * differs):
             *   textured GT4: dst = (texel * vcolor) >> 7   (PS1 modulate,
             *                   128 = neutral — tintEff is in color units)
             *   fog overlay : dst += fogColor * f   (additive veil; the
             *                   only blend consistent with full-fog =
             *                   fogColor = the background quad color)
             * BLEND/MASK (STP) prims: per-texel punch-through (v14
             * engine-exact): the engine draws BOTH classes' textured quads
             * with the ST bit CLEAR (Gfx_MeshDraw STP branch adds no
             * setSemiTrans to poly3 — the semi-trans prim is the fog G4
             * veil; Gfx_BillboardDraw leaf GT4s are ST clear by design;
             * func_8005AC50's code 0x3C|isTransparent*2 ST-bit path is
             * only reached from field_B_0 models, and THRF9FD.IPD has
             * field_B_0=0 for all 32 objects). DuckStation
             * gpu_sw_backend.cpp:124-125: `texture_color == 0 -> return` is the
             * ONLY per-texel skip — a 0x0000 (black, STP=0) texel is not
             * drawn; every OTHER texel (STP bit set or not) writes OPAQUE
             * because transparency_enable is false for ST-clear prims.
             * The converter encodes exactly that hole set: alpha 0 = CLUT
             * 0x0000. So: ta == 0 -> skip (see-through hole); ta > 0 ->
             * the full fogged color (this includes converter alpha-127
             * STP-flag texels, which the ST-clear engine quad also draws
             * opaque — v13's `ta < 128` wrongly vanished them).
             * Visible texels take the full fogged color, so STP objects
             * fade to exactly fogColor at the fog distance like the game.
             *
             * v12 AUDIT NOTE (D2) — W79 RESOLVED (the fog G4 over STP
             * holes, the W75 missed-additions item). A literal reading of
             * Gfx_MeshDraw's STP branch (bodyprog_80056D8C.c:1153-1166
             * enum-0 / :851-869 enum!=0: OPAQUE textured GT4 + the
             * semi-trans fog G4 added LAST = drawn ON TOP over the whole
             * quad) requires STP holes to also receive the veil — and the
             * W75 owner ordered it in. The v12 rejection ("+33/255 mean,
             * washed out") predates three pieces of hard evidence:
             *   1. WHICH prims are the engine's STP class IS now known:
             *      the ripper exports the IPD pack byte-7 STP bit
             *      (bits1.flags & (1<<15), ipd2gltf.py:196-199) as the
             *      material-name suffix `_STP` — the ONLY THRF9FD
             *      hole-bearing mesh materials (THR0004F_pal14_STP,
             *      THR7201F_pal0_STP, THR7201H_pal3/4_STP). The engine
             *      class is per-prim data, not a guess.
             *   2. The class-B (non-STP) fog branch (:870-879/:1171-1179:
             *      setSemiTrans(poly3,1); addPrim(poly3); addPrim(veil)
             *      -> LIFO: veil UNDER the semi-trans GT4) has its texels
             *      blend B+V+F ONLY where the CLUT entry carries the STP
             *      bit — and every plain THRF9FD palette row was decoded
             *      from the shipped TIMs: ALL 16 entries STP-set, zero
             *      0x0000 (no holes, every texel blends -> the fused
             *      F+V composite above stays exactly right for class B).
             *      The _STP materials' rows are the inverse: STP-clear
             *      colors + one 0x0000 hole entry — the opaque GT4 + the
             *      veil ON TOP class.
             *   3. The veil G4's own blend: untextured semi-trans ALWAYS
             *      blends (swanstation gpu_sw_backend.cpp:147,156 — `||
             *      !texture_enable`), its ABR comes from the draw mode the
             *      DR_MODE sets right before it in the OT draw order
             *      (SetDrawMode(mode, 0, dtd=1, tpage 32), billboard.c:
             *      303-335 / bodyprog_80055028.c:130-131/164-165 — tpage
             *      0x20 bits 5-6 = 01 = ABR-1 BackgroundPlusForeground,
             *      DITHER ON) — the additive, dithered veil this raster
             *      already composites on texels. The G4's corners are the
             *      GT4's own corners, so its coverage IS the GT4's two
             *      triangles (the same split) — the veil lands on every
             *      covered pixel INCLUDING the 0x0000 holes, where the
             *      framebuffer still holds the farther-bucket background:
             *      hole = min(31, B5 + V5), the SAME per-pixel veil value
             *      (dither LUT quantize8(ocol)) the texels take.
             * The billboard MASK class gets the identical treatment
             * (Gfx_BillboardDraw billboard.c:303-335: the fog G4 rides the
             * same DR_PRIO mask ladder as Gfx_MeshDraw's STP branch —
             * see the ta == 0 block below). The water
             * family is exempt (func_80059E34 replaces the veil draw —
             * ocol = 0 there, so the zero-veil test below skips them). */
            if (ta == 0) {
                /* W104b — THE TREE-WHITE-HALO FIX. PSX 0x0000 hole
                 * (DuckStation: `texture_color == 0 -> return`,
                 * gpu_sw_backend.cpp:124). The hole takes NOTHING: the
                 * engine's fog-veil G4 is DR_PRIO-MASK-GATED away from
                 * the holes, so on hardware a hole shows the pure fog-wall
                 * background — never background + veil (the white halo).
                 *
                 * The engine ladder (decomp verbatim):
                 *   fog wall: WorldGfx_2dEffectsDraw
                 *     bodyprog_80055028.c:134-165 — the bucket chain is
                 *     DR_MODE -> SetPriority(prio1, 0, 1) -> the fog-wall
                 *     G4 -> SetPriority(prio0, 0, 0); the wall is drawn
                 *     with the prio1 state = SET-MASK ON, so the
                 *     full-screen fog wall MARKS every background pixel
                 *     (VRAM bit 15).
                 *   STP mesh quads: Gfx_MeshDraw
                 *     bodyprog_80056D8C.c:1153-1166 — chain: textured GT4
                 *     -> SetPriority(1,1) -> fog G4 -> SetPriority(0,0);
                 *     the veil draws with CHECK-MASK ON.
                 *   leaf billboards: Gfx_BillboardDraw billboard.c:303-335
                 *     — the identical GT4 -> prio(1,1) -> veil -> prio0
                 *     ladder.
                 * SetPriority(p, pbc, pbw) IS GP0 0xE6 (the old-SDK DR_PRIO;
                 * disassembled from the retail Psy-Q libgpu sys.o:0x1200-
                 * 0x1224: word = 0xE6000000 | (pbc?2:0) | (pbw?1:0)):
                 * pbc = bit 1 = CHECK mask before draw, pbw = bit 0 = SET
                 * mask while drawing (swanstation gpu_commands.cpp:316-325
                 * -> GPUSTAT bits 12/11; gpu_sw_backend.cpp:212-216:
                 * `if ((bg_color.bits & mask_and) != 0) return;` — a
                 * pixel whose DESTINATION carries bit 15 is NOT drawn).
                 * So the veil can never paint the marked background under
                 * a hole: it lands on the quad's own drawn texels only
                 * (check-gated to the unmarked pixels the GT4 just wrote);
                 * every 0x0000 hole stays the exact fog-wall color.
                 * W79/W93-A's "veil over the whole quad incl. the holes"
                 * reading missed the DR_PRIO packets of this very ladder
                 * and brightened the hole pixels background+veil — the
                 * reported white halo / pale billboard diamonds around the
                 * trees.
                 *
                 * FOGPOC_STPVEILON=1 restores the W79/W93-A composite for
                 * A/B proof (holes take background + veil). */
                if ((orr | og | ob) && getenv("FOGPOC_STPVEILON")) {
                    if (quantize) {
                        /* the veil G4's own two-step form: the gouraud
                         * color through the dither LUT
                         * (s_dither_lut[dy][dx][color], the untextured
                         * path gpu_sw_backend.cpp:148-150), then the
                         * ABR-1 saturating 5-bit add (:170-178)          */
                        int v5r = quantize8(orr, dither, x, y) >> 3;
                        int v5g = quantize8(og, dither, x, y) >> 3;
                        int v5b = quantize8(ob, dither, x, y) >> 3;
                        uint8_t *dp = fb->rgb + pi * 3;
                        int or5 = (dp[0] >> 3) + v5r; if (or5 > 31) or5 = 31;
                        int og5 = (dp[1] >> 3) + v5g; if (og5 > 31) og5 = 31;
                        int ob5 = (dp[2] >> 3) + v5b; if (ob5 > 31) ob5 = 31;
                        dp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
                        dp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                        dp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
                    } else {
                        /* modern (non-15-bit-framebuffer) mode: the fused
                         * 8-bit composite of the same add — no GPU
                         * counterpart to be faithful to                    */
                        int r = (int)fb->rgb[pi * 3 + 0] + orr;
                        int g = (int)fb->rgb[pi * 3 + 1] + og;
                        int b = (int)fb->rgb[pi * 3 + 2] + ob;
                        fb_put(fb, x, y, r, g, b, quantize, dither);
                    }
                }
                continue;
            }
            /* v15: painter's algorithm — the opaque depth write is now
             * UNCONDITIONAL (last-drawn covering quad wins, exactly like
             * the engine's OT paint-over); it never gates visibility.
             * V41 C-5: MASK (ST-clear punch-through leaf) prims write the
             * depth reference TOO — the engine's leaf GT4s are OPAQUE
             * (Gfx_BillboardDraw billboard.c:283 setPolyGT4, no
             * setSemiTrans; only their 0x0000 texels are holes), so a
             * ta>0 leaf texel COVERS the flare probe's 1x1 white TILE
             * (shLensFlareLightCenterIsVisible reads it back non-white).
             * BLEND semi-trans prims still write nothing (white + F
             * saturates at 0x7FFF — they never cover the tile).        */
            /* W128-D (D3-F2): the flat per-quad OTZ slab — the engine's
             * ONE depth per quad (see the signature block); zSlab < 0
             * keeps the legacy interpolated reference for the 2D fx
             * callers. */
            if (pass == RP_OPAQUE || pass == RP_MASK_TEX)
                fb->z[pi] = zSlab >= 0.0f ? zSlab : z;
            if ((pass == RP_ADD_TEX || pass == RP_AVG_TEX) && ta >= 128) {
                /* v37/W71: the STP-CLEAR texel of a semi-trans prim — the
                 * PS1 rule (swanstation gpu_sw_backend.cpp:154-157 `if
                 * (color.bits & 0x8000u || !texture_enable)' gates the ABR
                 * blend on the texel's own STP bit, the unblended color
                 * falling through to SetPixel, :216): the blend applies
                 * ONLY to texels whose STP bit is SET; STP-clear
                 * texels write OPAQUE. The converter's _STP alpha contract:
                 * 127 = STP SET (the blend class), 255 = STP CLEAR (the
                 * opaque class) — the v37 form keyed this branch on
                 * `ta < 128`, which catches the STP-SET texels and writes
                 * THEM opaque (inverted); it was DEAD CODE from V44 (the
                 * DR water floors moved to RP_SUB_TEX; no caller passed
                 * RP_ADD_TEX) so nothing regressed. W71 corrects the key
                 * BEFORE the first live use (the waterAdd B4==2 class —
                 * func_80059E34 case 2, the APU/SPU glow floors) and
                 * verifies it against a mixed-STP _WADD texture.
                 *
                 * V45 (audit C2-1): the fog/veil composite here is the
                 * engine's TWO-PRIM form — see the fall-through below
                 * (the opaque texel write + the veil G4, each separately
                 * 5-bit-quantized through the dither LUT, then
                 * sat31(F5+V5)).
                 * W141-R4 (audit annotation, no code change): the
                 * sat31(F5+V5) fold is the STP-SET-texel law of the
                 * engine's fog branch (bodyprog_80056D8C.c:870-879: the
                 * veil G4 UNDER the semi-trans GT4 — a blending texel
                 * composites B+V+F).  THIS branch is the STP-CLEAR
                 * texel, and that engine branch writes it OPAQUELY as
                 * F5 ALONE — the under-veil is REPLACED, not added to
                 * (the swanstation STP gate, gpu_sw_backend.cpp:154-157
                 * -> SetPixel :216).  The V5 fold is DEAD in the live
                 * corpus: the only RP_ADD_TEX caller (the func_80059E34
                 * case-2 waterAdd class, sh1_water.c:4716-4735) passes
                 * ocol=0 (:4730-4732 — no veil; the alternate draw
                 * replaces Gfx_MeshDraw's veil entirely), so V5=0 and
                 * min(31, F5+V5) degenerates to the engine-correct F5.
                 * A future veiled RP_ADD_TEX caller must write F5 alone
                 * here to match the engine.                              */
                if (quantize) {
                    int f5r = quantize8(((tr >> 3) * vr) >> 4, dither, x, y) >> 3;
                    int f5g = quantize8(((tg >> 3) * vg) >> 4, dither, x, y) >> 3;
                    int f5b = quantize8(((tb >> 3) * vb) >> 4, dither, x, y) >> 3;
                    int v5r = quantize8(orr, dither, x, y) >> 3;
                    int v5g = quantize8(og, dither, x, y) >> 3;
                    int v5b = quantize8(ob, dither, x, y) >> 3;
                    int or5 = f5r + v5r; if (or5 > 31) or5 = 31;
                    int og5 = f5g + v5g; if (og5 > 31) og5 = 31;
                    int ob5 = f5b + v5b; if (ob5 > 31) ob5 = 31;
                    uint8_t *dp = fb->rgb + pi * 3;
                    dp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
                    dp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                    dp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
                } else {
                    /* modern (non-15-bit-framebuffer) mode: unchanged fused
                     * 8-bit composite — no GPU counterpart to be faithful
                     * to.                                                     */
                    int r = (((tr >> 3) * vr) >> 4) + orr;
                    int g = (((tg >> 3) * vg) >> 4) + og;
                    int b = (((tb >> 3) * vb) >> 4) + ob;
                    fb_put(fb, x, y, r, g, b, quantize, dither);
                }
                continue;
            }
            if (pass == RP_ADD_TEX || pass == RP_ADD_TEX_STP) {
                /* v34 WATER: the runtime DWAVE material rewrite (func_8008E4EC
                 * -> Lm_MaterialFsImageApply1(..., blendMode=1) ->
                 * Material_FsImageApply: field_E = (tPage[0]&3)<<7 |
                 * (1<<5) | tPage[1]&0xF = 45 with img0 {tPage{0,13}}) makes
                 * the water-floor prims SEMI-TRANSPARENT ABR-1 ADDITIVE:
                 *   dst5 = B5 + F5, F5 = modulate(texel, vcolor) — clamp 31.
                 * (V44: this ADD branch now serves the school-water ABR-1
                 * surfaces only — the DR floor quads moved to RP_SUB_TEX,
                 * see the subtractive branch below.)
                 *
                 * The blend is additive with the BACKGROUND (the fog color
                 * under it), so the floor adds its animated texels over the
                 * scene instead of replacing them (the DR street reference:
                 * near-black water that only brightens where the flashlight
                 * vcolor lights it — level 4 gray base + green/warm streaks
                 * near the light, never a flat lit surface). The per-texel
                 * STP 0x0000 hole is preserved (F=0 -> B+0, a no-op). The
                 * fog veil (orr) still applies additively BELOW the floor
                 * texels exactly like the engine's veil-quad-then-GT4 OT
                 * order in the STP branch. No depth write (semi-trans
                 * prims never occlude later flakes — engine-true).
                 *
                 * v43 E-10-2: the add is the GPU's TWO-STEP 5-bit form —
                 * swanstation ShadePixel quantizes the modulated foreground
                 * to 5-bit THROUGH THE DITHER LUT FIRST
                 * (s_dither_lut[y&3][x&3][(texture_color.r * color_r) >> 4]
                 * = clamp5((F8 + D) >> 3), gpu_sw_backend.cpp:69-70/136-139),
                 * THEN does blargg's per-5-bit-channel saturating add (mode 1
                 * BackgroundPlusForeground, :170-178) = min(31, B5 + F5).
                 * The old one-step 8-bit sum folded expand(B5) = 8*B5 +
                 * floor(B5/4) (and the veil) into the pre->>3 domain, leaking
                 * the background's low bits through the single truncation:
                 * +1-channel errors on 6.7% of the (F8, B5) product space,
                 * all +1, never -1 (the v34 comment's "B5 + F5 saturating,
                 * engine-exact" claim was arithmetically false). Same two-
                 * step form as the engine's own sprite/gouraud blitters
                 * (fx_blit_sprite_quad / fx_blit_gouraud_tri / rain paths);
                 * expand(B5) >> 3 == B5 losslessly, so the readback is
                 * exact. quantize8(+DITHER4)+>>3 is the SAME dither chain
                 * the opaque path runs through fb_put.                             */
                const uint8_t *bg = fb->rgb + pi * 3;
                if (quantize) {
                    /* v48 (A-3): the V45 C2-1 per-prim dither form — the
                     * engine draws the veil quad and the textured GT4 as
                     * TWO prims, each through its own dither LUT pass
                     * (gpu_sw_backend.cpp:136-139 textured, :148-150 flat
                     * G4), THEN the ABR-1 saturating 5-bit add
                     * (:170-178). The old form fused F8+V8 through ONE
                     * quantize8 — the dither counted once instead of
                     * twice and the 8-bit pre->>3 sum leaked low bits
                     * (+1/31 on 43.75% of residue pairs) — the exact
                     * class V45 fixed in the STP-clear sub-branch and
                     * the opaque fall-through (the two-step pattern at
                     * :1220-1233 and :1432-1445 in this file). Saturation
                     * is monotone, so
                     * min(31, B5+V5+F5) == the engine's two-prim
                     * min(31, min(31, B5+V5) + F5).                        */
                    int f5r = quantize8(((tr >> 3) * vr) >> 4, dither, x, y) >> 3;
                    int f5g = quantize8(((tg >> 3) * vg) >> 4, dither, x, y) >> 3;
                    int f5b = quantize8(((tb >> 3) * vb) >> 4, dither, x, y) >> 3;
                    int v5r = quantize8(orr, dither, x, y) >> 3;
                    int v5g = quantize8(og, dither, x, y) >> 3;
                    int v5b = quantize8(ob, dither, x, y) >> 3;
                    int or5 = (bg[0] >> 3) + f5r + v5r; if (or5 > 31) or5 = 31;
                    int og5 = (bg[1] >> 3) + f5g + v5g; if (og5 > 31) og5 = 31;
                    int ob5 = (bg[2] >> 3) + f5b + v5b; if (ob5 > 31) ob5 = 31;
                    uint8_t *dp = fb->rgb + pi * 3;
                    dp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
                    dp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                    dp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
                } else {
                    /* modern (non-15-bit-framebuffer) mode: unchanged 8-bit
                     * one-step add — no GPU counterpart to be faithful to */
                    int r = (((tr >> 3) * vr) >> 4) + orr + (int)bg[0];
                    int g = (((tg >> 3) * vg) >> 4) + og + (int)bg[1];
                    int b = (((tb >> 3) * vb) >> 4) + ob + (int)bg[2];
                    fb_put(fb, x, y, r, g, b, quantize, dither);
                }
                continue;
            }
            if (pass == RP_AVG_TEX || pass == RP_AVG_TEX_STP) {
                /* W179 (chara-transparency audit): the CHARA ABR-0
                 * AVERAGE pass — B/2 + F/2 on the 5-bit channels (the
                 * e_BlendMode BlendMode_Average, gpu.h:24-29), the
                 * blargg HalfBackgroundPlusHalfForeground packed form
                 * per channel: (F5 + B5 - ((F5 ^ B5) & 1)) >> 1 — the
                 * same law fire_abr's mode-0 branch implements verbatim
                 * (sh1_render.c, gpu_sw_backend.cpp:163-167). The
                 * two-step dither form: the foreground is quantized
                 * through the dither LUT FIRST (the same
                 * quantize8(...)>>3 chain the ABR-1/2 branches run),
                 * the veil G4's own write (V5, the under-veil — the
                 * engine's own OT order) composites at its OWN ABR-1
                 * add BEFORE the textured GT4 averages the pair:
                 * avg5 = avg(min(31, B5 + V5), F5).
                 * Callers: the file-shipped stp=1 + Average class
                 * (MonsterIncubator's MAR materials — RP_AVG_TEX, the
                 * per-texel STP gate above; 369/369 prims AB-flagged +
                 * CHARA_FILE_INFOS :31 Average) and the ONE
                 * WorldGfx_CharaModelMaterialSet(BAR, 0) call (LAST4
                 * case 19, map7_s03_3.c:6762 — RP_AVG_TEX_STP, the
                 * forced class: :6761's TransparentSet(true) CLUT
                 * rewrite made every entry STP-set first). ta == 0
                 * stays the hole (the skip above); no depth write
                 * (semi-trans prims never occlude — engine-true). */
                const uint8_t *bg = fb->rgb + pi * 3;
                if (quantize) {
                    int f5r = quantize8(((tr >> 3) * vr) >> 4, dither, x, y) >> 3;
                    int f5g = quantize8(((tg >> 3) * vg) >> 4, dither, x, y) >> 3;
                    int f5b = quantize8(((tb >> 3) * vb) >> 4, dither, x, y) >> 3;
                    int v5r = quantize8(orr, dither, x, y) >> 3;
                    int v5g = quantize8(og, dither, x, y) >> 3;
                    int v5b = quantize8(ob, dither, x, y) >> 3;
                    int br = (bg[0] >> 3) + v5r; if (br > 31) br = 31;
                    int bgc = (bg[1] >> 3) + v5g; if (bgc > 31) bgc = 31;
                    int bb = (bg[2] >> 3) + v5b; if (bb > 31) bb = 31;
                    int or5 = (f5r + br - ((f5r ^ br) & 1)) >> 1;
                    int og5 = (f5g + bgc - ((f5g ^ bgc) & 1)) >> 1;
                    int ob5 = (f5b + bb - ((f5b ^ bb) & 1)) >> 1;
                    uint8_t *dp = fb->rgb + pi * 3;
                    dp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
                    dp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                    dp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
                } else {
                    /* modern (non-15-bit-framebuffer) mode: the 8-bit
                     * approximate average — no GPU counterpart to be
                     * faithful to (the same class as the ADD/SUB
                     * modern branches) */
                    int r = ((((tr >> 3) * vr) >> 4) + orr + (int)bg[0]) / 2;
                    int g = ((((tg >> 3) * vg) >> 4) + og + (int)bg[1]) / 2;
                    int b = ((((tb >> 3) * vb) >> 4) + ob + (int)bg[2]) / 2;
                    fb_put(fb, x, y, r, g, b, quantize, dither);
                }
                continue;
            }
            if (pass == RP_SUB_TEX) {
                /* V44 (the VIN water-CLUT research): the MIZ water-floor
                 * quads — func_80059E34(1) forces the tpage to
                 * (prim->u1 & 0x1FFFFF) | (0x140<<16) = 0x14D
                 * (bodyprog_80056D8C.c:1547): bits 0-3 = 0xD (x 832),
                 * bit 4 = 0 (y 0), bits 5-6 = 2 = ABR-2 B-F SUBTRACTIVE
                 * (swanstation GPUTransparencyMode::
                 * BackgroundMinusForeground, gpu_sw_backend.cpp:181-191:
                 * the blargg per-channel B5-F5 saturating at 0), bits 7-8
                 * = 2 = 15-bit DIRECT COLOR. F = modulate(liveTile T5,
                 * flat 56) — F8 = (T5*56)>>4 (the LUT INDEX is exact:
                 * ((tr>>3)*vr)>>4 == (T5*C8)>>4 bit-for-bit).
                 * All live-tile texels are STP-set -> every texel blends
                 * (subtracts). No veil, no depth write (semi-trans prims
                 * never occlude the flakes).
                 *
                 * V45 (audit A-F1): the subtract is the GPU's TWO-STEP
                 * 5-bit form — swanstation ShadePixel quantizes the
                 * modulated foreground to 5-bit THROUGH THE DITHER LUT
                 * FIRST (s_dither_lut[dy][dx][(texture_color.r *
                 * color_r) >> 4] = clamp5((F8 + D) >> 3),
                 * gpu_sw_backend.cpp:69-70/136-139 — the dither-off
                 * entry [2][3] = 0), THEN does the ABR-2 per-5-bit-
                 * channel saturating subtract (BackgroundMinusForeground,
                 * :181-191) = max(0, B5 - F5). The old one-step 8-bit
                 * form subtracted F8 from expand(B5) = 8*B5 + B5>>2
                 * BEFORE the single >>3, so the background's replication
                 * low bits leaked through the truncation: one 5-bit level
                 * too dark whenever (B5>>2) < (F8&7) while B5 > F8>>3
                 * (e.g. T5=31 -> F8=108, f5=13: B5=14 gives PoC 0 vs
                 * engine 1); never brighter than the hardware. Same
                 * two-step pattern as PR #107's RP_ADD_TEX fix;
                 * expand(B5) >> 3 == B5 losslessly, so the readback is
                 * exact, and quantize8(+DITHER4)+>>3 is the SAME dither
                 * chain the opaque path runs through fb_put (with
                 * --dither the engine dithers the fg LUT only, never the
                 * subtracted result — the old form did the latter).     */
                const uint8_t *bg = fb->rgb + pi * 3;
                if (getenv("FOGPOC_SUBDBG")) {
                    static int subcnt = 0;
                    if (subcnt < 12)
                        fprintf(stderr, "[sub] x=%d y=%d tr=%d tg=%d tb=%d bg=(%d,%d,%d) vr=%d\n",
                                x, y, tr, tg, tb, bg[0], bg[1], bg[2], vr), subcnt++;
                }
                if (quantize) {
                    int f5r = quantize8(((tr >> 3) * vr) >> 4, dither, x, y) >> 3;
                    int f5g = quantize8(((tg >> 3) * vg) >> 4, dither, x, y) >> 3;
                    int f5b = quantize8(((tb >> 3) * vb) >> 4, dither, x, y) >> 3;
                    int or5 = (bg[0] >> 3) - f5r; if (or5 < 0) or5 = 0;
                    int og5 = (bg[1] >> 3) - f5g; if (og5 < 0) og5 = 0;
                    int ob5 = (bg[2] >> 3) - f5b; if (ob5 < 0) ob5 = 0;
                    uint8_t *dp = fb->rgb + pi * 3;
                    dp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
                    dp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                    dp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
                } else {
                    /* modern (non-15-bit-framebuffer) mode: unchanged 8-bit
                     * one-step subtract — no GPU counterpart to be
                     * faithful to.                                             */
                    int r = (int)bg[0] - (((tr >> 3) * vr) >> 4);
                    int g = (int)bg[1] - (((tg >> 3) * vg) >> 4);
                    int b = (int)bg[2] - (((tb >> 3) * vb) >> 4);
                    fb_put(fb, x, y, r, g, b, quantize, dither);
                }
                continue;
            }
            /* v28.1 (audit C-M1, unified with the wallpaper engine):
             * VERBATIM swanstation modulate — gpu_sw_backend.cpp
             * ShadePixel:
             *   s_dither_lut[dy][dx][(texture_color.r * color_r) >> 4]
             * texture_color.r is the VRAM 5-bit texel T5; color_r the
             * 8-bit vertex color. The GLB textures are pure
             * expand(T5) = (v<<3)|(v>>2) (top 5 bits == T5), so
             * (tr >> 3) recovers T5 EXACTLY and
             * ((tr >> 3) * vr) >> 4 == (T5 * C8) >> 4 bit-for-bit.
             * The old v3 formula ((tr * vr) >> 7) used the expanded
             * 8-bit texel directly — a provable positive bias up to
             * +2/31 per channel on bright texels. The wallpaper engine
             * already used this exact formula (its v4 audit fix) — the
             * two engines are bit-identical here again.
             *
             * V45 (audit C2-1): the fog/veil COMPOSITE is the engine's
             * TWO-PRIM form, not a fused truncation. Gfx_MeshDraw emits
             * per fogged quad (fog branch, fogColor != 0) a PAIR of
             * prims — the textured GT4 (poly3) + the fog G4 (poly1)
             * (bodyprog_80056D8C.c:871-874: setSemiTrans(poly3,1);
             * addPrim(poly3); addPrim(poly1); the STP branch mirrors it
             * with the G4 semi-trans at :1159-1174) — and EACH prim is
             * separately quantized to 5-bit through the dither LUT in
             * swanstation ShadePixel:
             *   F5 = s_dither_lut[dy][dx][(T5*C8)>>4]   (textured, :136-138)
             *   V5 = s_dither_lut[dy][dx][color_r]      (the G4's u8
             *        veil color, the same LUT, :148-150)
             * then composited with the ABR-1 per-channel saturating add
             * (BackgroundPlusForeground, blargg carry = sat31(B'+F5),
             * :170-178; B' = the veil G4's own write below/above the
             * textured quad — same sum either order): the veiled texel
             * = min(31, F5 + V5). The old fused form ran ONE >>3 over
             * (F8 + V8 + D) — a systematic +1/31 brightening whenever
             * (F8&7)+(V8&7) >= 8 (28/64 = 43.75% of the residue pairs;
             * e.g. F8=100, V8=100: fused 25 vs engine 24; never
             * darker), and with --dither it counted the dither offset
             * ONCE where the engine applies it to EACH prim's LUT
             * (twice). quantize8(+DITHER4)+>>3 per prim IS that LUT
             * chain (the same chain the opaque path runs through
             * fb_put); the two-step pattern follows PR #107's
             * RP_ADD_TEX fix.                                        */
            if (quantize) {
                int f5r = quantize8(((tr >> 3) * vr) >> 4, dither, x, y) >> 3;
                int f5g = quantize8(((tg >> 3) * vg) >> 4, dither, x, y) >> 3;
                int f5b = quantize8(((tb >> 3) * vb) >> 4, dither, x, y) >> 3;
                int v5r = quantize8(orr, dither, x, y) >> 3;
                int v5g = quantize8(og, dither, x, y) >> 3;
                int v5b = quantize8(ob, dither, x, y) >> 3;
                int or5 = f5r + v5r; if (or5 > 31) or5 = 31;
                int og5 = f5g + v5g; if (og5 > 31) og5 = 31;
                int ob5 = f5b + v5b; if (ob5 > 31) ob5 = 31;
                uint8_t *dp = fb->rgb + pi * 3;
                dp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
                dp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                dp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
            } else {
                /* modern (non-15-bit-framebuffer) mode: unchanged fused
                 * 8-bit composite — no GPU counterpart to be faithful
                 * to.                                                     */
                int r = (((tr >> 3) * vr) >> 4) + orr;
                int g = (((tg >> 3) * vg) >> 4) + og;
                int b = (((tb >> 3) * vb) >> 4) + ob;
                fb_put(fb, x, y, r, g, b, quantize, dither);
            }
        }
    }
}


/* ==================================================================== */
/* W90b — CUTSCENEBORDER + SCREENFADE (the verbatim UI state machines)   */
/*                                                                      */
/* The verbatim port of the decomp's letterbox-border + screen-fade      */
/* pair that every DMS cutscene runs:                                   */
/*   src/bodyprog/screen/cutscene_border.c  (Screen_CutsceneCameraState-*/
/*     Update 0x800A46A0-class — the letterbox state machine)           */
/*   src/bodyprog/screen/fade.c             (Screen_FadeUpdate          */
/*     0x8003260C — the black/white fade state machine)                  */
/*   include/bodyprog/screen/cutscene_border.h + fade.h (the state      */
/*     enums, the SCREEN_FADE_STATUS packing and the trigger macros)    */
/*   include/bodyprog/screen/data.h:11-54 (the screen constants),       */
/*   include/psyq/libgpu.h:275-277 (_get_mode: dtd = bit 9)             */
/*                                                                      */
/* THE PRIMITIVES (the engine's own, cited field for field):             */
/*   - the border = TWO semi-transparent POLY_G4s (code 0x3A = G4+STP,  */
/*     cutscene_border.c:27-72 D_800A8EB0) under the DR_MODE            */
/*     D_800A8E98 {0xE1000240} = _get_mode(dfe=0, dtd=1, tpage=64):     */
/*     dither ON, tpage 64 = the semi-transparency bits 5-6 = 0b10 =    */
/*     ABR-2 SUBTRACTIVE (B-F) — the "black" bars SUBTRACT the vertex   */
/*     color, so shade 1.0 (color 255) = pitch black and the fade-in is  */
/*     a darkening gradient. The bars: top rows [-112,-96], bottom rows */
/*     [96, 112+224%2] of the 320x224 progressive framebuffer, full     */
/*     320 width, outer edge color0 = shade>>4, inner edge color1 =     */
/*     shade>>5 (forced 255 at full shade) — Screen_BlackBorderDraw.    */
/*   - the fade = ONE semi-transparent TILE (code 0x62 = TILE+STP,      */
/*     fade.c:25-28 D_800A8E74) at 2x screen size (-320,-240,640,480 —  */
/*     {-SCREEN_WIDTH, -FADE_TILE_HEIGHT, SCREEN_WIDTH*2,               */
/*     FADE_TILE_HEIGHT*2}, FADE_TILE_HEIGHT = SCREEN_HEIGHT = 240       */
/*     (fade.c:12-16); it covers any draw-env offset), color =          */
/*     Q12_TO_Q8(progress),                                             */
/*     under SetDrawMode(dr,0,1,32|64): WHITE fade = tpage 32 = ABR-1   */
/*     ADDITIVE (B+F), BLACK fade = tpage 64 = ABR-2 SUBTRACTIVE (B-F)  */
/*     — Screen_FadeDrawModeSet (fade.c:33-43).                         */
/*   - THE UI-OT DRAW ORDER (W117-corrected): the three prim families  */
/*     live on the UI ordering table g_OtTags0[buffer] (a SEPARATE OT   */
/*     from the 3D g_OrderingTable0): the border at bucket [4]          */
/*     (cutscene_border.c:174), the fade at bucket [5] (fade.c:148),    */
/*     the subtitle text at bucket [6] (DEFAULT_TEXT_LAYER_IDX — its    */
/*     own header: "Values < 6 would make text UNAFFECTED BY THE        */
/*     SCREEN FADE EFFECT", text_draw.h:34 — the engine's proof that    */
/*     the [6] text IS washed by the [5] fade). GsDrawOt walks          */
/*     DESCENDING (far first: background.c:68 puts the backdrop at      */
/*     [ORDERING_TABLE_SIZE-1]; the same law the 3D walk's postent_cmp  */
/*     bucket DESC implements) — so the engine draws TEXT[6] first,     */
/*     then the FADE[5] OVER it (the fade washes the subtitles), then   */
/*     the BORDER[4] LAST (the bars paint over the faded image — a      */
/*     white fade never re-brightens them). The old PoC order           */
/*     border->fade->text drew the fade over the bars and left the      */
/*     text crisp over the fade.                                        */
/*                                                                      */
/* THE TICK RATES (verbatim): the border advances on g_DeltaTime         */
/* (Q12_MULT_FLOAT_PRECISE(dt, 1.0) — full shade in 1.0 s), the fade on  */
/* g_DeltaTimeRaw with the timestep table: the authored g_ScreenFade-    */
/* Timestep if > 0, else Q12(3.0)/(Fs_QueueGetLength()+1) fading OUT /   */
/* Q12(3.0) fading IN (fade.c:74-81/:116-123) — 1/3 s at an empty file  */
/* queue. The PoC feeds the same Q12 tick dt to both (its fixed 30 Hz   */
/* lockstep makes g_DeltaTime == g_DeltaTimeRaw = 136; the verbatim      */
/* distinction is carried in the API names).                            */
/*                                                                      */
/* THE ENGINE SIDE EFFECTS (kept, documented): Screen_CutsceneCameraState-*/
/* Update ALSO calls vcSetEvCamRate(g_Screen_BlackBorderShade) (the      */
/* hero-bottom/far-watch camera gate, vc_util.c:75-78 — a no-op under    */
/* the DMS driver's VC_USER_CAM_F|VC_USER_WATCH_F, which bypass          */
/* vcMoveAndSetCamera's subj-chara path; the shade is carried in         */
/* sh1_cutscene_ev_cam_rate() for the audits) and, while the border is   */
/* drawn WITHOUT SysFlag_CutsceneActive, lerps the projection distance   */
/* SCREEN_GEOM_DIST -> 377 by the shade (cutscene_border.c:179-182 — the  */
/* plain-ScreenBorders variant's cinematic zoom; the CutsceneBorders    */
/* variant that sets the flag — Event_ScreenFadeCmd fadeType 3,          */
/* events_util.c:249-254 — keeps the cutscene's own projection). The    */
/* --cutscene boot uses the CutsceneBorders variant, exactly like the   */
/* map drivers' case-0 step.                                            */
/* ==================================================================== */

/* screen/data.h:11-54 (NTSC) — verbatim */
#define CUT_SCREEN_WIDTH   320
#define CUT_SCREEN_HEIGHT  240
#define CUT_FB_H_PROGRESSIVE 224
#define CUT_FB_EDGE_TOP    (-(CUT_FB_H_PROGRESSIVE / 2))        /* -112 */
#define CUT_FB_EDGE_BOTTOM ((CUT_FB_H_PROGRESSIVE + 1) / 2)    /*  112 */
#define CUT_GEOM_DIST      224    /* SCREEN_GEOM_DIST = gsScreenHeight (NTSC progressive) */
/* cutscene_border.c:21-24 — the letterbox geometry */
#define CUT_BORDER_TOP_OUTER_Y    CUT_FB_EDGE_TOP                /*  -112 */
#define CUT_BORDER_TOP_INNER_Y    (-96)
#define CUT_BORDER_BOTTOM_OUTER_Y CUT_FB_EDGE_BOTTOM             /*   112 */
#define CUT_BORDER_BOTTOM_INNER_Y (96 + (CUT_FB_H_PROGRESSIVE % 2)) /* 96 */

/** e_CutsceneBorderState (cutscene_border.h:5-17) — verbatim. */
enum {
    CutsceneBorderState_Reset        = 0,
    CutsceneBorderState_None         = 1,
    CutsceneBorderState_Active       = 1 << 4,
    CutsceneBorderState_FadeInStart  = CutsceneBorderState_Active + 2,  /* 18 */
    CutsceneBorderState_FadingIn     = CutsceneBorderState_Active + 3,  /* 19 */
    CutsceneBorderState_ForceShow    = CutsceneBorderState_Active + 4,  /* 20 */
    CutsceneBorderState_Shown        = CutsceneBorderState_Active + 5,  /* 21 */
    CutsceneBorderState_FadeOutStart = CutsceneBorderState_Active + 6,  /* 22 */
    CutsceneBorderState_FadingOut    = CutsceneBorderState_Active + 7   /* 23 */
};

/** e_ScreenFadeState (fade.h:5-15) — verbatim. */
enum {
    ScreenFadeState_Reset           = 0,
    ScreenFadeState_None            = 1,
    ScreenFadeState_FadeOutStart    = 2,
    ScreenFadeState_FadeOutSteps    = 3,
    ScreenFadeState_ResetTimestep   = 4,
    ScreenFadeState_FadeOutComplete = 5,
    ScreenFadeState_FadeInStart     = 6,
    ScreenFadeState_FadeInSteps     = 7
};

/* the packed fade status (fade.h:23-42) — verbatim */
#define CUT_SCREEN_FADE_STATUS(state, isWhite) \
    ((state) | ((isWhite) ? (1 << 3) : 0))
#define CUT_IS_SCREEN_FADE_WHITE(fadeStatus) \
    ((fadeStatus) & (1 << 3))

/* the PoC's SysWork stand-ins (only the two fields the machines touch) */
#define q19_12_like int32_t   /* the decomp's q19_12 = s32 in Q19.12 */
static int     g_SysWork_cutsceneBorderState = CutsceneBorderState_Reset;
static int     g_SysWork_sysFlags_CutsceneActive = 0;   /* SysFlag_CutsceneActive */
static int32_t g_Screen_BlackBorderShade = 0;           /* q19_12 */
static int32_t g_Screen_FadeStatus = CUT_SCREEN_FADE_STATUS(ScreenFadeState_Reset, 0);
static int32_t g_ScreenFadeTimestep = 0;                /* q19_12, 0 = the table */
static int32_t g_Screen_FadeProgress = 0;               /* q19_12 */
static int32_t g_Screen_PrevFadeProgressState = 0;      /* q19_12 */
static int32_t g_Cut_EvCamRate = 0;   /* vcSetEvCamRate(shade) — the audit carrier */

/* the draw stash: what the state machines drew THIS tick (the PoC renders
 * the UI layer per OUTPUT frame; the engine's AddPrim queue is replaced by
 * this stash + sh1_cutscene_ui_draw, same layering)                        */
static struct {
    int     borderActive;   /* the border switch reached an AddPrim state  */
    int32_t color0, color1; /* the G4 vertex colors (Screen_BlackBorderDraw) */
    int     fadeActive;     /* the fade switch reached an AddPrim state     */
    int32_t fadeColor8;     /* the TILE color (Q12_TO_Q8(progress))         */
    int     fadeWhite;      /* IS_SCREEN_FADE_WHITE — additive vs subtract  */
} g_CutUiDraw = { 0, 0, 0, 0, 0, 0 };

/* the plain-ScreenBorders projection zoom (cutscene_border.c:179-182):
 * SCREEN_GEOM_DIST + Q12_MULT(377 - SCREEN_GEOM_DIST, shade) while a
 * border is drawn WITHOUT SysFlag_CutsceneActive; 0 = not applied (the
 * CutsceneBorders variant keeps the cutscene's own projection).        */
static int32_t g_Cut_ProjDistNoFlag = 0;

/* the Q12 clamps (fixed_point.h:303-320) — verbatim */
#define CUT_Q12_CLAMPED_ONE (4096 - 1)   /* Q12_CLAMPED(1.0f) */
#define CUT_Q8_CLAMPED_ONE (256 - 1)     /* Q8_CLAMPED(1.0f)  */

/* ---- the trigger macros (cutscene_border.h:20-33, fade.h:48-77) — verbatim */
#define CutsceneBorder_Reset() \
    (g_SysWork_cutsceneBorderState = CutsceneBorderState_Reset)
#define CutsceneBorder_ForceShow() \
    (g_SysWork_cutsceneBorderState = CutsceneBorderState_ForceShow)
#define CutsceneBorder_FadeInStart() \
    (g_SysWork_cutsceneBorderState = CutsceneBorderState_FadeInStart)
#define CutsceneBorder_FadeOutStart() \
    (g_SysWork_cutsceneBorderState = CutsceneBorderState_FadeOutStart)
#define Screen_FadeReset() \
    (g_Screen_FadeStatus = CUT_SCREEN_FADE_STATUS(ScreenFadeState_Reset, 0))
#define Screen_FadeTimestepReset() \
    (g_Screen_FadeStatus = CUT_SCREEN_FADE_STATUS(ScreenFadeState_ResetTimestep, 0))
#define Screen_IsFadeFinished() \
    ((g_Screen_FadeStatus & 0x7) == ScreenFadeState_FadeOutComplete)
#define Screen_IsFadeNone() \
    (g_Screen_FadeStatus == CUT_SCREEN_FADE_STATUS(ScreenFadeState_None, 0))
/** fade.h:48-55's live-state predicates exposed for the walk's Wait/Auto
 *  completion poll — Event_ScreenFadeCmd's Wait branch (events_util.c:
 *  276-291) polls exactly these macros against g_Screen_FadeStatus. */
int sh1_screen_is_fade_finished(void) { return Screen_IsFadeFinished(); }
int sh1_screen_is_fade_none(void)     { return Screen_IsFadeNone(); }
/** Screen_FadeStart(reset, fadeIn, isWhite) (fade.h:66-69) — verbatim. */
static void Screen_FadeStart(int reset, int fadeIn, int isWhite) {
    g_Screen_FadeStatus =
        (((reset == 1 /*true*/) ? ScreenFadeState_FadeOutStart : ScreenFadeState_FadeOutSteps) +
         ((fadeIn == 1 /*true*/) ? (1 << 2) : 0)) |
        ((isWhite == 1 /*true*/) ? (1 << 3) : 0);
}

/** The border shade the tick draws with (Screen_BlackBorderDraw's inputs,
 *  cutscene_border.c:85-110 — VERBATIM: color0 = shade>>4, color1 = shade>>5,
 *  forced 255 at the exact full shade). */
static void Screen_BlackBorderDraw_stash(q19_12_like color)
{
    q19_12_like color0, color1;
    color0 = color >> 4;
    color1 = color >> 5;
    if (color == CUT_Q12_CLAMPED_ONE) color1 = CUT_Q8_CLAMPED_ONE;
    g_CutUiDraw.color0 = color0;
    g_CutUiDraw.color1 = color1;
    g_CutUiDraw.borderActive = 1;
}

/** Screen_CutsceneCameraStateUpdate (cutscene_border.c:80-183) — VERBATIM
 *  state machine (the AddPrim queue replaced by the draw stash; the
 *  BgmStatusFlag_Pause gate and the g_ActiveBufferIdx double-buffer pair
 *  have no PoC analog — single-buffered, never paused mid-cutscene).
 *  dtQ12 = g_DeltaTime. Returns the shade actually carried this tick. */
int32_t sh1_cutscene_border_tick(int32_t dtQ12)
{
    g_CutUiDraw.borderActive = 0;
    g_Cut_EvCamRate = g_Screen_BlackBorderShade;   /* vcSetEvCamRate(shade) */

    switch (g_SysWork_cutsceneBorderState)
    {
        case CutsceneBorderState_FadeInStart:
            g_SysWork_cutsceneBorderState++;
            /* fall through */

        case CutsceneBorderState_FadingIn:
            g_Screen_BlackBorderShade += (int32_t)(((int64_t)dtQ12 * 4096LL) >> 12);
            if (g_Screen_BlackBorderShade >= CUT_Q12_CLAMPED_ONE)
            {
                g_Screen_BlackBorderShade = CUT_Q12_CLAMPED_ONE;
                g_SysWork_cutsceneBorderState++;
            }

            Screen_BlackBorderDraw_stash(g_Screen_BlackBorderShade);
            break;

        case CutsceneBorderState_ForceShow:
        case CutsceneBorderState_FadeOutStart:
            g_Screen_BlackBorderShade = CUT_Q12_CLAMPED_ONE;
            g_SysWork_cutsceneBorderState++;
            /* fall through */

        case CutsceneBorderState_Shown:
            Screen_BlackBorderDraw_stash(g_Screen_BlackBorderShade);
            break;

        case CutsceneBorderState_FadingOut:
            g_Screen_BlackBorderShade -= (int32_t)(((int64_t)dtQ12 * 4096LL) >> 12);
            if (g_Screen_BlackBorderShade <= 0)
            {
                g_Screen_BlackBorderShade = 0;
                CutsceneBorder_Reset();
                return g_Screen_BlackBorderShade;
            }

            Screen_BlackBorderDraw_stash(g_Screen_BlackBorderShade);
            break;

        case CutsceneBorderState_Reset:
            g_Screen_BlackBorderShade            = 0;
            g_SysWork_cutsceneBorderState = CutsceneBorderState_None;
            g_SysWork_sysFlags_CutsceneActive = 0;
            return g_Screen_BlackBorderShade;

        case CutsceneBorderState_None:
            return g_Screen_BlackBorderShade;
    }

    /* the engine's plain-ScreenBorders projection zoom (cutscene_border.c:
     * 179-182): while a border is drawn WITHOUT the cutscene flag, the
     * projection distance lerps SCREEN_GEOM_DIST -> 377 by the shade.
     * W133: APPLIED — vcChangeProjectionValue (vc_main.c:222-225) writes
     * vcWork.geom_screen_dist (the PoC's sh1_vcam_change_projection_value);
     * the SAME tick's vcMoveAndSetCamera -> vcExecCamera (vc_util.c:149)
     * -> vc_pre_set_data_in_vc_work (vc_main.c:823-824) recomputes the
     * half-angles and the LIM_UP far-watch adjust reads it
     * (game_sys_states.c:142 -> :151, one tick). W134-A6/D2: the --cutscene
     * boot arms the PER-CUTSCENE letterbox class (sh1_cutscene_presentation_
     * boot -> the sweep table) — the class's flag column gates this branch
     * exactly like the driver's own flag write does in the engine; the
     * W134-A6/D1 consumer (sh1_vcam_cutscene_projection_fov) renders with
     * whatever this tick leaves in the carrier. */
    if (!g_SysWork_sysFlags_CutsceneActive) {
        g_Cut_ProjDistNoFlag = CUT_GEOM_DIST +
            (int32_t)(((int64_t)(377 - CUT_GEOM_DIST) * (int64_t)g_Screen_BlackBorderShade) >> 12);
        sh1_vcam_change_projection_value(g_Cut_ProjDistNoFlag);
    } else {
        g_Cut_ProjDistNoFlag = 0;   /* not applied */
    }
    return g_Screen_BlackBorderShade;
}

/** Screen_FadeUpdate (fade.c:50-151) — VERBATIM state machine (queueLength =
 *  Fs_QueueGetLength(); dtRawQ12 = g_DeltaTimeRaw). The TILE color + the
 *  draw mode are stashed for the draw pass. */
void sh1_screen_fade_tick(int32_t dtRawQ12, int queueLength)
{
    q19_12_like timestep;
    g_CutUiDraw.fadeActive = 0;
    g_Screen_PrevFadeProgressState = g_Screen_FadeProgress;

    switch (g_Screen_FadeStatus)
    {
        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeOutStart, 0):
        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeOutStart, 1):
            g_Screen_FadeProgress = 0;
            g_Screen_FadeStatus++;
            /* fall through */

        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeOutSteps, 0):
        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeOutSteps, 1):
            if (g_ScreenFadeTimestep > 0) timestep = g_ScreenFadeTimestep;
            else                          timestep = (3 * 4096) / (queueLength + 1);

            g_Screen_FadeProgress += (int32_t)(((int64_t)timestep * dtRawQ12) >> 12);
            if (g_Screen_FadeProgress >= CUT_Q12_CLAMPED_ONE)
            {
                g_Screen_FadeProgress = CUT_Q12_CLAMPED_ONE;
                g_Screen_FadeStatus++;
            }

            g_CutUiDraw.fadeColor8 = g_Screen_FadeProgress >> 4;
            g_CutUiDraw.fadeWhite  = CUT_IS_SCREEN_FADE_WHITE(g_Screen_FadeStatus);
            g_CutUiDraw.fadeActive = 1;
            break;

        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_ResetTimestep, 0):
        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_ResetTimestep, 1):
            g_ScreenFadeTimestep = 0;
            /* fall through */

        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeInStart, 0):
        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeInStart, 1):
            g_Screen_FadeProgress = CUT_Q12_CLAMPED_ONE;
            g_Screen_FadeStatus++;
            /* fall through */

        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeOutComplete, 0):
        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeOutComplete, 1):
            g_CutUiDraw.fadeColor8 = g_Screen_FadeProgress >> 4;
            g_CutUiDraw.fadeWhite  = CUT_IS_SCREEN_FADE_WHITE(g_Screen_FadeStatus);
            g_CutUiDraw.fadeActive = 1;
            break;

        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeInSteps, 0):
        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_FadeInSteps, 1):
            if (g_ScreenFadeTimestep > 0) timestep = g_ScreenFadeTimestep;
            else                          timestep = 3 * 4096;

            g_Screen_FadeProgress -= (int32_t)(((int64_t)timestep * dtRawQ12) >> 12);
            if (g_Screen_FadeProgress <= 0)
            {
                g_Screen_FadeProgress = 0;
                Screen_FadeReset();
                return;
            }

            g_CutUiDraw.fadeColor8 = g_Screen_FadeProgress >> 4;
            g_CutUiDraw.fadeWhite  = CUT_IS_SCREEN_FADE_WHITE(g_Screen_FadeStatus);
            g_CutUiDraw.fadeActive = 1;
            break;

        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_Reset, 0):
            g_ScreenFadeTimestep  = 0;
            g_Screen_FadeProgress = 0;
            g_Screen_FadeStatus   = CUT_SCREEN_FADE_STATUS(ScreenFadeState_None, 0);
            return;

        case CUT_SCREEN_FADE_STATUS(ScreenFadeState_None, 0):
            return;
    }
}

/** The full UI reset (a cutscene boot or a mode leave): border -> None,
 *  fade -> None — both machines' Reset flows. */
void sh1_cutscene_ui_reset(void)
{
    g_SysWork_cutsceneBorderState = CutsceneBorderState_Reset;
    g_Screen_BlackBorderShade = 0;
    g_Screen_FadeStatus = CUT_SCREEN_FADE_STATUS(ScreenFadeState_Reset, 0);
    g_ScreenFadeTimestep = 0;
    g_Screen_FadeProgress = 0;
    g_Screen_PrevFadeProgressState = 0;
    g_Cut_EvCamRate = 0;
    memset(&g_CutUiDraw, 0, sizeof(g_CutUiDraw));
}

/* ---- the audit reads (the dump + the focused test) -------------------- */
int    sh1_cutscene_border_state(void)   { return g_SysWork_cutsceneBorderState; }
int32_t sh1_cutscene_border_shade(void)  { return g_Screen_BlackBorderShade; }
int32_t sh1_cutscene_fade_status(void)   { return g_Screen_FadeStatus; }
int32_t sh1_cutscene_fade_progress(void) { return g_Screen_FadeProgress; }
int32_t sh1_cutscene_fade_timestep(void) { return g_ScreenFadeTimestep; }
int32_t sh1_cutscene_ev_cam_rate(void)   { return g_Cut_EvCamRate; }
int     sh1_cutscene_sysflag_active(void){ return g_SysWork_sysFlags_CutsceneActive; }
int32_t sh1_cutscene_border_color0(void){ return g_CutUiDraw.borderActive ? g_CutUiDraw.color0 : -1; }
int32_t sh1_cutscene_border_color1(void){ return g_CutUiDraw.borderActive ? g_CutUiDraw.color1 : -1; }
int32_t sh1_cutscene_fade_color8(void)   { return g_CutUiDraw.fadeActive ? g_CutUiDraw.fadeColor8 : -1; }
int32_t sh1_cutscene_proj_dist_no_flag(void) { return g_Cut_ProjDistNoFlag; }

/** Screen_FadeStart(reset, fadeIn, isWhite) (fade.h:66-69) — the verbatim
 *  macro exposed for the engine's direct-call sites (warm_boot.c:141,
 *  game_sys_states.c:80: Screen_FadeStart(true, true, false)). */
void sh1_screen_fade_start(int reset, int fadeIn, int isWhite)
{
    Screen_FadeStart(reset, fadeIn, isWhite);
}

/** Screen_FadeTimestepReset() (fade.h:75-77) — the driver-boot form the
 *  map0_s00 opening's Initialize step calls (map0_s00_2.c:112): clears
 *  the fade's authored timestep and parks the fade at FULL (the screen
 *  black), ready for the step-2 black fade-in. */
void sh1_screen_fade_timestep_reset(void)
{
    Screen_FadeTimestepReset();
}

/** GameState_InGame_Update case 0 (game_sys_states.c:79-81) — VERBATIM:
 *  the state-entry reveal the engine runs every time gameplay resumes
 *  after an event/cutscene (the driver's default clause StateSetNext(
 *  SysState_Gameplay) lands here): Screen_FadeStart(true, true, false)
 *  + g_ScreenFadeTimestep = Q12(3.0f) — the 1/3 s default-speed reveal
 *  out of whatever black the cutscene's fades left standing. The walk's
 *  W148 fade fires make mid-cutscene black-outs real; without this site
 *  the port stayed black after every cutscene that ended on one. */
void sh1_gamestate_ingame_reveal(void)
{
    Screen_FadeStart(1 /*true*/, 1 /*true*/, 0 /*false*/);
    g_ScreenFadeTimestep = 3 * 4096;
}

/** The Event_ScreenFadeCmd triggers the map drivers actually call
 *  (events_util.c:215-298). The type-3 form (fadeType 3 + fadeOut=true)
 *  = CutsceneBorder_FadeInStart + SysFlag_CutsceneActive is kept
 *  faithful-but-dead: post-W134 the --cutscene FADEIN-class boots arm
 *  directly in sh1_cutscene_presentation_boot (the same end state,
 *  events_util.c:249-253); no caller passes fadeType 3 / fadeOut=true
 *  anymore. The end uses the drivers' default-step pattern
 *  (Event_ScreenFadeCmd(Start, false, ScreenBorders) -> the engine's
 *  CutsceneBorder_FadeOutStart, events_util.c:269 — e.g. map3_s06_2.c:
 *  375; the drivers never call CutsceneBorder_FadeOutStart directly,
 *  and map3_s02_2.c:365 is CutsceneBorder_Reset). */
void sh1_cutscene_event_fade_cmd(int cmdStart, int fadeOut, int fadeType,
                                 int32_t fadeTimestep)
{
    if (!cmdStart) return;
    /* A2-F4: the engine writes the timestep for every type but
     * ScreenBorders(2) (events_util.c:232-235 `if (fadeType !=
     * ScreenFadeType_ScreenBorders)`) — the old `&& fadeType != 3`
     * skipped CutsceneBorders too; harmless for the opening (its
     * commands use 0 and 2) but a latent divergence for fadeType-3
     * drivers. */
    if (fadeType != 2 /*ScreenBorders*/)
        g_ScreenFadeTimestep = fadeTimestep;
    if (fadeOut) {
        if (fadeType == 0)      Screen_FadeStart(0, 0, 0);
        else if (fadeType == 1) Screen_FadeStart(0, 0, 1);
        else {
            CutsceneBorder_FadeInStart();
            if (fadeType == 3) g_SysWork_sysFlags_CutsceneActive = 1;
        }
    } else {
        if (fadeType == 0)      Screen_FadeStart(0, 1, 0);
        else if (fadeType == 1) Screen_FadeStart(0, 1, 1);
        else                    CutsceneBorder_FadeOutStart();
    }
}
/* ---- W134-A6/D2: the per-cutscene letterbox class ----------------------
 * The engine arms the entry presentation per DRIVER (A5_camera.md 3.2):
 * the map0_s00 case-0 form (ForceShow + the flag, map0_s00_2.c:111-114),
 * the type-2/3 entry fade (CutsceneBorder_FadeInStart; events_util.c:
 * 249-269 arms the border for both, sets the flag ONLY for type 3), and
 * the no-border entries (NURSE2: no CutsceneBorder arm, no flag -- its
 * entry is the black reveal Event_ScreenFadeCmd(Start, false, 0, Q12(0.0)),
 * map7_s01_2.c:427). The VERIFIED per-driver sweep (tools/gen_cutscene_
 * border_tab.py -- the A5 open-Q1 walk, the flag matched in BOTH idioms:
 * symbolic `|= SysFlag_CutsceneActive` and the raw bit `|= 1 << 3`, the
 * same flag, game.h:78): 43/44 letterboxed DMS entries SET the flag
 * (HIDDEN1's own raw-bit write sits next to its ForceShow,
 * map7_s02_2.c:1837) -- for this corpus the DMS projectionDistance
 * stands at every letterboxed entry exactly like the engine. The
 * no-flag zoom law (cutscene_border.c:179-182) stays WIRED through the
 * flag column + the W134-A6/D1 consumer: the engine's no-flag border
 * sites (the 31 ScreenBorders census) are room-entry fades + non-DMS
 * scripted cutscenes, which this DMS corpus never boots.               */
#include "sh1_log.h" /* W155: the canonical log law */
#include "sh1_cutscene_border_tab.h"

/** Resolve one .DMS path's letterbox class row (NULL = not in the corpus:
 *  the map0_s00 form stands -- the PoC's pre-W134 default, so a corrupt or
 *  custom file keeps the old boot). The match is the file's base name
 *  (OPEN.DMS / open.dms -> OPEN), case-insensitive. */
const Sh1CutsceneBorderRow *sh1_cutscene_border_row(const char *dmsPath)
{
    if (!dmsPath || !dmsPath[0]) return NULL;
    char base[64];
    size_t n = 0;
    const char *slash = strrchr(dmsPath, '/');
    const char *dot   = strrchr(dmsPath, '.');
    const char *bn   = slash ? slash + 1 : dmsPath;
#ifdef _WIN32
    { const char *bs = strrchr(dmsPath, '\\'); if (bs && (!slash || bs > slash)) bn = bs + 1; }
#endif
    while (bn[n] && bn + n != dot && n < sizeof(base) - 1) {
        char c = bn[n];
        base[n] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
        n++;
    }
    base[n] = 0;
    for (int i = 0; k_cutsceneBorderTab[i].dms; i++)
        if (!strcmp(base, k_cutsceneBorderTab[i].dms))
            return &k_cutsceneBorderTab[i];
    return NULL;
}

/** The presentation boot the three arm/restart/reset sites run (W134-A6/D2):
 *  arm the driver's own letterbox class + the black-fade chain the class
 *  calls for. The flag write mirrors the driver's own `g_SysWork.sysFlags
 *  |= SysFlag_CutsceneActive` (map0_s00_2.c:114 / the type-3 fade's
 *  events_util.c:253; HIDDEN1's raw-bit `|= 1 << 3` form, map7_s02_2.c:
 *  1837, is the SAME flag -- game.h:78); while the border draws WITHOUT
 *  it the border tick runs the 224->377 zoom (cutscene_border.c:179-182)
 *  and the W134-A6/D1 consumer renders the live projection -- a no-flag
 *  row (or a mid-cutscene flag clear) lands in the zoom blend exactly
 *  where the engine's does; the verified 44-DMS sweep found every
 *  letterboxed entry flag-set, so for this corpus the DMS projection
 *  stands, exactly like the engine (A5 open Q1's own answer).
 *  The black-fade boot chain (Screen_FadeTimestepReset + the one park
 *  tick + the Q12(3.0) black reveal -- the map0_s00 case-0 family form,
 *  kept verbatim from the pre-W134 boot) rides the ForceShow-family and
 *  the no-border rows; the FADEIN rows skip it -- the engine's type-2/3
 *  entry fade starts NO screen fade (events_util.c:232-255 touches the
 *  fade machine only for types 0/1), the border ramp IS the entry.     */
void sh1_cutscene_presentation_boot(const char *dmsPath)
{
    const Sh1CutsceneBorderRow *r = sh1_cutscene_border_row(dmsPath);
    int arm  = r ? r->arm : CUTBORDER_FORCESHOW;
    int flag = r ? (int)r->flag : 1;
    /* the loud class line (the repo's data-failures-are-loud discipline):
     * which of the engine's entry forms THIS cutscene boots with + the
     * decomp cite the sweep pinned it to (unknown file -> the map0_s00
     * default, the pre-W134 behavior). For arm NONE the flag is MOOT --
     * the border never draws, the zoom gate is unreachable. */
    LOG_INFO("[cutscene] letterbox: %s%s (%s)\n",
           arm == CUTBORDER_NONE ? "NONE (no bars)" :
           arm == CUTBORDER_FADEIN ? "FadeIn (the type-2/3 entry ramp)" :
           "ForceShow (the snap)",
           arm == CUTBORDER_NONE ? " -- the border never draws, no zoom" :
           (flag ? " + the flag (the zoom law suppressed -- the DMS projection stands)"
                 : " NO flag (the 224->377 zoom law runs)"),
           r ? r->cite : "the pre-W134 default (not in the sweep's 44-DMS corpus)");
    switch (arm) {
        case CUTBORDER_FORCESHOW: CutsceneBorder_ForceShow(); break;
        case CUTBORDER_FADEIN:    CutsceneBorder_FadeInStart(); break;
        default: break;                    /* NONE: no bars at the entry */
    }
    g_SysWork_sysFlags_CutsceneActive = flag;
    if (arm != CUTBORDER_FADEIN) {
        /* the black-fade boot chain (map0_s00_2.c:112/:116-131's form)   */
        sh1_screen_fade_timestep_reset();
        sh1_screen_fade_tick(0, 0);
        sh1_cutscene_event_fade_cmd(1, 0, 0 /*Black*/, 3 * 4096 /*Q12(3.0)*/);
    }
}

/* ---- the UI-OT draw (bucket 4 border, then bucket 5 fade) -------------- */

/* the ABR-2 subtractive blend of one border bar row: PSX blends in 5-bit
 * (dst5 - f5, clamped >= 0), the dither LUT applies to the PRIMITIVE
 * color like the raster's own semi-trans veil (the V5 quantize sites
 * sh1_raster.c:1224-1226/:1305-1307/:1436-1438)                           */
static void cut_border_row(Frame *fb, int y, int y0, int y1,
                           int c0, int c1, int dither)
{
    /* the G4 gradient across the bar: t = 0 at the color0 edge, 1 at the
     * color1 edge (the PSX gouraud interpolation is linear in 8-bit vertex
     * color space; both bars interpolate outer(color0) -> inner(color1)) */
    int span = y1 - y0;
    /* W96: the bottom-bar call passes the edges DESCENDING (y0 = the
     * color0 edge at the screen bottom 224, y1 = the color1 edge at
     * 208) — the t formula is direction-correct for a NEGATIVE span
     * (t = 0 at y0, 256 at y1); the old `span < 1 -> 1` guard broke
     * it: span -16 became 1, t went negative for every row, clamped
     * to 0, and the WHOLE bottom bar rendered at the outer color0 —
     * no gradient, and (the user-visible bug) the bottom bar read
     * pitch-black from the first shade step while the top bar faded
     * in properly. Only the degenerate span == 0 needs the guard. */
    if (span == 0) span = 1;
    int t = ((y - y0) * 256) / span;
    if (t < 0) t = 0;
    if (t > 256) t = 256;
    /* V54: the +0.5 round-half-up bias — the GPU evaluates a gouraud
     * color as floor(plane + 0.5) (the +2048 Q12 accumulator init,
     * gpu_sw_backend.cpp:495-497, read out >>24 at :389-391); every
     * other gouraud path in this project carries the bias
     * (fx_blit_gouraud_tri sh1_lens_flare.c:518's +-0.5 (fn :440),
     * fx_blit_wsheet_q4 :476-484,
     * raster_tri :881's +2048 color-accumulator init, UV pair :840-841).
     * The old plain truncation here read floor
     * (plane), one 8-bit level low on every row whose interpolation
     * fraction >= 0.5 (e.g. 16->8's first row: GPU 16, this 15)
     * before the quantize8/ABR-2 subtract. */
    int c = (c0 * (256 - t) + c1 * t + 128) / 256;
    for (int x = 0; x < fb->w; x++) {
        uint8_t *p = fb->rgb + ((size_t)y * fb->w + x) * 3;
        int f5r = quantize8(c, dither, x, y) >> 3;
        int r5 = (p[0] >> 3) - f5r; if (r5 < 0) r5 = 0;
        int g5 = (p[1] >> 3) - f5r; if (g5 < 0) g5 = 0;
        int b5 = (p[2] >> 3) - f5r; if (b5 < 0) b5 = 0;
        p[0] = (uint8_t)((r5 << 3) | (r5 >> 2));
        p[1] = (uint8_t)((g5 << 3) | (g5 >> 2));
        p[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
    }
}

/** Draw the stashed border + fade onto the frame — the engine's UI-OT
 *  walk order: the border G4s (bucket 4) UNDER the fade TILE (bucket 5),
 *  both after the 3D OT (the render_frame tail) and under the HUD text
 *  (live_draw_overlay = the bucket-6 analog). The geometry is the
 *  verbatim draw-env lattice (-160..160 x -112..112, center origin):
 *  the PoC's native 320x224 framebuffer maps 1:1; other sizes scale
 *  proportionally (the resampler's own discipline).
 *  V46-B7-1: `dither` gates the BORDER bars only — it is the renderer's
 *  DTE-bit stand-in (the --no-dither opt-out; the engine's DR_MODE ships
 *  dtd=1 and a gouraud POLY_G4 dithers iff DTE is on — swanstation
 *  gpu_sw_backend.cpp:31 dithering_enable = IsDitheringEnabled() &&
 *  draw_mode.dither_enable; gpu_types.h:92-93 Polygon+shading -> true).
 *  The fade TILE below NEVER dithers: PS1 RECTANGLES are always
 *  dither-disabled (gpu_types.h:98-100 Rectangle -> false; the SW backend
 *  hardcodes the ShadePixel dithering template param off for rectangles,
 *  gpu_sw_backend.cpp:246) — with dithering off the LUT entry is [2][3]
 *  and DITHER_MATRIX[2][3] = 0, so the hardware fade F5 is the CLEAN
 *  color>>3 (no 4x4 pattern) before the ABR-1/ABR-2 blend. The dtd=1 in
 *  both DR_MODEs (0xE1000240) is only the global gate; the
 *  per-primitive-type veto wins for the TILE. */
void sh1_cutscene_ui_draw(Frame *fb, int dither)
{
    if (!fb || !fb->rgb || fb->w < 1 || fb->h < 1) return;
    /* ---- bucket [6]: the subtitle text — drawn FIRST (far->near);
     * the [5] fade washes it (text_draw.h:34's own semantics); the
     * glyph pass writes the FONT16 atlas. -------------------------- */
    sh1_mapmsg_draw_fb(fb->w, fb->h, fb->rgb);
    /* ---- bucket [5]: the full-screen fade TILE ---------------------- */
    if (g_CutUiDraw.fadeActive) {
        /* the TILE: full-screen, color = progress Q8. WHITE = ABR-1
         * additive (B+F clamp 31), BLACK = ABR-2 subtractive (B-F clamp
         * 0) — Screen_FadeDrawModeSet's tpage 32/64. The 2x TILE rect
         * (fade.c:25-28) only exists to cover any draw offset; the PoC
         * draws the screen rect.
         * B7-1: the TILE is a RECTANGLE — never dithered on hardware
         * (dither arg 0 == the LUT's clean [2][3] entry), whatever the
         * DR_MODE's dtd bit and the renderer flag say. */
        for (int y = 0; y < fb->h; y++) for (int x = 0; x < fb->w; x++) {
            uint8_t *p = fb->rgb + ((size_t)y * fb->w + x) * 3;
            int f5 = quantize8((int)g_CutUiDraw.fadeColor8, 0, x, y) >> 3;
            if (g_CutUiDraw.fadeWhite) {
                int r5 = (p[0] >> 3) + f5; if (r5 > 31) r5 = 31;
                int g5 = (p[1] >> 3) + f5; if (g5 > 31) g5 = 31;
                int b5 = (p[2] >> 3) + f5; if (b5 > 31) b5 = 31;
                p[0] = (uint8_t)((r5 << 3) | (r5 >> 2));
                p[1] = (uint8_t)((g5 << 3) | (g5 >> 2));
                p[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
            } else {
                int r5 = (p[0] >> 3) - f5; if (r5 < 0) r5 = 0;
                int g5 = (p[1] >> 3) - f5; if (g5 < 0) g5 = 0;
                int b5 = (p[2] >> 3) - f5; if (b5 < 0) b5 = 0;
                p[0] = (uint8_t)((r5 << 3) | (r5 >> 2));
                p[1] = (uint8_t)((g5 << 3) | (g5 >> 2));
                p[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
            }
        }
    }
    /* ---- bucket [4]: the border bars (drawn LAST — they paint OVER
     * the faded image; a white fade never re-brightens them) --------- */
    if (g_CutUiDraw.borderActive) {
        /* draw-env y -> fb row: row = y + 112, scaled to the fb height */
        int top0 = 0, top1 = 0, bot0 = 0, bot1 = 0;
        if (fb->w == CUT_SCREEN_WIDTH && fb->h == CUT_FB_H_PROGRESSIVE) {
            top0 = CUT_BORDER_TOP_OUTER_Y + CUT_FB_H_PROGRESSIVE / 2;    /* 0  */
            top1 = CUT_BORDER_TOP_INNER_Y + CUT_FB_H_PROGRESSIVE / 2;    /* 16 */
            bot0 = CUT_BORDER_BOTTOM_INNER_Y + CUT_FB_H_PROGRESSIVE / 2; /* 208 */
            bot1 = CUT_BORDER_BOTTOM_OUTER_Y + CUT_FB_H_PROGRESSIVE / 2; /* 224 */
        } else {
            /* proportional map (non-native fbs: the resampler pipeline) —
             * the verbatim bar heights 16/224 of the framebuffer, edges
             * flush with the fb rows                                       */
            double s = (double)fb->h / (double)CUT_FB_H_PROGRESSIVE;
            top0 = 0;
            top1 = (int)((CUT_BORDER_TOP_INNER_Y - CUT_FB_EDGE_TOP) * s + 0.5);
            bot0 = (int)((CUT_BORDER_BOTTOM_INNER_Y - CUT_FB_EDGE_TOP) * s + 0.5);
            bot1 = fb->h;
        }
        if (top1 < 1) top1 = 1;
        if (bot1 > fb->h) bot1 = fb->h;
        if (bot0 > fb->h - 1) bot0 = fb->h - 1;
        for (int y = top0; y < top1 && y < fb->h; y++)
            cut_border_row(fb, y, top0, top1, (int)g_CutUiDraw.color0,
                           (int)g_CutUiDraw.color1, dither);
        for (int y = bot0; y < bot1 && y < fb->h; y++)
            cut_border_row(fb, y, bot1, bot0, (int)g_CutUiDraw.color0,
                           (int)g_CutUiDraw.color1, dither);
    }
}
