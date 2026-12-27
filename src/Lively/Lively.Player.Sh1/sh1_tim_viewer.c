/* ==================================================================== */
/* OPTIONAL TIM PAGE VIEWER (--tim-file PATH [--tim N,PAL])                */
/* PSX TIM decoder (4bpp/8bpp + CLUT) — lets the user inspect the original */
/* BG_ETC/FLAME/WATER.TIM pages; NOT required by the scene (GLTF only).   */
/* ==================================================================== */
#include "sh1_log.h" /* W155: the canonical log law */
typedef struct {
    int w, h;                 /* pixel dimensions */
    uint16_t clut[16][256];   /* [palette][entry] (4bpp uses 16) */
    int clutCount;
    uint8_t *indices;         /* w*h 4bpp-expanded indices */
} TimImage;

static int tim_load(TimImage *t, const char *path) {
    memset(t, 0, sizeof(*t));
    long len = 0;
    uint8_t *d = read_whole_file(path, &len);
    if (!d || len < 8) { free(d); return 0; }
    uint32_t magic, flag;
    memcpy(&magic, d, 4); memcpy(&flag, d + 4, 4);
    if (magic != 0x10) { free(d); return 0; }
    /* W187-D F2: the TIM type word's PMODE field is BITS 0-2 (0 = 4bpp
     * CLUT, 1 = 8bpp CLUT, 2 = 16bpp, 3 = 24bpp, 4 = mixed — the CLUT
     * bit is bit 3; the container's own spec, the same law this repo's
     * gpu_clut fetchers carry). The old `flag & 3` masked only bits 0-1:
     * a PMODE=4 ("mixed") TIM silently decoded as 4bpp and PMODE=5 as
     * 8bpp — the only two modes the viewer supports are 0 and 1, and
     * every other PMODE must be REJECTED LOUDLY (the file's own
     * hardening law, E-5). The shipped tree's 74 input TIMs are all
     * flag 0x08 (PMODE 0 + CLUT) — machine-verified; the fix changes
     * behavior only for the malformed 4/5/6/7 class. */
    int pmode = (int)(flag & 7);
    int bpp = pmode == 0 ? 4 : pmode == 1 ? 8 : 0;
    int hasClut = (flag & 8) != 0;
    if (!bpp) {
        LOG_ERR("tim %s: unsupported TIM PMODE %d (the type word 0x%08X "
                "— the viewer loads 4bpp/8bpp CLUT pages only)\n",
                path, pmode, flag);
        free(d);
        return 0;
    }
    size_t p = 8;
    if (hasClut) {
        /* v41 audit (E-5): every block is validated against the file length
         * BEFORE its header/data is read — previously `len < 8` was the ONLY
         * check: a crafted ~40-byte --tim-file with blen=0/cw=65535 made the
         * CLUT loop read ~2 MB past the buffer (verified SIGSEGV exit 139);
         * pw=ph=65535 malloc'd ~8.6 GB, NULL'd and crashed on the first
         * index write; a merely truncated TIM OOB-read its way to a garbage
         * PNG. Malformed files are rejected loudly (the camdat loader's
         * "camdat %s: ..." stderr convention); the caller prints "cannot
         * load TIM %s" and exits 1. Valid TIMs — blen == 12+2*cw*ch, pixel
         * block 12+2*pw*ph bytes fully present — load byte-identically. */
        if ((size_t)len < p + 12) {
            LOG_ERR("tim %s: truncated CLUT block header\n", path);
            free(d); return 0;
        }
        uint32_t blen; memcpy(&blen, d + p, 4);
        uint16_t cx, cy, cw, ch;
        memcpy(&cx, d + p + 4, 2); memcpy(&cy, d + p + 6, 2);
        memcpy(&cw, d + p + 8, 2); memcpy(&ch, d + p + 10, 2);
        if ((uint64_t)blen < 12ull + 2ull * cw * ch) {
            LOG_ERR("tim %s: CLUT block (%u bytes) shorter than its %ux%u palette table\n",
                    path, blen, cw, ch);
            free(d); return 0;
        }
        if ((uint64_t)p + blen > (uint64_t)len) {
            LOG_ERR("tim %s: CLUT block (%u bytes) exceeds file length (%ld)\n",
                    path, blen, len);
            free(d); return 0;
        }
        t->clutCount = ch;
        if (ch > 16) {
            /* W187-D F3: the capacity is the 4bpp convention's 16 rows —
             * a legal longer CLUT (input/chara/PRS.TIM carries 16x48)
             * now reports its TRUE row count loudly instead of silently
             * restating 16 in the caller's message; the rows past 16
             * stay unreachable (the owner's capacity call). */
            LOG_WARN("tim %s: %d CLUT rows — the viewer loads the first "
                     "16 (the 4bpp page convention; rows 16.. are "
                     "unreachable)\n", path, ch);
            ch = t->clutCount = 16;
        }
        for (int r = 0; r < ch; r++)
            for (int c = 0; c < cw && c < 256; c++)
                memcpy(&t->clut[r][c], d + p + 12 + (size_t)(r * cw + c) * 2, 2);
        p += blen;
    }
    if ((size_t)len < p + 12) {
        LOG_ERR("tim %s: truncated pixel block header\n", path);
        free(d); return 0;
    }
    uint32_t plen; memcpy(&plen, d + p, 4);
    uint16_t px, py, pw, ph;
    memcpy(&px, d + p + 4, 2); memcpy(&py, d + p + 6, 2);
    memcpy(&pw, d + p + 8, 2); memcpy(&ph, d + p + 10, 2);
    t->w = pw * (bpp == 4 ? 4 : 2);
    t->h = ph;
    /* v41 gate reimplement (E-5 residual, GATE-B probe evil_ph0big): a
     * crafted ph=0/pw=65535+CLUT TIM passed every branch check
     * (2*pw*ph=0<=len, w*h=0<=64M, malloc(0) non-NULL) and reached the
     * decode with a ZERO-byte allocation — blit_tim then read up to
     * 262,139 bytes past it (ASan-proven heap-buffer-overflow). A pixel
     * block with no pixels is malformed: reject loudly. */
    if (!t->w || !t->h) {
        LOG_ERR("tim %s: zero pixel dimensions\n", path);
        free(d); return 0;
    }
    /* the decode loop below reads exactly 12 + 2*pw*ph bytes (one u16 per
     * halfword column x row) — plen stays advisory-only; what must fit is
     * the data actually read */
    if ((uint64_t)p + 12 + 2ull * pw * ph > (uint64_t)len) {
        LOG_ERR("tim %s: pixel block (%ux%u) exceeds file length (%ld)\n",
                path, pw, ph, len);
        free(d); return 0;
    }
    if ((size_t)t->w * (size_t)t->h > 64u * 1024u * 1024u) {
        LOG_ERR("tim %s: unreasonable pixel dimensions %dx%d\n",
                path, t->w, t->h);
        free(d); return 0;
    }
    t->indices = (uint8_t *)malloc((size_t)t->w * t->h);
    if (!t->indices && t->w && t->h) {
        LOG_ERR("tim %s: out of memory for %dx%d indices\n",
                path, t->w, t->h);
        free(d); return 0;
    }
    for (int y = 0; y < t->h; y++) {
        for (int x = 0; x < t->w; x++) {
            size_t bit = (size_t)y * pw * 2 + (size_t)(x / (bpp == 4 ? 4 : 2)) * 2;
            uint16_t hw;
            memcpy(&hw, d + p + 12 + bit, 2);
            /* V43 E-17-2: PS1 8bpp = 2 texels per halfword, 8 bits each
             * (low byte = even x) — ipd2gltf.py's TimFile decoder
             * (the class at :5342, the 8bpp fetch docstring :5345-5352,
             * the 8bpp CLUT row law :5400-5408) and tools/tests/
             * clut_8bpp_decode_test.py (hw_fetch_8bpp, the independent
             * swanstation-fetch oracle) document the same packing;
             * extract_snow_tim.py documents only the 4bpp nibble law
             * (:19-20). The old
             * nibble form read BOTH texels as nibbles of the LOW byte:
             * every 8bpp index truncated to 4 bits and the high byte was
             * never sampled. 4bpp is unchanged (4 texels/halfword, 4
             * bits each).                                                    */
            int shift = (bpp == 4) ? (x & 3) * 4 : (x & 1) * 8;
            t->indices[(size_t)y * t->w + x] =
                (uint8_t)((hw >> shift) & (bpp == 4 ? 0xF : 0xFF));
        }
    }
    (void)plen; (void)px; (void)py;
    free(d);
    return 1;
}
static void tim_free(TimImage *t) { free(t->indices); memset(t, 0, sizeof(*t)); }

/* blit a TIM page (STP-aware) into the framebuffer */
static void blit_tim(Frame *fb, const TimImage *t, int palette) {
    if (!t->w) return;
    if (palette < 0 || palette >= (t->clutCount ? t->clutCount : 1))
        palette = 0;
    /* V43 E-17-3: STRICT CENTER-CROP (Aspect Fill) — the project's
     * presentation contract (Wallpaper bench/and_blit_extracted.h:20-27,
     * 49-107, enforced by bench/blit_crop_test.c property 2: "a CIRCLE
     * in the source framebuffer must remain a circle"). ONE uniform
     * factor s = max(fb->w/t->w, fb->h/t->h); the TIM meets or exceeds
     * the fb in BOTH dimensions and the excess is cropped symmetrically.
     * ZERO non-uniform scaling — the uniform 16.16 DDA step (SOURCE
     * texels per DESTINATION pixel = 1/s) comes from the LIMITING axis,
     * verbatim-logic from and_blit (the v10.1 desktop proof catches any
     * inversion). The old per-axis sx/sy scales were an aspect-fill
     * STRETCH of the whole TIM (a 320x224 page on a 16:9 fb stretched
     * ~24% horizontally; a 128x256 page at 320x224 2.5x/0.875x). The
     * default 320x224 fb with a 320x224 page stays 1:1 (bit-identical:
     * inc16 = 65536, cx16 = cy16 = 0, sx == x, sy == y).               */
    long long inc16, availX16, availY16;
    if ((long long)fb->w * t->h >= (long long)fb->h * t->w) {
        /* width-limited (s = fb->w/t->w): the width fills exactly
         * (window_w = fb->w * t->w/fb->w = t->w), source ROWS are
         * cropped — and_blit's `ww*fh >= wh*fw` branch with
         * src=TIM (t->w x t->h), dest=fb (fb->w x fb->h).           */
        inc16 = ((long long)t->w << 16) / fb->w;   /* 1/s = t->w/fb->w */
        availX16 = 0;                              /* width fills exactly */
        availY16 = ((long long)t->h << 16)
                 - ((long long)fb->h * t->w << 16) / fb->w;   /* cropped rows */
    } else {
        /* height-limited (s = fb->h/t->h): the height fills exactly,
         * source COLUMNS are cropped.                                 */
        inc16 = ((long long)t->h << 16) / fb->h;   /* 1/s = t->h/fb->h */
        availY16 = 0;                              /* height fills exactly */
        availX16 = ((long long)t->w << 16)
                 - ((long long)fb->w * t->h << 16) / fb->h;   /* cropped cols */
    }
    if (inc16 < 1) inc16 = 1;
    if (availX16 < 0) availX16 = 0;   /* truncation guards (sane dims) */
    if (availY16 < 0) availY16 = 0;
    /* symmetric crop-window origin (and_blit's g_and_crop_x/y = 0 default:
     * the offset is inert on the axis that fills exactly)               */
    long long cx16 = (availX16 > 0) ? (availX16 >> 1) : 0;
    long long cy16 = (availY16 > 0) ? (availY16 >> 1) : 0;
    /* full-bleed presentation: every fb pixel is written (cover in both
     * orientations) — the DDA keeps 16.16 sub-texel precision on the
     * window origin; the tail clamp mirrors and_blit (at most 1 texel). */
    long long ypos = cy16;
    for (int y = 0; y < fb->h; y++) {
        int sy = (int)(ypos >> 16);
        if (sy >= t->h) sy = t->h - 1;   /* DDA tail clamp (at most 1 texel) */
        long long xpos = cx16;
        for (int x = 0; x < fb->w; x++) {
            int sx = (int)(xpos >> 16);
            if (sx >= t->w) sx = t->w - 1;
            xpos += inc16;
            uint16_t e = t->clutCount ? t->clut[palette][t->indices[(size_t)sy * t->w + sx]] : 0x8000;
            int r5 = e & 31, g5 = (e >> 5) & 31, b5 = (e >> 10) & 31;
            int stp = (e >> 15) & 1;
            int chk = (((x / 8) + (y / 8)) & 1) ? 42 : 84;
            int isBlack = (r5 | g5 | b5) == 0;
            int rr = (r5 << 3) | (r5 >> 2), gg = (g5 << 3) | (g5 >> 2), bb = (b5 << 3) | (b5 >> 2);
            if (isBlack && !stp) { rr = gg = bb = chk; }   /* hole: checker */
            fb_put(fb, x, y, rr, gg, bb, 0, 0);
        }
        ypos += inc16;
    }
}

