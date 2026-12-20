/* ==================================================================== */
/* W128-D (D3-F1 + D3-F2) — the near-plane stretch + flat per-quad OTZ  */
/* clipping-law harness.                                                */
/*                                                                      */
/* Renders a quad with ONE vertex nearer than the near plane (at/behind */
/* the camera — the class the GTE saturates instead of clipping)       */
/* through the PoC's own raster path (src/sh1_raster.c raster_tri,     */
/* #included directly — the gte_rtps_ref_harness.c pattern) and        */
/* asserts:                                                             */
/*                                                                      */
/*  TEST A (D3-F1) — the NEAR-PLANE STRETCH, not the drop: a behind-    */
/*    camera corner carries the C twin's own w77 saturated emission     */
/*    (fog_poc.c sh1_render.c:1075-1112: the PushSXY window pin in the */
/*    view-space x/y-sign direction + the PushSZ SZ3 = 0) — the quad   */
/*    is drawn STRETCHED toward the pinned edge. A z-buffered viewer    */
/*    (WebGL's 0.05 m near plane — the D3 audit's F1) instead TEARS    */
/*    there. Asserted on pixels only reachable through the stretch.    */
/*                                                                      */
/*  TEST B (D3-F1) — the FRONT-near corner: a vertex at 0.02 m (inside */
/*    the 0.05 m near band) whose raw projection is far past the       */
/*    screen edge: the C's gte_snap_screen window law (sh1_render.c:   */
/*    94-115, the PushSXY saturation gte.cpp:353-380) PINS it to the   */
/*    screen edge — saturated, never dropped (the ps1 path's own       */
/*    `z <= 0.05' discard is --modern only, sh1_water.c:4557).         */
/*                                                                      */
/*  TEST C (D3-F2) — the FLAT PER-QUAD OTZ SLAB: with the quad's flat   */
/*    OTZ (the clamped MAX-vertex SZ, Gfx_MeshDraw                     */
/*    bodyprog_80056D8C.c:706-738: MAX(field_18C[idx0..3]) with the     */
/*    `<= 32 -> 32' clamp; addPrim at :856/:859 `tag[(OTZ >> otShift)  */
/*    >> 2]`) passed as raster_tri's zSlab, EVERY covered pixel's       */
/*    fb->z reads exactly that one value — the engine's ONE depth per  */
/*    quad. The legacy per-pixel reference (zSlab < 0) is shown to     */
/*    vary within the same quad — the discriminator.                   */
/*                                                                      */
/* Build:  cc -O2 -std=c99 -Wall -Wextra -o /tmp/w128d tools/tests/w128_d3_clipharness.c -lm */
/* Run:    /tmp/w128d                                                   */
/* Exit:   0 = all laws hold; non-zero + a FAIL line = a divergence.   */
/* ==================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

/* clampi lives in sh1_platform.c (static, first in the unity TU); the
 * harness provides the same definition ahead of the raster include.  */
static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* RawTexInfo is defined in sh1_scene.c:17-26 ahead of sh1_raster.c in
 * the unity TU (fog_poc.c include order); the harness carries the same
 * typedef so the raster TU compiles standalone (rt is never used —
 * every call passes NULL = the RGBA8 blob path).                      */
typedef struct {
    uint8_t  *sheet;
    int       sheetW, sheetH;
    int       bpp;
    uint16_t *clut;
    int       clutN;
    int       stp;
    uint8_t   andX, orX;
    uint8_t   andY, orY;
} RawTexInfo;

/* the raster TU's cutscene-UI hook (sh1_raster.c:1860) calls
 * sh1_mapmsg_draw_fb, which the unity build defines LATER in the
 * include order (sh1_mapmsg.c, after sh1_raster.c in fog_poc.c);
 * the harness declares the seam BEFORE the include so the standalone
 * compile sees the prototype (not an implicit declaration).          */
void sh1_mapmsg_draw_fb(int w, int h, unsigned char *rgb);

/* twin seam: the engine TU lives at src/Lively/Lively.Player.Sh1/ in
 * this repo (PoC layout: src/) — same byte-copied W128-D raster  */
#include "../../src/Lively/Lively.Player.Sh1/sh1_raster.c"

/* the harness never reaches the cutscene-UI path (no SH1X mapmsg state
 * is armed); a stub satisfies the link for the seam above.            */
void sh1_mapmsg_draw_fb(int w, int h, unsigned char *rgb) {
    (void)w; (void)h; (void)rgb;
}

/* the w77 saturated-emission law (fog_poc.c sh1_render.c:88-93 + the
 * cw <= 1e-6 branch :1075-1112): the absolute engine-pixel PushSXY
 * saturation window around the screen center (160,112) — x [-864,1183],
 * y [-912,1135] — and the center fallbacks for a view-space-0 axis.   */
#define SAT_X_MIN   (-864.0f)
#define SAT_X_MAX   (1183.0f)
#define SAT_Y_MIN   (-912.0f)
#define SAT_Y_MAX   (1135.0f)
#define SCREEN_CX   (160.0f)
#define SCREEN_CY   (112.0f)

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); g_fail = 1; } \
    else          { printf("ok  : %s\n", msg); } \
} while (0)

/* build one transformed vertex exactly as the C's transform_item2
 * emits it: screen px on the ENGINE 320x224 lattice (enginePixScale
 * 1.0), depth = the PushSZ-saturated SZ3/256 (0 for behind corners).  */
static RVert mkvert(float sx, float sy, float z) {
    RVert v;
    memset(&v, 0, sizeof(v));
    v.sx = sx; v.sy = sy; v.z = z;
    v.u = 0.25f; v.v = 0.25f;
    v.vcol[0] = v.vcol[1] = v.vcol[2] = 240;
    v.ocol[0] = v.ocol[1] = v.ocol[2] = 0;
    return v;
}

/* the GTE MAX-vertex OTZ law (bodyprog_80056D8C.c:706-738): OTZ =
 * MAX of the corner SZs (Q8, truncating), `<= 32 -> 32' — the one
 * integer the OT bucket (OTZ >> 3) and the flat slab both come from. */
static int quad_otz_q8(const RVert *q) {
    int mz = 0;
    for (int i = 0; i < 4; i++) {
        int q8 = (int)floorf(q[i].z * 256.0f);
        if (q8 > mz) mz = q8;
    }
    if (mz < 32) mz = 32;          /* engine: OTZ <= 32 -> 32 */
    return mz;
}

/* a 2x2 opaque white RGBA8 texture (every texel a=255: no 0x0000
 * holes — coverage is pure geometry)                                  */
static uint8_t g_tex[2 * 2 * 4];

static void fb_clear(Frame *fb) {
    for (size_t i = 0; i < (size_t)fb->w * fb->h; i++) {
        fb->rgb[i * 3 + 0] = 9; fb->rgb[i * 3 + 1] = 9; fb->rgb[i * 3 + 2] = 9;
        fb->z[i] = 1e30f;
    }
}

static int painted(const Frame *fb, int x, int y) {
    if (x < 0 || x >= fb->w || y < 0 || y >= fb->h) return 0;
    return fb->z[(size_t)y * fb->w + x] != 1e30f ? 1 : 0;
}

/* count covered pixels with fb->z values distinct from `notZ'         */
static long count_z(const Frame *fb, float notZ) {
    long c = 0;
    for (size_t i = 0; i < (size_t)fb->w * fb->h; i++)
        if (fb->z[i] != notZ) c++;
    return c;
}

static int distinct_z(const Frame *fb) {
    /* how many DIFFERENT fb->z values the covered pixels carry        */
    float seen[64]; int nseen = 0;
    for (size_t i = 0; i < (size_t)fb->w * fb->h && nseen < 64; i++) {
        if (fb->z[i] == 1e30f) continue;
        int known = 0;
        for (int j = 0; j < nseen; j++) if (seen[j] == fb->z[i]) known = 1;
        if (!known) seen[nseen++] = fb->z[i];
    }
    return nseen;
}

static RenderOpts g_opts = { 1, 1, 0 };   /* ps1 + dither, affine UV */

int main(void) {
    for (int i = 0; i < 2 * 2 * 4; i++) g_tex[i] = 255;

    Frame fb;
    frame_alloc(&fb, 320, 224);
    printf("== W128-D D3-F1/F2 clipping-law harness "
           "(raster_tri, src/sh1_raster.c) ==\n");

    /* ---------------- TEST A (D3-F1): the behind-corner stretch ---- */
    {
        fb_clear(&fb);
        /* the quad: three FRONT corners on the right of the screen,
         * ONE behind-camera corner. The behind corner's emission is
         * the C twin's w77 law (sh1_render.c:1075-1112): view-space
         * vx > 0, vy == 0 -> pinned to the PushSXY X_MAX window edge
         * (1183) at the screen-center y (112), SZ3 = 0 (PushSZ,
         * gte.cpp:382-399). The quad's corners are chosen INSIDE the
         * GPU's own 1024x512 primitive limits (gpu_sw_backend.cpp:
         * 452-455 — the authentic drop law for oversized prims), so
         * the raster draws the stretched polygon, exactly what the
         * console shows for this class.                                 */
        RVert A = mkvert(200.0f,  80.0f, 2.0f);
        RVert B = mkvert(300.0f,  80.0f, 3.0f);
        RVert C = mkvert(300.0f, 200.0f, 4.0f);
        RVert D = mkvert(SAT_X_MAX, SCREEN_CY, 0.0f);   /* the w77 pin */
        /* the quad's flat OTZ slab (Gfx_MeshDraw's MAX law)          */
        RVert q[4] = { A, B, C, D };
        int mz = quad_otz_q8(q);
        float slab = (float)mz * (1.0f / 256.0f);

        /* the v11 emission contract: tris (v0,v2,v1) + (v2,v3,v1) —
         * the same pair render_frame's kind-0 walk submits            */
        raster_tri(&fb, &A, &C, &B, g_tex, 2, 2, NULL, RP_OPAQUE,
                   &g_opts, 1, 1, 1.0f, 1.0f, slab);
        raster_tri(&fb, &C, &D, &B, g_tex, 2, 2, NULL, RP_OPAQUE,
                   &g_opts, 1, 1, 1.0f, 1.0f, slab);

        CHECK(painted(&fb, 250, 140), "A1 front region covered (the quad draws)");
        CHECK(painted(&fb, 310, 140), "A2 the BEHIND corner stretches: the pixel "
              "beyond the front corners' span paints (saturated, not dropped)");
        CHECK(count_z(&fb, 1e30f) > 50, "A3 total coverage is substantial");
        CHECK(!painted(&fb, 5, 5), "A4 nothing outside the quad paints");

        /* ---------------- TEST C (D3-F2): the flat per-quad slab --- */
        /* every covered pixel reads the quad's ONE OTZ (4 m here: the
         * max corner Q8 1024, the `<=32' clamp inactive) — the depth
         * the engine's OT bucket itself is computed from             */
        long ncov = count_z(&fb, 1e30f);
        long nslab = 0;
        for (size_t i = 0; i < (size_t)fb.w * fb.h; i++)
            if (fb.z[i] == slab) nslab++;
        CHECK(nslab == ncov, "C1 every covered pixel's fb->z is the FLAT "
              "per-quad OTZ slab (one depth for the whole quad)");
        CHECK(slab == 4.0f, "C2 the slab is Gfx_MeshDraw's clamped MAX "
              "vertex OTZ (1024 Q8 -> 4 m)");

        /* the legacy discriminator: the same quad WITHOUT a slab
         * (zSlab < 0) writes a per-pixel gradient — the old law      */
        fb_clear(&fb);
        raster_tri(&fb, &A, &C, &B, g_tex, 2, 2, NULL, RP_OPAQUE,
                   &g_opts, 1, 1, 1.0f, 1.0f, -1.0f);
        raster_tri(&fb, &C, &D, &B, g_tex, 2, 2, NULL, RP_OPAQUE,
                   &g_opts, 1, 1, 1.0f, 1.0f, -1.0f);
        CHECK(distinct_z(&fb) > 1, "C3 legacy zSlab<0 interpolates per-pixel "
              "(the discriminator the flat slab replaces)");
    }

    /* ---------------- TEST B (D3-F1): the FRONT-near corner --------- */
    {
        fb_clear(&fb);
        /* a vertex 0.02 m IN FRONT of the camera (inside the 0.05 m
         * near band a z-buffered viewer clips at): its raw projection
         * lies far past the screen edge and the C's own window law
         * (gte_snap_screen, sh1_render.c:94-115 — the PushSXY
         * saturation gte.cpp:353-380) PINS it to the screen edge.
         * The ps1 raster path never drops it (the `z <= 0.05' discard
         * is --modern only, sh1_water.c:4557).                         */
        RVert A = mkvert(180.0f,  90.0f, 1.5f);
        RVert B = mkvert(280.0f,  90.0f, 2.5f);
        RVert C = mkvert(280.0f, 190.0f, 3.5f);
        /* the near corner: raw projection (5000, 112) -> pinned       */
        RVert D = mkvert(SAT_X_MAX, SCREEN_CY, 0.02f);
        RVert q[4] = { A, B, C, D };
        int mz = quad_otz_q8(q);
        float slab = (float)mz * (1.0f / 256.0f);

        raster_tri(&fb, &A, &C, &B, g_tex, 2, 2, NULL, RP_OPAQUE,
                   &g_opts, 1, 1, 1.0f, 1.0f, slab);
        raster_tri(&fb, &C, &D, &B, g_tex, 2, 2, NULL, RP_OPAQUE,
                   &g_opts, 1, 1, 1.0f, 1.0f, slab);

        CHECK(painted(&fb, 230, 140), "B1 front region covered");
        CHECK(painted(&fb, 305, 130), "B2 the NEARER-THAN-NEAR-PLANE corner is "
              "saturated at the window edge, not dropped (the ps1 path draws it)");
        long ncov = count_z(&fb, 1e30f);
        long nslab = 0;
        for (size_t i = 0; i < (size_t)fb.w * fb.h; i++)
            if (fb.z[i] == slab) nslab++;
        CHECK(nslab == ncov, "B3 the near quad's whole coverage rides the flat "
              "per-quad OTZ slab");
    }

    free(fb.rgb); free(fb.z);
    if (g_fail) {
        printf("== W128-D harness: FAIL — a clipping divergence\n");
        return 1;
    }
    printf("== W128-D harness: PASS — the near-plane vertex saturates "
           "(stretches) and the whole quad rides its flat per-quad OTZ\n");
    return 0;
}
