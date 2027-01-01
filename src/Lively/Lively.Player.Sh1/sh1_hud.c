#include "sh1_log.h" /* W155: the canonical log law */
/* ==================================================================== */
/* v9: WORLD-MODE SELECTION — HUD + on-screen browser                    */
/*                                                                      */
/* UI chrome ONLY. Every mode change routes through the UNTOUCHED v8     */
/* verbatim port sh_env_set_pair() == WorldEnv_PresetsSet(idx0, idx1)    */
/* (world/effects.c:301; the body is WorldEnv_TransitionStart +           */
/* WorldEnv_Update :303-304 — the pre-rename tree called 0x8003ED74      */
/* Gfx_MapInitMapEffectsUpdate, never "Gfx_MapEnvSet", and the old       */
/* world_effects.c:277 cite now lands inside Game_TurnFlashlightOff).    */
/* No engine math, blend, fog, snow, rain, lightning, camera or GTE code  */
/* is modified. The overlay is drawn into the framebuffer AFTER          */
/* render_frame() in the interactive window loops ONLY — the            */
/* deterministic --shot/--benchmark paths never call it, so every        */
/* pinned golden render stays byte-identical (the RUN_*.sh --test       */
/* selftest shots + the tools/tests gates re-run).                      */
/* ==================================================================== */

/* short preset names (fact-derived; --listmodes carries its OWN copy    */
/* of this table — the modeNames[21] block in sh1_main.c; keep the two   */
/* in sync by hand, this copy serves the on-screen menu only).           */
/* Each name states only what map_info.c/world/effects.c provably do.    */
static const char *SH_MODE_NAMES[21] = {
    "fog-off ambient room",            /* wLI 1.15, no fog, 100m        */
    "THR day street",                  /* fog 13.5m {108,100,116}       */
    "interior day, ENUM-2 dir. light", /* fog 14m                       */
    "night street + FLASHLIGHT",       /* spot 1.3, fog off             */
    "nightmare flashlight",            /* spot 0.7, fog off             */
    "interior flashlight, DYNAMIC fog",/* field_E=3 + overlap           */
    "night street",                    /* fog 14m black, wLI 0.44       */
    "night THICK",                     /* fog 9.29987m black            */
    "LIGHTNING flash env",             /* maxB 0x50, fog 40m            */
    "nowheres rust",                   /* map7_s03, tint 1.0/0.7/0.6    */
    "lighter-equipped env",            /* UseLighter, maxB 0x92         */
    "red darkness",                    /* tint 1.3/0.4/0.2              */
    "interior flashlight",             /* wLI 0.1                       */
    "dusk street",                     /* fog 13.5m {92,84,100}         */
    "rust/brown flashlight",           /* maxB 0x38, tint 1.1/0.6/0.65  */
    "dark red flashlight",             /* maxB 0xC4                     */
    "dim flashlight",                  /* spot 1.4, tint 0.85/0.6/0.6   */
    "THICK fog room",                  /* fog 6.5m {108,100,100}        */
    "bright spotlight",                /* spot 2.5                      */
    "blue night",                      /* fog 15m, tint 0.5/0.88/1.25   */
    "map4_s03 flashlight"             /* spot 0.8 (map_info.c:373; the
                                     * only call site: map4_s03.c:1830)*/
};

/* The engine's authentic env PAIRS — every one is a real call site in
 * the decompilation (world/effects.c D_800A9F80..A4 map-default table +
 * every WorldEnv_PresetsSet / WorldEnv_TransitionStart(PrimitiveType_
 * S32, ...) across the src/maps sources — world/effects.c:301/:335).
 * kind: 0 = map-default pair, 1 = direct event WorldEnv_PresetsSet,
 * 2 = cutscene smooth-transition TARGET (the IN-MAP event drivers'
 * WorldEnv_TransitionStart with PrimitiveType_S32 — the engine ramps
 * into it via func_8003F6F0, world/effects.c:444/:615; NOT a load-screen
 * path: the one load-screen entry, WorldEnv_LoadScreenPresetsSet
 * (effects.c:329-333, caller load_screen.c:82), is an instant
 * PrimitiveType_None swap).
 * W126-A: the cite line numbers below drifted with the decomp tree
 * (the pre-rename Gfx_* names included); every row re-verified
 * line-by-line against the current master this session.  {6,20}'s
 * map4_s03.c:1830 was already exact.                                  */
typedef struct { int p0, p1; const char *name; const char *cite; int kind; } ShPairInfo;
static const ShPairInfo SH_PAIR_LIST[] = {
    { 1,  1, "day street",              "D_800A9F80 WorldEnv default",   0 },
    { 2,  2, "interior day (enum-2)",   "D_800A9F84; map3_s01.c:428",    0 },
    { 6,  3, "night street",            "D_800A9F88; map0_s01_events.c:979",   0 },
    { 7,  4, "nightmare street",        "D_800A9F8C; map0_s02_events.c:118",   0 },
    { 6, 10, "night + lighter",         "D_800A9F90",                    0 },
    { 6,  5, "night + dynamic fog",     "D_800A9F94 (field_E=3)",        0 },
    { 9,  9, "nowheres rust",           "D_800A9F98; map7_s03_3.c:7481", 0 },
    { 6,  6, "pure night",              "D_800A9F9C; map2_s00.c:1429",   0 },
    { 3,  3, "flashlight pair",         "D_800A9FA0",                    0 },
    { 5,  5, "dynamic-fog pair",        "D_800A9FA4",                    0 },
    { 18, 18, "bright spotlight pair",  "map7_s03_3.c:5274",              1 },
    { 4,  4, "nightmare flashlight",    "map6_s02_2.c:1087 map3_s01.c:439",1 },
    { 16, 16, "dim flashlight pair",     "map3_s02_2.c:330 map6_s01_2.c:268",1 },
    { 13, 13, "dusk street",            "map0_s02_events.c:183 map2_s00.c:2346", 1 },
    { 6, 12, "night + interior fl",     "map4_s05.c:526",                1 },
    { 15, 15, "dark red flashlight",    "map4_s04_2.c:335",              1 },
    { 19,  4, "blue night + nightmare fl","map1_s06.c:92",                 1 },
    { 6, 20, "night + map4_s03 fl",  "map4_s03.c:1830",               1 },
    { 14, 14, "rust/brown flashlight",  "map4_s01_2.c:1185",             1 },
    { 11, 11, "red darkness",           "map4_s01_2.c:854 (blend)",      2 },
    { 17, 17, "THICK fog room",         "map7_s03_3.c:7452 (blend)",     2 },
    { 10, 10, "lighter-equipped",       "map0_s00_2.c:934 (blend)",     2 },
    { 7,  9,  "thick -> rust mix",      "map3_s05.c:443 (blend)",        2 },
    { 7,  7, "night THICK pair",        "map3_s02_2.c:372 (blend)",      2 },
};
#define SH_PAIR_COUNT ((int)(sizeof(SH_PAIR_LIST) / sizeof(SH_PAIR_LIST[0])))

/* ---- W95-P4b: the CUTSCENES browser section's authored-room marking -----
 * The .DMS camera tracks are ABSOLUTE (the camera override flies the
 * authored path whatever room is booted — a mismatched room is allowed),
 * but each rip file was authored FOR a known cell. The rows carry that
 * provenance so the browser tells the user where the track belongs; the
 * derivation follows the W93-D render proof (the DMS x/z extent -> the
 * 40 m cell -> the room whose name ends in the cell's s8 hex). */
typedef struct { const char *dms; const char *room; const char *cite; } ShCutRoomInfo;
static const ShCutRoomInfo SH_CUTSCENE_ROOMS[] = {
    /* OPEN.DMS = MapEvent_CutsceneOpening (map0_s00_2.c:72, MAP_EVENTS[0]
     * Tick — the game-boot event); map0_s00's overlay binds MAP_INFOS
     * [MapType_THR]; the camera x in [-8.47,-5.25], z in [149.6,157.4] m
     * (the 74-row dump tools/tests/dms_open_dump.csv) -> extent midpoint
     * (-6.86,153.49) -> cell (-1,3) -> THRFF03 (world/map.c:426
     * ConvertHexToS8). */
    { "OPEN.DMS", "THRFF03", "map0_s00_2.c:72 -> THR cell (-1,3)" },
};

/* the row count of the browser's fixed part: the PRESETS header + 21
 * presets + the PAIRS header + SH_PAIR_COUNT pairs. The CUTSCENES
 * section (when the search paths carry any .DMS) appends one more header
 * + one row per file — live_menu_rows() computes the live total. */
#define SH_MENU_BASE_ROWS (21 + SH_PAIR_COUNT + 2)

/* the browser's TOTAL row count: the fixed part + the CUTSCENES section
 * (skipped entirely when no .DMS was found — the browser stays the v9
 * form for a DMS-less checkout). Used by the draw here AND the K_UP/
 * K_DOWN/K_ENTER/K_D0..9 clamps in sh1_main.c's live_action. */
static int live_menu_rows(const LiveApp *A) {
    return SH_MENU_BASE_ROWS +
           (A->cutDmsCount > 0 ? 1 + A->cutDmsCount : 0);
}

/* the authored-room record for a .DMS name (case-insensitive; NULL when
 * the rip's authoring cell is not on record) */
static const ShCutRoomInfo *sh_cutscene_room_of(const char *dmsName) {
    if (!dmsName) return NULL;
    for (size_t i = 0; i < sizeof(SH_CUTSCENE_ROOMS) /
                        sizeof(SH_CUTSCENE_ROOMS[0]); i++) {
        const char *a = SH_CUTSCENE_ROOMS[i].dms, *b = dmsName;
        for (;;) {
            if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
                break;
            if (!*a) return &SH_CUTSCENE_ROOMS[i];
            a++; b++;
        }
    }
    return NULL;
}

/* ---- tiny 8x8 text blitter (clipped, no allocation) ----------------- */
static void hud_glyph(Frame *fb, int x, int y, int ch,
                      unsigned fr, unsigned fg, unsigned fbv) {
    if (ch < SH_FONT8_FIRST || ch >= SH_FONT8_FIRST + SH_FONT8_COUNT) ch = '?';
    const unsigned char *g = SH_FONT8[ch - SH_FONT8_FIRST];
    for (int gy = 0; gy < 8; gy++) {
        int py = y + gy;
        if (py < 0 || py >= fb->h) continue;
        unsigned bits = g[gy];
        if (!bits) continue;
        unsigned char *row = fb->rgb + ((size_t)py * fb->w) * 3;
        for (int gx = 0; gx < 8; gx++) {
            int px = x + gx;
            if (px < 0 || px >= fb->w) continue;
            if (bits & (1u << (7 - gx))) {
                row[px * 3 + 0] = (unsigned char)fr;
                row[px * 3 + 1] = (unsigned char)fg;
                row[px * 3 + 2] = (unsigned char)fbv;
            }
        }
    }
}

static void hud_text(Frame *fb, int x, int y, const char *s,
                     unsigned fr, unsigned fg, unsigned fbv) {
    for (; *s; s++, x += 8) hud_glyph(fb, x, y, (unsigned char)*s, fr, fg, fbv);
}

/* translucent panel: alpha-blend a dark rect (vintage debug look) */
static void hud_panel(Frame *fb, int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb->w) w = fb->w - x;
    if (y + h > fb->h) h = fb->h - y;
    if (w <= 0 || h <= 0) return;
    for (int py = y; py < y + h; py++) {
        unsigned char *row = fb->rgb + ((size_t)py * fb->w) * 3;
        for (int px = x; px < x + w; px++) {
            unsigned char *p = row + px * 3;
            p[0] = (unsigned char)((p[0] * 3 + 12) >> 2);   /* 25% black */
            p[1] = (unsigned char)((p[1] * 3 + 16) >> 2);
            p[2] = (unsigned char)((p[2] * 3 + 20) >> 2);
        }
    }
    /* 1px border */
    for (int px = x; px < x + w; px++) {
        if (y >= 0 && y < fb->h) {
            unsigned char *p = fb->rgb + ((size_t)y * fb->w + px) * 3;
            p[0] = 160; p[1] = 160; p[2] = 168;
        }
        if (y + h - 1 >= 0 && y + h - 1 < fb->h) {
            unsigned char *p = fb->rgb + ((size_t)(y + h - 1) * fb->w + px) * 3;
            p[0] = 160; p[1] = 160; p[2] = 168;
        }
    }
    for (int py = y; py < y + h; py++) {
        if (x >= 0 && x < fb->w) {
            unsigned char *p = fb->rgb + ((size_t)py * fb->w + x) * 3;
            p[0] = 160; p[1] = 160; p[2] = 168;
        }
        if (x + w - 1 >= 0 && x + w - 1 < fb->w) {
            unsigned char *p = fb->rgb + ((size_t)py * fb->w + x + w - 1) * 3;
            p[0] = 160; p[1] = 160; p[2] = 168;
        }
    }
}

/* ---- mode application (routes ONLY through the verbatim v8 path) ---- */

/* apply Gfx_MapEnvSet(idx, idx) — the single-preset view; the engine
 * itself boots identical pairs this way ({16,16}, {13,13}, ...). The
 * isFlashlightUnavailable auto-off rule stays engine-exact.           */
static void live_apply_preset(LiveApp *A, int idx, const char *why) {
    if (idx < 0 || idx >= SH_PRESET_COUNT) return;
    A->modeCursor = idx;
    sh_env_set_pair(&A->env, idx, idx);
    const ShEffectsInfo *p = &SH_MAP_EFFECTS_INFOS[idx];
    LOG_DBG("[env] Gfx_MapEnvSet(%d,%d) via %s — %s\n"
           "      spot %d/4096  wLI %d/4096  tint %d/%d/%d  fog %s %d (%d,%d,%d)"
           "  maxB 0x%02X  enum-%d%s\n",
           idx, idx, why, SH_MODE_NAMES[idx],
           p->spotLightIntensity, p->worldLightIntensity,
           p->worldTintQ12[0], p->worldTintQ12[1], p->worldTintQ12[2],
           p->field_E ? (p->field_E == 3 ? "DYN" : "ON ") : "OFF",
           p->fogDistance, p->fogColor[0], p->fogColor[1], p->fogColor[2],
           p->flags[1], p->flags[2],
           A->env.isFlashlightUnavailable ?
               "  [flashlight unavailable — engine auto-off]" : "");
}

/* apply an authentic pair from SH_PAIR_LIST */
static void live_apply_pair(LiveApp *A, int entry, const char *why) {
    if (entry < 0 || entry >= SH_PAIR_COUNT) return;
    const ShPairInfo *pr = &SH_PAIR_LIST[entry];
    A->pairCursor = entry;
    A->modeCursor = pr->p0;
    sh_env_set_pair(&A->env, pr->p0, pr->p1);
    LOG_DBG("[env] Gfx_MapEnvSet(%d,%d) via %s — %s (%s)%s%s\n",
           pr->p0, pr->p1, why, pr->name, pr->cite,
           pr->kind == 2 ? "  [load-screen blend target in the engine]" : "",
           A->env.isFlashlightUnavailable ?
               "  [flashlight unavailable — engine auto-off]" : "");
}

/* find the SH_PAIR_LIST entry matching a pair (or -1) */
static int live_pair_entry_of(int p0, int p1) {
    for (int i = 0; i < SH_PAIR_COUNT; i++)
        if (SH_PAIR_LIST[i].p0 == p0 && SH_PAIR_LIST[i].p1 == p1) return i;
    return -1;
}

/* ---- the overlay itself (called AFTER render_frame, window loops) --- */
static void live_draw_overlay(LiveApp *A) {
    Frame *fb = &A->fb;
    /* v23: the native 320x224 text grid is 40 columns of 8x8 glyphs —
     * the engine's own screens never exceed it (the options/save screens
     * wrap within 40 cols at 320 wide). The v22 HUD lines (up to 66
     * chars) OVERFLOWED the native framebuffer and ran off the right
     * edge. The compact layout re-formats every line to <= 39 cols; the
     * 640x360 non-engine presentation keeps the full v22 layout.        */
    int native = fb->w <= 400;
    A->nativeHud = native;
    if (A->menuOpen) {
        /* title */
        hud_panel(fb, 4, 4, fb->w - 8, fb->h - 8);
        char line[160];
        int y = 10;
        if (native) {
            hud_text(fb, 12, y, "SH1 WORLD MODES (map_info.c)",
                     255, 224, 128);
        } else {
            hud_text(fb, 12, y, "SH1 WORLD MODE BROWSER — MAP_EFFECTS_INFOS[21] (map_info.c, verbatim)",
                     255, 224, 128);
        }
        y += 12;
        if (native) {
            snprintf(line, sizeof(line), "Up/Dn sel Enter apply 0-9 Tab/Esc close");
            hud_text(fb, 12, y, line, 168, 168, 176);
        } else {
            snprintf(line, sizeof(line), "Gfx_MapEnvSet pairs — Up/Down select  Enter apply  0-9 jump  Tab/Esc close"
                     "  (rows %d+%d)", 21, SH_PAIR_COUNT);
            hud_text(fb, 12, y, line, 168, 168, 176);
        }
        y += 14;

        /* rows: 21 presets then 24 pairs then the CUTSCENES (+2..3 headers) */
        int totalRows = live_menu_rows(A);
        int rowH = 10;
        int visRows = (fb->h - 8 - 12 - 14 - 10 - 14) / rowH;
        if (visRows < 8) visRows = 8;
        if (visRows > totalRows) visRows = totalRows;
        int sel = clampi(A->menuSel, 0, totalRows - 1);
        if (sel < A->menuScroll) A->menuScroll = sel;
        if (sel >= A->menuScroll + visRows) A->menuScroll = sel - visRows + 1;
        A->menuScroll = clampi(A->menuScroll, 0, totalRows - visRows);
        int top = A->menuScroll;
        int rowCols = native ? 37 : 68;    /* highlight bar width      */

        for (int r = top; r < top + visRows && r < totalRows; r++) {
            int ry = y + (r - top) * rowH;
            int isSel = (r == sel);
            if (r == 0 || r == 21 + 1 || r == SH_MENU_BASE_ROWS) {
                /* section headers */
                const char *s = (r == 0)
                    ? (native ? "-- PRESETS 0..20 Gfx_MapEnvSet(k,k) --"
                              : "-- PRESETS 0..20 (single-pair Gfx_MapEnvSet(k,k)) ----")
                    : (r == 21 + 1)
                    ? (native ? "-- AUTHENTIC PAIRS (call sites) -------"
                              : "-- AUTHENTIC PAIRS (decomp call sites) ----------------")
                    : (native ? "-- CUTSCENES (.DMS; Z toggles) -------"
                              : "-- CUTSCENES — the .DMS camera tracks (Z toggles) ------");
                hud_text(fb, 12, ry, s, 128, 176, 255);
                continue;
            }
            if (r < 21 + 1) {
                int k = r - 1;
                const ShEffectsInfo *p = &SH_MAP_EFFECTS_INFOS[k];
                if (native) {
                    /* <= 37 cols: idx + name + the two key numbers.
                     * W126-A: %-21.21s TRUNCATES — the old %-13s padded
                     * but never truncated, so the 30/25/32-char names
                     * (k=2/3/5) ran 46/41/48 cols and the fog/spot
                     * numbers clipped off the 320-px grid (x=12 + 38.5
                     * drawable cols) — the exact defect this v23 comment
                     * claims was fixed.  1+2+1+21+1+6+1+4 = 37 cols.    */
                    snprintf(line, sizeof(line), "%s%2d %-21.21s %5.1fm %4.2f",
                             isSel ? ">" : " ", k, SH_MODE_NAMES[k],
                             p->fogDistance / 4096.0,
                             p->spotLightIntensity / 4096.0);
                } else {
                    snprintf(line, sizeof(line), "%s%2d %-27s sp%5.2f wL%5.2f f%s%6.1fm m%02X e%d",
                             isSel ? ">" : " ", k, SH_MODE_NAMES[k],
                             p->spotLightIntensity / 4096.0,
                             p->worldLightIntensity / 4096.0,
                             p->field_E ? (p->field_E == 3 ? "D" : "ON ") : "OFF",
                             p->fogDistance / 4096.0,
                             p->flags[1], p->flags[2]);
                }
                hud_text(fb, 12, ry, line,
                         isSel ? 0 : 224, isSel ? 0 : 224, isSel ? 0 : 232);
                if (isSel) {   /* inverse-video highlight bar */
                    for (int px = 12; px < 12 + 8 * rowCols && px < fb->w - 12; px++)
                        for (int gy = 0; gy < 8; gy++) {
                            int py = ry + gy;
                            /* W140: the bounds guard runs BEFORE the pointer
                             * is formed (the pairs/cutscenes blocks' own
                             * order) — on a tiny --res framebuffer the
                             * selected row can sit outside fb->h and forming
                             * fb->rgb + OOB is UB even though the guarded
                             * write never happens. */
                            if (py < 0 || py >= fb->h || px < 0 || px >= fb->w) continue;
                            /* invert ALL pixels of the glyph row — the
                             * intentional inverse-video (the black glyph
                             * reads white on the inverted bar) */
                            unsigned char *q = fb->rgb + ((size_t)py * fb->w + px) * 3;
                            q[0] = (unsigned char)(255 - q[0]);
                            q[1] = (unsigned char)(255 - q[1]);
                            q[2] = (unsigned char)(255 - q[2]);
                        }
                }
            } else if (r < SH_MENU_BASE_ROWS) {
                int e = r - 21 - 2;
                const ShPairInfo *pr = &SH_PAIR_LIST[e];
                if (native) {
                    snprintf(line, sizeof(line), "%s{%2d,%2d} %-22s",
                             isSel ? ">" : " ", pr->p0, pr->p1, pr->name);
                } else {
                    snprintf(line, sizeof(line), "%s{%2d,%2d} %-24s %-27s",
                             isSel ? ">" : " ", pr->p0, pr->p1, pr->name, pr->cite);
                }
                hud_text(fb, 12, ry, line,
                         isSel ? 0 : 200, isSel ? 0 : 224, isSel ? 0 : 255);
                if (isSel) {
                    for (int px = 12; px < 12 + 8 * rowCols && px < fb->w - 12; px++)
                        for (int gy = 0; gy < 8; gy++) {
                            int py = ry + gy;
                            if (py < 0 || py >= fb->h || px < 0 || px >= fb->w) continue;
                            unsigned char *q = fb->rgb + ((size_t)py * fb->w + px) * 3;
                            q[0] = (unsigned char)(255 - q[0]);
                            q[1] = (unsigned char)(255 - q[1]);
                            q[2] = (unsigned char)(255 - q[2]);
                        }
                }
            } else {
                /* W95-P4b: the CUTSCENES rows — play <name>.DMS on the
                 * booted room (Enter arms through the same path as the Z
                 * key / --cutscene-mode). The authored-room marking comes
                 * from SH_CUTSCENE_ROOMS (the W93-D cell derivation). */
                int e = r - SH_MENU_BASE_ROWS - 1;
                const ShCutRoomInfo *ri =
                    sh_cutscene_room_of(A->cutDmsNames[e]);
                if (native) {
                    snprintf(line, sizeof(line), "%s%-13s %s",
                             isSel ? ">" : " ", A->cutDmsNames[e],
                             ri ? ri->room : "this room");
                } else {
                    snprintf(line, sizeof(line), "%splay %-13s on this room  %s",
                             isSel ? ">" : " ", A->cutDmsNames[e],
                             ri ? ri->cite : "(authored room unknown)");
                }
                hud_text(fb, 12, ry, line,
                         isSel ? 0 : 128, isSel ? 0 : 255, isSel ? 0 : 128);
                if (isSel) {
                    for (int px = 12; px < 12 + 8 * rowCols && px < fb->w - 12; px++)
                        for (int gy = 0; gy < 8; gy++) {
                            int py = ry + gy;
                            if (py < 0 || py >= fb->h || px < 0 || px >= fb->w) continue;
                            unsigned char *q = fb->rgb + ((size_t)py * fb->w + px) * 3;
                            q[0] = (unsigned char)(255 - q[0]);
                            q[1] = (unsigned char)(255 - q[1]);
                            q[2] = (unsigned char)(255 - q[2]);
                        }
                }
            }
        }
        y += visRows * rowH + 2;
        hud_text(fb, 12, y, native
                 ? "f=ON/OFF/DYN field_E  m=maxB(flags1)"
                 : "fog: ON/OFF/DYN = field_E · m = maxBrightness(flags[1]) · e = UnkGfxEnum light path",
                 150, 150, 158);
        return;
    }

    if (!A->hudOn) return;

    /* status HUD: live env state, straight from the verbatim env port.
     * env84 holds the CURRENT pair targets (set by the last verbatim
     * sh_env_set_pair); identify the preset indexes by comparing the
     * embedded preset table, then name the pair.                        */
    char l1[96], l2[160];
    const ShEffectsInfo *cur = &A->env.cur.effectsInfo;
    /* comparator: all fields EXCEPT fogDistance on field_E==3 rows — and
     * the live distance is printed from cur anyway (see l2).
     * W126-A, THE FIELD-LEVEL TRUTH: the field_E=3 dynamic-fog tick
     * (sh1_billboard.c:626-641; decomp WorldEnv_Update effects.c:434
     * transitionTo[slot].fogDistance) rewrites the ENTRY-level
     * fogDistance — ShEnvEntry's own state field env84[slot].fogDistance
     * (= 491; seeded from the preset by sh_env_entry_from_preset,
     * sh1_env.c:462-466).  The fogDistance this comparator READS is
     * the OTHER one: env84[i].effectsInfo.fogDistance, the verbatim
     * PARAMS copy (sh_env_entry_from_preset's e->effectsInfo = *p,
     * sh1_env.c:457; decomp WorldEnv_StateFromPreset effects.c:366
     * arg0->params = *preset leaves params.fogDistance verbatim) — the
     * tick NEVER rewrites that one.  The gated field_E==3 fogDistance
     * skip below is therefore a conservative no-op safety, not a
     * correctness need: only preset 5 has field_E==3, and it matches
     * on every compared field regardless.  The old blanket skip
     * collapsed presets 6/7, which are identical in every compared
     * field and differ ONLY in fogDistance (57344 = 14 m vs 38092 =
     * 9.29987 m — map_info.c): every preset-7 state reported
     * "ENV{6,6} pure night" and the {7,4}/{7,7}/{7,9} pairs read as
     * "mixed".  For field_E!=3 rows fogDistance is a stable preset
     * field and IS compared.                                            */
    int a = -1, b = -1;
    for (int k = 0; k < SH_PRESET_COUNT; k++) {
        const ShEffectsInfo *p = &SH_MAP_EFFECTS_INFOS[k];
        if (a < 0 &&
            p->flags[0] == A->env.env84[0].effectsInfo.flags[0] &&
            p->flags[1] == A->env.env84[0].effectsInfo.flags[1] &&
            p->flags[2] == A->env.env84[0].effectsInfo.flags[2] &&
            p->spotLightIntensity == A->env.env84[0].effectsInfo.spotLightIntensity &&
            p->worldLightIntensity == A->env.env84[0].effectsInfo.worldLightIntensity &&
            p->worldTintQ12[0] == A->env.env84[0].effectsInfo.worldTintQ12[0] &&
            p->worldTintQ12[1] == A->env.env84[0].effectsInfo.worldTintQ12[1] &&
            p->worldTintQ12[2] == A->env.env84[0].effectsInfo.worldTintQ12[2] &&
            p->field_E == A->env.env84[0].effectsInfo.field_E &&
            p->fogColor[0] == A->env.env84[0].effectsInfo.fogColor[0] &&
            p->fogColor[1] == A->env.env84[0].effectsInfo.fogColor[1] &&
            p->fogColor[2] == A->env.env84[0].effectsInfo.fogColor[2] &&
            (p->field_E == 3 ||   /* W126-A: conservative safety — the     */
             /* FollowLight tick rewrites the ENTRY-level fogDistance, */
             /* NOT this verbatim params copy (block comment above)    */
             p->fogDistance == A->env.env84[0].effectsInfo.fogDistance))
            a = k;
        if (b < 0 &&
            p->flags[0] == A->env.env84[1].effectsInfo.flags[0] &&
            p->flags[1] == A->env.env84[1].effectsInfo.flags[1] &&
            p->flags[2] == A->env.env84[1].effectsInfo.flags[2] &&
            p->spotLightIntensity == A->env.env84[1].effectsInfo.spotLightIntensity &&
            p->worldLightIntensity == A->env.env84[1].effectsInfo.worldLightIntensity &&
            p->worldTintQ12[0] == A->env.env84[1].effectsInfo.worldTintQ12[0] &&
            p->worldTintQ12[1] == A->env.env84[1].effectsInfo.worldTintQ12[1] &&
            p->worldTintQ12[2] == A->env.env84[1].effectsInfo.worldTintQ12[2] &&
            p->field_E == A->env.env84[1].effectsInfo.field_E &&
            p->fogColor[0] == A->env.env84[1].effectsInfo.fogColor[0] &&
            p->fogColor[1] == A->env.env84[1].effectsInfo.fogColor[1] &&
            p->fogColor[2] == A->env.env84[1].effectsInfo.fogColor[2] &&
            (p->field_E == 3 ||   /* W126-A: conservative safety — the     */
             /* FollowLight tick rewrites the ENTRY-level fogDistance, */
             /* NOT this verbatim params copy (block comment above)    */
             p->fogDistance == A->env.env84[1].effectsInfo.fogDistance))
            b = k;
    }
    int e0 = (a >= 0 && b >= 0) ? live_pair_entry_of(a, b) : -1;
    /* W95-P4b: the CUTSCENE status line (name, t, rate, chara) — drawn
     * only while the cutscene player is armed (A->ovr.cut). The state
     * reads are the player's own: the g_Cutscene_Timer (Q19.12 playback
     * frames -> seconds at the DMS's own 30 frames/s timeline), the
     * Q12(rate) playback rate, and the live chara instances (sh1_anm.c). */
    char cutNm[16];      /* the file NAME ("OPEN.DMS")                  */
    char cutLineN[96];   /* the native <= 39-col form (the buffer holds
                          * the %g worst case; the 40-col grid clips)   */
    char cutLineF[192];  /* the full-width form                          */
    cutNm[0] = cutLineN[0] = cutLineF[0] = 0;
    if (A->ovr.cut) {
        const Sh1Dms *d = &g_cutPlayer.dms;
        const char *base = strrchr(d->path, '/');
        #ifdef _WIN32
        { const char *bs = strrchr(d->path, '\\');
          if (bs && (!base || bs > base)) base = bs; }
        #endif
        base = base ? base + 1 : d->path;
        snprintf(cutNm, sizeof(cutNm), "%.15s", base);
        double cutT = (double)g_cutPlayer.timerQ12 / 4096.0 / 30.0;
        double cutTot = (double)d->totalFrames / 30.0;
        double cutRate = (double)g_cutPlayer.rateQ12 / 4096.0;
        const char *cutCh = "none";
        char cutChBuf[40];
        if (g_anmInstCount > 0) {
            const char *n0 = g_anmInsts[0].c->name;
            snprintf(cutChBuf, sizeof(cutChBuf), "%.24s%s", n0,
                     g_anmInstCount > 1 ? "+" : "");
            cutCh = cutChBuf;
        }
        snprintf(cutLineN, sizeof(cutLineN), "CUT %.9s t%5.1f x%g %s",
                 cutNm, cutT, cutRate, cutCh);
        const ShCutRoomInfo *ri = sh_cutscene_room_of(cutNm);
        snprintf(cutLineF, sizeof(cutLineF),
                 "cutscene %s  t %.2f / %.2f s (DMS timeline)  rate x%g"
                 "  chara %s%s%s%s",
                 cutNm, cutT, cutTot, cutRate, cutCh,
                 ri ? "  [authored: " : "",
                 ri ? ri->room : "", ri ? "]" : "");
    }
    if (native) {
        /* ---- compact 40-column layout (native 320x224): every line
         * <= 39 chars, the engine's own on-screen text density. The
         * panel holds 6 lines (62px = 28% of 224 — the options screen
         * uses a comparable share when its panels are open).         */
        char c1[48], c2[48], c3[48], c4[48], c5[48];
        const char *nm = (a >= 0 && b >= 0) ?
            (a == b ? SH_MODE_NAMES[a] :
             (e0 >= 0 ? SH_PAIR_LIST[e0].name : "mixed")) : "?";
        /* truncate the preset/pair name to fit the 40-col grid       */
        char nmT[15];
        snprintf(nmT, sizeof(nmT), "%.14s", nm);
        snprintf(c1, sizeof(c1), "ENV{%d,%d} %s", a, b, nmT);
        snprintf(c2, sizeof(c2), "FOG %s %4.1fm (%d,%d,%d)",
                 cur->field_E ? (cur->field_E == 3 ? "DYN" : "ON ") : "OFF",
                 cur->fogDistance / 4096.0,
                 cur->fogColor[0], cur->fogColor[1], cur->fogColor[2]);
        snprintf(c3, sizeof(c3), "LI %4.2f SP %4.2f E%d FL%s%s",
                 cur->worldLightIntensity / 4096.0,
                 cur->spotLightIntensity / 4096.0,
                 (int)cur->flags[2],
                 A->env.flashlightIntensity ? " ON" : " OFF",
                 A->env.flashlightIntensity &&
                     !A->env.isFlashlightOn ? "*" : "");
        /* the R2 (self) view status: state, the current head offsets
         * and the DATA-DERIVED limits (HB_BASE.ANM LookAround)      */
        {
            double hy = (double)A->r2.headYaw * 360.0 / 4096.0;
            double hp = (double)A->r2.headPitch * 360.0 / 4096.0;
            const char *st = A->r2.active ? "ON " :
                             (A->r2.returning ? "RET" :
                              (A->r2.restricted ? "ZONE" : "OFF"));
            snprintf(c4, sizeof(c4), "R2 %s Y%+05.1f P%+04.1f L82/7.7",
                     st, hy, hp);
        }
        {
            /* W97: the Z cutscene hint — the staged count (or ON when
             * armed); the old line never mentioned Z (the user's "no way
             * of launching this" discoverability gap) */
            char zh[8];
            if (A->ovr.cut) snprintf(zh, sizeof(zh), "ON");
            else if (A->cutDmsCount > 0)
                snprintf(zh, sizeof(zh), "%d", (unsigned)(A->cutDmsCount & 63));
            else snprintf(zh, sizeof(zh), "--");
            snprintf(c5, sizeof(c5), "TAB menu H hud Y r2 %c Z cut %s + arrows",
                     A->r2.viewKey, zh);
        }
        int wMax = 0;
        const char *ls[6] = { cutLineN, c1, c2, c3, c4, c5 };
        for (int i = 0; i < 6; i++) {
            if (!ls[i][0]) continue;   /* the absent cutscene line      */
            int w = 8 * (int)strlen(ls[i]);
            if (w > wMax) wMax = w;
        }
        int panelW = wMax + 16;
        if (panelW > fb->w - 8) panelW = fb->w - 8;
        hud_panel(fb, 4, 4, panelW, cutLineN[0] ? 73 : 62);
        {   /* W95-P4b: the cutscene line leads the panel when armed    */
            int yy = 9;
            if (cutLineN[0]) {
                hud_text(fb, 12, yy, cutLineN, 128, 255, 128);
                yy += 11;
            }
            hud_text(fb, 12, yy, c1, 255, 224, 128); yy += 11;
            hud_text(fb, 12, yy, c2, 224, 224, 232); yy += 11;
            hud_text(fb, 12, yy, c3, 224, 224, 232); yy += 11;
            hud_text(fb, 12, yy, c4, 200, 255, 200); yy += 11;
            hud_text(fb, 12, yy, c5, 150, 150, 158);
        }
        return;
    }

    snprintf(l1, sizeof(l1), "ENV pair {%d,%d} %s", a, b,
             (a >= 0 && b >= 0) ? (a == b ? SH_MODE_NAMES[a] :
             (e0 >= 0 ? SH_PAIR_LIST[e0].name : "mixed pair")) : "?");
    snprintf(l2, sizeof(l2), "fog %s %.2fm (%d,%d,%d)  wLI %.2f  spot %.2f  e%d  fl %d/4096%s  |  R2 %s Y%+05.1f P%+04.1f",
             cur->field_E ? (cur->field_E == 3 ? "DYN" : "ON") : "OFF",
             cur->fogDistance / 4096.0,
             cur->fogColor[0], cur->fogColor[1], cur->fogColor[2],
             cur->worldLightIntensity / 4096.0,
             cur->spotLightIntensity / 4096.0,
             (int)cur->flags[2], A->env.flashlightIntensity,
             A->env.isFlashlightOn ? " ON" : "",
             A->r2.active ? "VIEW" : (A->r2.returning ? "RET " : "off "),
             (double)A->r2.headYaw * 360.0 / 4096.0,
             (double)A->r2.headPitch * 360.0 / 4096.0);
    int w1 = 8 * (int)strlen(l1), w2 = 8 * (int)strlen(l2),
        w0 = 8 * (int)strlen(cutLineF);
    int panelW = (w1 > w2 ? w1 : w2);
    if (w0 > panelW) panelW = w0;
    panelW += 16;
    if (panelW > fb->w - 8) panelW = fb->w - 8;
    hud_panel(fb, 4, 4, panelW, cutLineF[0] ? 49 : 38);
    hud_text(fb, 12, 9,  l1, 255, 224, 128);
    hud_text(fb, 12, 20, l2, 224, 224, 232);
    if (cutLineF[0])
        hud_text(fb, 12, 31, cutLineF, 128, 255, 128);   /* W95-P4b */
    hud_text(fb, 12, cutLineF[0] ? 42 : 31,
             "Tab mode-browser   [ ] presets   , . pairs   Z cutscene   H hide   Y r2 view",
             150, 150, 158);
}


/* v49 (task 3 — the USER PROGRAMMABLE LIGHT): the runtime camera-like
 * movement. The light moves in ALL the ways the camera can — I/K fwd/
 * back, J/O left/right, U/C up/down — in the CAMERA frame (the anchor's
 * own frame); T/G aim the pitch, A/E the yaw (the ANGLE DISTINCTION).
 * The first nudge converts the current anchor into a free-world light
 * (engine mode 1) AT the anchor's own position — the light then holds a
 * world pose while the camera keeps moving, exactly like the authored
 * follow:'world' surface (a later nudge keeps nudging the world pose).
 * F toggles the flashlight (Game_FlashlightToggle); day modes stay
 * inert (the verbatim Spot gates).                                       */
static void user_light_nudge(LiveApp *A, int axis, float dir) {
    CamPose cp = playback_current_pose(&A->play, A->track, &A->ovr);
    /* v49-audit (A3-2): while the R2 self view is engaged the render and
     * the light anchor ride r2view_pose — the nudge must freeze from the
     * SAME pose or the first press teleports the light (live_render's
     * discipline at the r2view_tick sites). */
    if (A->r2.active || A->r2.returning)
        cp = r2view_pose(&A->r2, &cp);
    v3 X, Y, Z;
    quat_axes(cp.q, &X, &Y, &Z);
    float wp[3];
    sh_user_light_world_pos(cp.pos, cp.q, wp);
    const float st = 0.25f * dir;   /* 0.25 m per press (OS key-repeat = held) */
    if (axis == 0) { wp[0] += X.x * st; wp[1] += X.y * st; wp[2] += X.z * st; }
    else if (axis == 1) { wp[0] += Y.x * st; wp[1] += Y.y * st; wp[2] += Y.z * st; }
    else { wp[0] -= Z.x * st; wp[1] -= Z.y * st; wp[2] -= Z.z * st; }  /* fwd = -Z */
    g_userLightMode = 1;             /* engine mode 1: the free-world light  */
    g_userLightLine = 0;             /* a nudge overrides the LINE travel    */
    g_userLightWorld[0] = wp[0];
    g_userLightWorld[1] = wp[1];
    g_userLightWorld[2] = wp[2];
    LOG_DBG("[userlight] world pos now %.2f, %.2f, %.2f (mode 1)\n",
           wp[0], wp[1], wp[2]);
    /* v49-audit (A3-4): while PAUSED no tick fires, so the FX anchor
     * (recomputed per output frame) would move but the mesh light stays
     * latched at the pre-nudge pose until unpause — refresh the pose
     * once now (the boot-frame precedent calls sh_env_update_pose
     * outside the tick grid when ticksDone == 0). */
    if (A->play.paused) {
        sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
        sh_env_update_pose(&A->env, cp.pos, cp.q);
    }
}
