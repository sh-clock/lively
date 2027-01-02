#include "sh1_log.h" /* W155: the canonical log law (LOG_ERR/WARN/INFO/DBG) */
#include "sh1_audio_sfx.h" /* W181-S2: the Sd_AudioStreamingCheck twin
                              * (the ended-edge play-out poll) + the
                              * cutscene audio disarm surface */
/* ==================================================================== */
/* W78 — THE AUTHENTIC 4:3 PRESENTATION (--aspect43)                     */
/* The PS1 shows the 320x224 NTSC progressive framebuffer on a 4:3 TV: the */
/* pixel aspect ratio is (4/3)/(320/224) = 0.9333 (pixels 7.14 % taller    */
/* than wide — the full derivation at frame_scale_nearest, sh1_raster.c).  */
/* The engine raster stays 320x224; ONLY the presentation is scaled. The  */
/* CLI sets g_presentW/H once (0 = off: every PNG carries the raw render   */
/* resolution, the pre-W78 behavior); every frame PNG sink goes through    */
/* write_frame_png so --shot / --r2shot / --save-final / the S key / the   */
/* HUD snap all present identically.                                      */
/* ==================================================================== */
static int g_presentW = 0, g_presentH = 0;   /* the 4:3 canvas; 0 = off  */
static int g_interlace = 0;                 /* W80: the 480i presentation
                                              * (see the model block at
                                              * frame_interlace_blit,
                                              * sh1_raster.c)  */

/* W143 (the owner's repo-wide log prune): the verbose tier.  0 (default)
 * = the CONCISE log (one line per event, aggregates only); 1 (set by
 * --verbose/-v or FOGPOC_VERBOSE) = the full engineering dumps (the
 * decomp-cited multi-line banners the waves used to print unconditionally).
 * Harnesses that need a verbose form set FOGPOC_VERBOSE=1 (the FOGPOC_STEPTRACE
 * pattern).  FAILURES and warnings are NEVER gated — only prose is. */
static int g_verbose = 0;
int sh1_log_verbose(void) { return g_verbose; }

/* the ONE PNG sink for engine frames: the raw render-res frame, or the
 * 4:3 nearest-neighbor presentation when --aspect43 is on (1 = written).
 *
 * W80 --interlace: the authentic 480i presentation (the game's own
 * interlaced screens — b_konami.c:33 / credits.c:215 /
 * item_screens_2.c:115-117 — run the 448-row interlaced framebuffer
 * at VRAM y=32; the rooms stay progressive, game_main.c:81 — so this
 * is an opt-in mode and the default render is untouched).  Every
 * written frame is one VSync drawing pass onto the HIDDEN field's
 * lines (the game's DR_MODEs never allow drawing to the displayed
 * field — SetDrawMode dfe=0, so the 480i GPU skips the displayed
 * field, gpu_sw_backend.cpp:230-233 + gpu.h:325-330), scanned out as
 * the field PNG (every other VRAM row, gpu_sw.cpp:344-360/:592-609) —
 * `<base>_even.png` / `<base>_odd.png`, named by the drawn field's row
 * parity — and each even-field pass completes a full interlaced
 * frame, also written as the 448-row weave `<base>_480i.png` (the
 * emulator's interlaced output).  The displayed-field parity toggles
 * per written frame (gpu.cpp:933-937), so a two-shot run at
 * consecutive engine ticks renders the odd/even pair.  W89: the flags
 * now COMBINE — with --aspect43 every interlace PNG goes through the
 * 4:3 resampler (the fields at the 240p pixel aspect 0.9333, the weave
 * at the 480i pixel aspect (4/3)/(320/448) = 1.8667 — the emulator's
 * double-height interlaced display texture stretched to the 4:3
 * window; the full derivation at the W89 block, sh1_raster.c).       */
/* W89: write ONE presented PNG — `src` nearest-scaled onto the
 * g_presentW x g_presentH 4:3 canvas by the W78 resampler. Under
 * --interlace the src is the field scanout (the 240p pixel aspect) or
 * the 448-row weave (the 480i pixel aspect) — the size-driven mapping
 * IS the field geometry (the W89 block, sh1_raster.c). Falls back to
 * the raw src on allocation/scale failure (the W80-a2 contract).   */
static int write_presented_png(const char *path, const Frame *src) {
    uint8_t *rgb = (uint8_t *)malloc((size_t)g_presentW * (size_t)g_presentH * 3);
    if (!rgb) {
        LOG_ERR("present: out of memory for the %dx%d 4:3 canvas\n",
                g_presentW, g_presentH);
        return write_png_rgb(path, src->rgb, src->w, src->h);
    }
    if (!frame_scale_nearest(src, g_presentW, g_presentH, rgb)) {   /* W80-a2 */
        LOG_ERR("present: 4:3 scale failed (%dx%d <- %dx%d) — "
                "writing the raw render\n", g_presentW, g_presentH, src->w, src->h);
        free(rgb);
        return write_png_rgb(path, src->rgb, src->w, src->h);
    }
    int ok = write_png_rgb(path, rgb, g_presentW, g_presentH);
    free(rgb);
    return ok;
}

static int write_frame_png_field(const char *path, const Frame *fb) {
    if (g_interlace) {
        int field = frame_interlace_blit(fb);
        char base[1024];
        size_t n = strlen(path);
        if (n >= 4 && !strcmp(path + n - 4, ".png")) {
            if (n - 4 >= sizeof(base)) { LOG_ERR("path too long\n"); return 0; }
            memcpy(base, path, n - 4); base[n - 4] = 0;
        } else {
            if (n >= sizeof(base)) { LOG_ERR("path too long\n"); return 0; }
            strcpy(base, path);
        }
        char fpath[1100];
        Frame fld;
        if (!frame_interlace_scanout(&fld, field)) {
            LOG_ERR("interlace: field scanout failed\n");
            return 0;
        }
        snprintf(fpath, sizeof(fpath), "%s_%s.png", base,
                 field ? "odd" : "even");
        /* W89: combined mode — the field presents at the 240p pixel
         * aspect (a 224-line scanout is a full-raster image; the same
         * mapping as --aspect43 alone, so a static pair md5-matches a
         * plain W78 shot) */
        int ok = (g_presentW > 0 && g_presentH > 0)
            ? write_presented_png(fpath, &fld)
            : write_png_rgb(fpath, fld.rgb, fld.w, fld.h);
        free(fld.rgb); free(fld.z);
        if (!ok) { LOG_ERR("failed to write %s\n", fpath); return 0; }
        if (field == 0) {
            /* each EVEN-field pass completes the pair with the previous
             * odd pass — write the full 448-row weave then (the first
             * pass is always odd: displayed field starts at parity 0,
             * the drawing lands on 1 — gpu_sw_backend.cpp:230-233) */
            Frame wv;
            if (frame_interlace_weave(&wv)) {
                snprintf(fpath, sizeof(fpath), "%s_480i.png", base);
                /* W89: combined mode — the weave presents at the 480i
                 * pixel aspect (4/3)/(320/448) = 1.8667, the emulator's
                 * double-height interlaced display texture stretched to
                 * the 4:3 window (the W89 block, sh1_raster.c) */
                ok = (g_presentW > 0 && g_presentH > 0)
                    ? write_presented_png(fpath, &wv)
                    : write_png_rgb(fpath, wv.rgb, wv.w, wv.h);
                frame_interlace_weave_release(&wv);
                if (!ok) { LOG_ERR("failed to write %s\n", fpath); return 0; }
            }
        }
        return 1;
    }
    if (g_presentW <= 0 || g_presentH <= 0)
        return write_png_rgb(path, fb->rgb, fb->w, fb->h);
    return write_presented_png(path, fb);   /* W78 */
}

/* W114 primary (AU1's audit trap): a STILL snapshot under --interlace must
 * carry the DETERMINISTIC pair + weave — one call drew ONE field (the first
 * pass is always odd) and the `_480i.png` weave (written on an even pass)
 * was unreachable from every single-shot path (--shot/--r2shot/--save-final
 * /the S key/the self-tests), while the callers' "wrote <path>.png" message
 * named a file that was never written. THE FIX: a still gets BOTH passes
 * from the SAME raster — the odd field, then the even field (the emulator's
 * static-screen 480i form: both fields of one frame; the weave completes
 * the full 448-row image). A LIVE sequence is untouched (the realtime
 * blit path drives the parity itself; only the snapshot calls land here). */
static int write_frame_png(const char *path, const Frame *fb) {
    if (!g_interlace)
        return write_frame_png_field(path, fb);
    if (!write_frame_png_field(path, fb)) return 0;   /* the odd pass   */
    if (!write_frame_png_field(path, fb)) return 0;   /* even + weave   */
    LOG_INFO("interlace still: wrote the field pair + weave (%s_{odd,even,480i}"
           ".png)\n", path);
    return 1;
}

/* the 32bpp presentation for the window backend that cannot stretch (the
 * raw X11 path: XPutImage is 1:1) — the SAME nearest mapping over the
 * packed pixels, so the window shows exactly the PNG's pixels. (Win32
 * stretches through StretchDIBits and never calls it — guarded so the
 * MinGW build stays warning-free.) */
#if !defined(_WIN32)
static void present_argb_nearest(const Frame *fb, const uint32_t *argb,
                                 int outW, int outH, uint32_t *out) {
    for (int y = 0; y < outH; y++) {
        const uint32_t *srcRow = argb +
            (size_t)((int64_t)y * fb->h / outH) * (size_t)fb->w;
        uint32_t *dstRow = out + (size_t)y * (size_t)outW;
        for (int x = 0; x < outW; x++)
            dstRow[x] = srcRow[(int64_t)x * fb->w / outW];
    }
}
#endif

static void user_light_aim(LiveApp *A, int axis, float d) {
    g_userLightHasRot = 1;           /* the first press AUTHORS the aim      */
    /* W102 A3-F1b: a user keypress IS a creative authoring — the W54
     * g_userLightRotGlbDefault flag ("the rot is ONLY the GLB's unbiased
     * SH1X userLightRot copy, NOT a creative authoring") was NEVER
     * cleared here, so sh_env_update_pose's rotIsAuthored test
     * (g_userLightHasRot && !g_userLightRotGlbDefault, sh1_billboard.c:437)
     * kept the beam at the fixed SH_LIGHT_DIR_CAM_Q12 -15deg constant
     * on every room whose GLB carries the userLight EXTRAs (ALL of
     * them — ipd2gltf.py:7293 emits the verbatim attribs in every
     * room): the runtime aim keys (T/G/A/E) were dead both paused and
     * live. Clear the flag with the same press that authors the rot. */
    g_userLightRotGlbDefault = 0;
    g_userLightRot[axis] += d;       /* pitch deg (0) / yaw deg (1)          */
    LOG_DBG("[userlight] rot now pitch %.1f, yaw %.1f\n",
           g_userLightRot[0], g_userLightRot[1]);
    /* W102 A3-F1 (the v49-audit A3-4 class, missed for the AIM keys): while
     * PAUSED no tick fires, so the light pose (env.light.dir/pos/field_28 —
     * the beam BOTH the mesh per-vertex path and fx_lens_exec's direction
     * read) stays latched at the pre-aim pose until unpause.
     * user_light_nudge (sh1_hud.c:594-626) refreshes the pose for the MOVE
     * keys (its A3-4 note); the aim pair (T/G pitch, A/E yaw) needs the
     * identical refresh from the same held-tick camera — the R2 self-view
     * pose when engaged, the vcam hold via playback_current_pose. */
    if (A && A->play.paused) {
        CamPose cp = playback_current_pose(&A->play, A->track, &A->ovr);
        if (A->r2.active || A->r2.returning)
            cp = r2view_pose(&A->r2, &cp);
        sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
        sh_env_update_pose(&A->env, cp.pos, cp.q);
    }
}

#ifndef _WIN32
#include <dirent.h>   /* W95-P4b: the .DMS enumeration (opendir/readdir)   */
#endif
#include "sh1_anm.h"  /* W134-A3: the ANM runtime's public API (the alias/finale-swap surface — the boot's --anm-swap/--anm-restore debug twins call it; the sh1_dms.c driver wires the same face) */
#include "sh1_lightning.h"  /* W231: the scene-load map-boot reset — the
                             * Map_WorldObjectsInit stand-in below calls
                             * sh1_lightning_reset (func_800E16FC) */

/* ==================================================================== */
/* W95-P4b — THE CUTSCENE MODE (the user-facing surface)                   */
/* The engine's --cutscene machinery (src/sh1_dms.c: the DMS camera/actor  */
/* track + the letterbox/fade frame, W80/W90b) is LANDED and gated — this  */
/* block only exposes it: the --cutscene-mode NAME (the boot), the Z key   */
/* (the runtime toggle on the CURRENT room), the Tab browser's CUTSCENES   */
/* rows, and the playback keys (SPACE pause / L+R scrub / UP+DOWN rate —  */
/* all composing with the existing live_action paths). Every arm routes   */
/* through cutscene_arm_loaded() — the --cutscene boot block's own         */
/* sequence, factored verbatim — so a --cutscene-mode boot renders         */
/* BYTE-IDENTICAL to --cutscene (the tools/tests/cutscene_mode_test.py    */
/* gate).                                                                  */
/* ==================================================================== */

/* the pre-arm fixed-camera state (the runtime disarm's restore: a Z-off   */
/* returns to the --cam override or the camdat track exactly as booted)   */
static int g_cutPrevUseFixed = 0;
/* B4-F3: the pre-arm camera pose — the disarm restores the --cam/
 * --fixcam override's own eye/target/fov, not just its mode flag (the
 * engine's vcReturnPreAutoCamWork restores the pre-cutscene camera) */
static v3 g_cutPrevEye, g_cutPrevTarget;
static float g_cutPrevFovDeg = 53.1301f;
static int g_cutPrevPoseValid = 0;

/* the GLB dir of the booted room (captured at the cutscene-name          */
/* resolution, BEFORE the W72 owned-GLB-path free; the CUTSCENES search   */
/* path + the browser enumeration read it at the LiveApp init)            */
static char g_cutGlbDir[512] = ".";

/* W115: the accessor the audio corpus scan rides (sh1_audio.c's         */
/* cs_xa_corpus_scan) — the SAME third search dir the --cutscene          */
/* auto-actor probes (sh1_main.c:4972's dirs[]).  The chara GLBs sit     */
/* BESIDE the booted room GLB on the ANDROID twin (the flat assets/sh1   */
/* staging — the JNI passes --input <filesDir>/sh1 but never chdir's,    */
/* so a CWD-relative "glbs_chara" probe can never resolve on-device;     */
/* the booted GLB's own dir is the only portable truth).  Returns NULL   */
/* for the untouched "." default so the scan's dir list stays lean.      */
const char *sh1_main_glb_dir(void) {
    return (g_cutGlbDir[0] && strcmp(g_cutGlbDir, ".")) ? g_cutGlbDir : NULL;
}

/* case-insensitive name compare (the browser list's dedupe + sort; the   */
/* rip's own file names vary in case)                                     */
static int sh1_cut_cicmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

/* the dir part of a GLB path ("." when bare — the CWD candidates are     */
/* relative anyway)                                                        */
/* W106: the booted room's GLB path — the cutscene-audio arm/disarm
 * re-reads the SH1X.audio block from the file (the GLB's JSON is freed
 * after the scene load; the cutscene program REPLACES the parsed room
 * state, so the disarm re-parses the room's own audio from the source,
 * exactly like a fresh scene load). */
static char g_audioRoomGlb[600];

/* W181-S2: the deferred room restore — set by sh1_cutscene_audio_end
 * when the cutscene ends while a dialogue XA line is still streaming
 * (the play-out law block below); the selfview's ended-block poll
 * (sh1_cutscene_audio_restore_poll) completes the restore once the
 * stream twin reaches None; a scrub back hands it to the guard (the
 * W182 repair: a failed re-arm delivers it, a successful one clears
 * it — the rearm). */
static int s_csRestorePending = 0;

/* W108: the cutscene-audio ROOM RESTORE — the engine's SysState_Gameplay
 * return law (the map driver's cutscene-exit form: Sd_SfxStop of the
 * cutscene's own loops — map0_s00_2.c:1176 func_800DBE00 / :1249 the
 * WorldObjectsUpdate stop of Sfx_Unk1361 "past the cutscene" — then the
 * map's own song + the ambient bed re-armed at the BOOT weather). The
 * SAME law serves every exit surface: the Z-key disarm, the ARM REFUSAL
 * (the browser armed a cutscene whose authored room's GLB carries no
 * audio.cutscenes[NAME] block — the old program used to keep sounding
 * through the new cutscene, the owner's "two related audio tracks
 * together / one is used in the NEXT cutscene"), and the cutscene END
 * (the driver's terminal state below). No-ops when nothing is armed. */
static void cutscene_audio_room_restore_now(int ownedBgm, int sticky) {
    /* W181-S2 split: the UNGUARDED second half — the room program's own
     * re-parse. The disarm (the exit law's first half) may have ALREADY
     * run (the play-out form below disarms at the ended edge and the
     * deferred poll completes the re-parse LATER, when the XA stream
     * twin reaches None — `sh1_audio_cutscene_active()` is 0 by then,
     * so the guarded wrapper below would no-op the restore away).
     * W182 rebase (the composition law, the #879 audit precedent): the
     * W178 keep-song law AND the W181 sticky song-change law BOTH fold
     * INTO the split — ownedBgm/sticky are the CALLER's verdicts (read
     * BEFORE its disarm at every surface; the ownership flag and the
     * sticky latch both survive the disarm until the next arm — the
     * post-disarm consults in the deferred poll read the same values:
     * the sticky-active verdict is stable across the disarm because the
     * disarm's sh1_bgm_stop is gated OFF when sticky is active, and
     * g_csOwnsBgm/g_csStickyBgm are only cleared at the next arm), so
     * the UpdateTrack class's deferred restore keeps the room song
     * alive and the NURSE1 sticky class keeps the handed-over track —
     * exactly like the guarded one. */
    if (g_audioRoomGlb[0]) {
        Glb g;
        if (glb_open(&g, g_audioRoomGlb)) {
            /* W234 (BUG 1): the persist-family consult — the walk's own
             * rows carried NO end stop row (the census verdict latched
             * at the arm; g_csPersistBgm survives the disarm like
             * g_csOwnsBgm). The engine's law for that family is the
             * SEAMLESS PERSIST: neither stop (the disarm stands down —
             * Bgm_Update(false) keeps the song sounding,
             * game_sys_states.c:143) NOR restart (the song's clock, the
             * layer and master state, all carry — the next room's own
             * Sd_BgmControl pass on the SAME target is the seamless
             * no-op, song_control.c:91-103). */
            int persist = sh1_audio_cutscene_persist_bgm();
            /* W178/W181 composition: the keep-form fires when the
             * sticky write latched (the song was HANDED to the map — the
             * NURSE1 class carries its own crossfaded song AND latches
             * the sticky write: both laws true at once, sticky wins) OR
             * the cutscene never owned a song (the UpdateTrack data-only
             * class — the room track played straight through) OR W234:
             * the persist family (owned, no sticky, no stop row); the
             * complement (owned && !sticky && !persist) is the plain
             * re-parse + restart of the map's own track. */
            if (sticky)
                /* W181: the keep-BGM re-parse — the VAB identity + the
                 * bed rows restore, the BGM teardown gated (the song
                 * never stopped; no re-decision, no restart) */
                sh1_audio_parse_keep_room_bgm(g.json);
            else if (!ownedBgm || persist)
                /* W178: the keep-song re-parse — the VAB identity + the
                 * bed rows restore, the BGM teardown stays gated (the
                 * song never stopped). W234: the persist family rides
                 * the SAME keep form — the room block's own bgm parse
                 * would restart the song from clock 0 under the ROOM's
                 * fresh-boot layerFlags (ER03FD's room row is the
                 * EMPTY-flags hard-mute form), i.e. restart-with-
                 * master-zero, the W226 measured silence-from-t~204
                 * class. */
                sh1_audio_parse_keep_song(g.json);
            else
                sh1_audio_parse(g.json);
            glb_close(&g);
            int bclass = (int)((g_bootWeatherBits >> 14) & 3u);
            sh1_audio_bed_start(bclass & 2 ? 1 : 0);
            /* W178/W181/W234: the restart only in the complement (owned
             * && !sticky && !persist) — the sticky target, the
             * never-stopped room track, and the persisting cutscene
             * song all keep playing (the engine never restarts the map
             * track at a cutscene end) */
            if (ownedBgm && !sticky && !persist) sh1_bgm_start();
        }
    }
    LOG_DBG("[audio] the room's own program restored%s\n",
            sticky ? " (the sticky song-change form: Bgm_SongChange's "
            "map-header write keeps the driver's track — W181)"
            : !ownedBgm ? " (the keep-song form: the map track played "
            "straight through — W178)" : "");
    if (sticky) sh1_audio_cutscene_sticky_clear();
}

static void cutscene_audio_room_restore(void) {
    /* W182 repair (the auditor's issue 1): the OWED bit consults the
     * guard. After the ended edge deferred the room re-parse (the W181-
     * S2 play-out form: the disarm ALREADY ran there, the poll owns
     * the delivery), `sh1_audio_cutscene_active()` is 0 — the guard's
     * old "no-ops when nothing is armed" form would no-op the OWED
     * restore away at every surface that runs while the cutscene
     * stands ended (a scrub-back whose re-arm FAILS — the !dmsPath /
     * no-block early paths, the Z-key disarm, the browse arm-refusal):
     * the cancelled restore left the room program DOWN until the next
     * successful arm. The owed bit (s_csRestorePending — the "room
     * program down" state) passes the guard instead; the verdict is
     * the ownership flag's own POST-disarm consult (g_csOwnsBgm
     * deliberately survives the disarm until the next arm — the exact
     * form sh1_audio.c's disarm comment designs for this restore), and
     * the disarm itself no-ops when nothing is armed. */
    int owed = s_csRestorePending;
    if (!sh1_audio_cutscene_active() && !owed) return;
    /* W178: the UpdateTrack keep-song form — when the armed program
     * carried no song of its own (the BgmCmd_UpdateTrack data-only
     * class), the ROOM song kept sounding through the whole cutscene
     * (the engine's unconditional Bgm_Update, game_sys_states.c:143)
     * and must NOT be re-parsed/restarted here: the map track plays
     * straight through the cutscene end with no restart. The verdict is
     * read BEFORE the disarm clears the armed flag (the ownership flag
     * itself survives until the next arm). */
    /* W181 (S3/BGM): THE STICKY SONG-CHANGE CONSULT — read BEFORE the
     * disarm (the latch survives it; consumed in the _now half). The
     * engine's law at the next Sd_BgmControl pass (song_control.c:46-89)
     * after a driver's Bgm_SongChange write (bgm_update.c:361-367):
     * Sd_BgmUpdate (:137-143) re-runs the map bgmEvent decision ONLY for
     * BgmCmd_UpdateTrack — the sticky value overrides the map's
     * per-room default (the room program's own track must NOT start) —
     * and Sd_ActiveBgmCheck (:91-103) sees the crossfaded target
     * already playing: the seamless no-op, the song keeps sounding
     * straight through the cutscene end. */
    int sticky = sh1_audio_cutscene_sticky_active();
    int ownedBgm = sh1_audio_cutscene_owned_bgm();
    if (owed) s_csRestorePending = 0;   /* the owed restore is delivered */
    sh1_audio_cutscene_disarm();
    cutscene_audio_room_restore_now(ownedBgm, sticky);
}

/* W108: the cutscene END — the driver's own exit (the map event machine's
 * terminal state: the border FadeOut at map3_s02_2.c:365 / map0_s00_2.c
 * :217 already rides the ended flag in the selfview tick; the AUDIO side
 * is the same law's Sd_SfxStop + SysState_Gameplay song return). Called
 * from sh1_playback_selfview.c on the ended EDGE (a scrub back re-arms
 * through sh1_cutscene_audio_rearm — the driver re-running its states
 * from the rewound timer).
 * W181-S2: THE PLAY-OUT. The engine ends a dialogue XA line by the
 * VBLANK AUTO-STOP ALONE — xaAudioLength = gSDXATable[idx].audioLength +
 * 32 (sd_call.c:935) against VSync(SyncMode_Count) - vSyncTimeSinceBoot
 * (sd_call.c:1732-1736, the stop task added at :1785-1796) — WALL CLOCK,
 * independent of sysState: a line fired near a cutscene's end keeps
 * streaming PAST the end, into gameplay (NURSE2's 4662 = 9.23 s fired
 * ~15 s into a ~20 s scene rides ~4 s past the END). The port's room
 * restore re-parses the room GLB (sh1_audio_parse -> sh1_audio_free —
 * the pool teardown), which CUT the in-flight line dead at this edge.
 * The engine's own reset paths wait for the stream first — warm_boot.c:
 * 102-123 spins `while (Sd_AudioStreamingCheck() != None)` before the
 * CD reset — so the restore now defers the same way: the cutscene's own
 * program (its loops + song — the disarm below, the W108 exit law's
 * first half) stops NOW, and the room re-parse waits until the port's
 * Sd_AudioStreamingCheck twin (sh1_audio_dialogue_xa_check — the W166
 * task-pool timeline: the fire, the stop walk, the load walk, the line's
 * own window, the auto-stop's walk) reports None. The per-frame poll
 * (sh1_cutscene_audio_restore_poll, called from the selfview's ended
 * block) completes it; a scrub back cancels (sh1_cutscene_audio_rearm).
 * The twin rides the walk's dt (sh1_audio_dialogue_xa_clock at the
 * sh1_dms_sem_walk top — it keeps ticking after `ended`), so a viewer
 * PAUSE at the edge freezes the play-out with the room's return — the
 * port's uniform pause semantics (documented). */
void sh1_cutscene_audio_end(void) {
    /* the W108 no-op form: nothing armed — the room's own program is
     * already live (the arm-refusal contract). */
    if (!sh1_audio_cutscene_active()) return;
    /* the W178 verdict read BEFORE the disarm (the W181-S2 composition:
     * the UpdateTrack class's song keeps sounding through the ended
     * edge — the disarm's sh1_bgm_stop stays gated on the ownership) */
    int ownedBgm = sh1_audio_cutscene_owned_bgm();
    int sticky = sh1_audio_cutscene_sticky_active();
    /* the exit law's first half runs NOW: the cutscene's own SFX loops +
     * song stop (the engine's SysState_Gameplay Sd_SfxStop family —
     * map0_s00_2.c:1176 func_800DBE00 / :1249); the XA dialogue line is
     * NOT the loop family — its end is the vblank auto-stop's alone. */
    sh1_audio_cutscene_disarm();
    if (sh1_audio_dialogue_xa_check() != SH1_XA_CHK_NONE) {
        s_csRestorePending = 1;
        LOG_DBG("[audio] the cutscene ended mid-line — the room restore "
               "defers until the XA stream expires (the play-out law, "
               "sd_call.c:1732-1796; the engine's own wait form, "
               "warm_boot.c:102-123)\n");
        return;
    }
    s_csRestorePending = 0;
    cutscene_audio_room_restore_now(ownedBgm, sticky);
}

/* W181-S2: the deferred restore's per-frame poll — called from the
 * selfview's ended block (every frame while the cutscene stands ended,
 * unpaused: the walk keeps ticking the XA clock there). Completes the
 * room program's return once the stream twin reaches None (the line's
 * whole window: load walk + own duration + the auto-stop walk). */
void sh1_cutscene_audio_restore_poll(void) {
    if (!s_csRestorePending) return;
    if (sh1_audio_dialogue_xa_check() != SH1_XA_CHK_NONE) return;
    s_csRestorePending = 0;
    /* the UNguarded form — the disarm already ran at the ended edge;
     * the verdict is the flag's own POST-disarm consult (g_csOwnsBgm
     * deliberately survives the disarm until the next arm — the exact
     * form sh1_audio.c's disarm comment designs for this restore) */
    cutscene_audio_room_restore_now(sh1_audio_cutscene_owned_bgm(),
                                     sh1_audio_cutscene_sticky_active());
    LOG_DBG("[audio] the XA stream expired past the cutscene's end — the "
           "room's own program restored (the play-out law complete)\n");
}

/* W108: the scrub-back re-arm — the rewound cutscene re-runs its driver
 * from timer 0 (the fresh-session arm form: the map driver's re-run of
 * EventState_Initialize, the Sd_SfxPlay(Sfx_Unk1361) at map0_s00_2.c:116
 * fires AGAIN on the replay). Re-reads the room GLB's block + arms the
 * named program; a refusal (no block / no GLB) restores the room program
 * (the arm-failure contract). */
void sh1_cutscene_audio_rearm(const char *dmsPath) {
    /* W181-S2: the cutscene RESUMES — the pending room restore dies with
     * the ended state (the re-arm below re-arms the program; a leftover
     * pending restore would re-parse the room MID-cutscene).
     * W182 repair (the auditor's issue 1): the pending bit no longer
     * dies at the ENTRY. A re-arm that FAILS (the !dmsPath early path,
     * the no-block refusal) must DELIVER the owed restore — the ended-
     * edge disarm already ran, so the room program is DOWN and the
     * guard below passes on the owed bit and restores the room NOW
     * (the arm-failure contract, not the "room program down until the
     * next successful arm" corner). A re-arm that SUCCEEDS clears the
     * bit HERE: the new program owns the audio, nothing is owed. */
    if (!dmsPath || !dmsPath[0] || !g_audioRoomGlb[0]) {
        cutscene_audio_room_restore();
        return;
    }
    Glb g;
    if (!glb_open(&g, g_audioRoomGlb)) {
        cutscene_audio_room_restore();
        return;
    }
    const JValue *aud = sh1_audio_node(g.json);
    int armed = sh1_audio_cutscene_arm(aud, g.json, dmsPath);
    glb_close(&g);
    if (armed) {
        s_csRestorePending = 0;   /* W182: the success owns the audio */
        LOG_DBG("[audio] cutscene program re-armed: %s (the replay's own "
               "EventState_Initialize law)\n", dmsPath);
    } else
        cutscene_audio_room_restore();
}

static void sh1_cutscene_dir_of(char *out, size_t cap, const char *glbPath) {
    snprintf(out, cap, "%s", glbPath && glbPath[0] ? glbPath : ".");
    char *slash = strrchr(out, '/');
    #ifdef _WIN32
    { char *bs = strrchr(out, '\\'); if (bs && (!slash || bs > slash)) slash = bs; }
    #endif
    if (slash) *slash = 0;
    else snprintf(out, cap, ".");
}

/* W110 (the owner's embed law): the chara GLBs' XA VOICELINE registration —
 * walk one chara GLB's extras (scenes[0].extras.chara.voices[]) and hand
 * every line's WAV payload to the audio program (sh1_audio_xa_register).
 * The payload's wav44 (the SwanStation ResampleXAADPCM output-stage form —
 * the byte stream the drive hands the SPU serial input) is preferred; the
 * native 37800 Hz wav rides as the fallback.  The cutscene's events rows
 * (the room GLB's audio.cutscenes[NAME].events[] — the decomp-traced
 * SD_Call sites with their DMS-timeline `at` seconds) match the sfxId at
 * the resolve and fire the line at the engine's own cutscene time. */
static void cutscene_xa_voices_register(const char *glbPath) {
    Glb g;
    if (!glb_open(&g, glbPath)) return;
    const JValue *scenes = jarr(g.json, "scenes");
    const JValue *sceneDef = jat(scenes, jint(g.json, "scene", 0));
    const JValue *chInfo = jget(jget(sceneDef, "extras"), "chara");
    const JValue *voices = jarr(chInfo, "voices");
    int n = jcount(voices);
    /* W143 (the owner's log prune): ONE aggregate line per GLB — the
     * per-row form was 617 boot lines of pure spam.  The per-row detail
     * (sfxId/sfxEnum/speaker/duration per line) rides --verbose only;
     * failures (a row whose payload exists but failed to register) are
     * ALWAYS loud — they are real bugs, not prose. */
    int reg = 0, rawXa = 0, wav44 = 0, failed = 0, dataOnly = 0;
    for (int i = 0; i < n; i++) {
        const JValue *v = jat(voices, i);
        if (!v || v->type != JV_OBJ) continue;
        const JValue *p = jget(v, "payload");
        if (!p || p->type != JV_OBJ) { dataOnly++; continue; }  /* the data-only line */
        const char *b64 = jstr(p, "wav44", NULL);
        if (!b64) b64 = jstr(p, "wav", NULL);
        /* W124-B4: the raw-xa-only form — the b4-corpus rows carry the
         * byte-exact XA sound-group payload (the PS1-faithful form; the
         * C-side SwanStation decode registers it exactly like the wav44
         * rows). */
        const char *xab64 = NULL;
        if (!b64 || !b64[0]) {
            xab64 = jstr(p, "xaBytes", NULL);
            if (!xab64 || !xab64[0]) { dataOnly++; continue; }
        }
        int sfxId = jint(v, "sfxId", 0);
        if (sfxId <= 0) continue;
        int ok = 0;
        if (xab64)
            ok = sh1_audio_xa_register_raw(sfxId, xab64);
        else
            ok = sh1_audio_xa_register(sfxId, b64);
        if (ok) {
            sh1_audio_xa_set_length(sfxId, jint(v, "engineTicks", 0));
            reg++;
            if (xab64) rawXa++; else wav44++;
            if (g_verbose)
                printf("[audio] chara voiceline registered from %s: sfxId %d "
                       "(%s, %s, %.1f s)%s\n", glbPath, sfxId,
                       jstr(v, "sfxEnum", "?"), jstr(v, "speaker", "?"),
                       jnum(v, "durationSec", 0.0),
                       xab64 ? " [the raw-xa form]" : "");
        } else {
            failed++;
            /* a real registration failure — loud even without -v */
            LOG_ERR("[audio] voiceline REGISTER FAILED from %s: sfxId %d "
                   "(%s, %s)\n", glbPath, sfxId,
                   jstr(v, "sfxEnum", "?"), jstr(v, "speaker", "?"));
        }
    }
    LOG_DBG("[audio] chara voices: %s — %d/%d rows registered"
           " (%d raw-xa, %d wav44, %d data-only)%s\n",
           glbPath, reg, n, rawXa, wav44, dataOnly,
           failed ? " — FAILED REGISTRATIONS ABOVE" : "");
    glb_close(&g);
}

/* W110: the --audio-dump cutscene clock — the DMS player advances at the
 * dump's device cadence (the same sh1_dms_player_step law the live
 * playback's playback_step runs, sh1_playback_selfview.c:209) and the
 * cutscene audio rows (the bed `at` rows + the XA voicelines) fire on ITS
 * timeline (sh1_audio_cutscene_tick — the timerQ12/4096 DMS seconds).
 * W128-C: THE ENGINE'S OWN TICK CADENCE — the game loop is the vblank
 * counter (game_main.c:127-136,292), NEVER the audio chunk rate: the
 * dump's per-1024-sample callback (1024/44100 s = 43.06 Hz) fed the
 * player a NON-ENGINE dt — every steptrace line stood for 1/43 s. The
 * hook ACCUMULATES the audio time and dispatches the walk at the
 * engine's own cadence (the game-time stays wall-exact; the tick count
 * becomes the engine's own — the E2E clock gate's per-line DT
 * arithmetic rides it).
 * W181: THE PER-STEP CADENCE WALK — the flat nominal (W155's 68-Q12
 * 60.24 Hz walk) is retired on this path: the tick dt is the MEASURED
 * per-driver, per-step grid fed through the engine's OWN ladder
 * (sh1_dms_cutscene_step_dt — the W180 S1 census, tools/
 * driver_cadence.json: per step, dt = ladder(round(mean vb/tick)),
 * 1.21-4.00 vb across the 46-driver corpus). A tick fires per the
 * CURRENT step's dt; the walk advances the step inside the tick
 * (exactly the engine's in-body SysWork_StateStepIncrement), so the
 * NEXT iteration consumes the NEW step's dt. The catch-up law is
 * unchanged: the accumulator loop keeps firing whole ticks while the
 * device time holds them (a hiccuped chunk fires N ticks, one per
 * elapsed step — the engine runs the same N MainLoop iterations).
 * (The W155 comment's GameState_MapEvent interval=1 cite was the
 * dead-state premise — no Game_StateSetNext(GameState_MapEvent) site
 * exists in the decomp; the real path is InGame +
 * SysState_EventCallback, game_sys_states.c:805-813.) */
static void dump_cs_tick(double dt, void *ctx) {
    (void)ctx;
    static double s_tickAcc = 0.0;     /* the engine-tick accumulator */
    if (!g_cutPlayer.dms.buf) {
        s_tickAcc = 0.0;
        return;
    }
    s_tickAcc += dt;
    for (;;) {
        /* W181: the tick dt = the step the tick STARTS in (the walk's
         * own semStep at the walk-call top), measured per driver and
         * per step on the ORIGINAL code, through the engine's own
         * ladder — the #872 §4 mapping rule. The dt-integrated laws
         * (the timer advance, the fades, the border) stay wall-exact
         * by construction (the profile dt IS the engine's own dt
         * series in the mean); the tick-COUNT-keyed laws (the message
         * text rollout, the one-advance-per-tick gates, the XA task
         * walk) move to each driver's true grid. */
        const double tickDt = sh1_dms_cutscene_step_dt(&g_cutPlayer);
        if (s_tickAcc < tickDt) break;   /* the held tick (no partial ticks) */
        sh1_perf_enter(SH1_PERF_DMS_STEP); /* W128-F: the dump-path walk */
        sh1_dms_player_step(&g_cutPlayer, tickDt);
        sh1_perf_exit();
        /* W181 (S3/BGM): THE ENDED EDGE — the W108 audio-end law rides
         * the SAME ended flag on EVERY surface that ticks the walk
         * (sh1_playback_selfview.c:754-783 fires it on the live path;
         * the dump path ticked the walk WITHOUT it, so a dump that ran
         * past the cutscene's end carried the cutscene program sounding
         * FOREVER instead of the engine's room return — the SysState_
         * Gameplay restore. The once-per-edge latch mirrors the
         * selfview's s_csAudioEnded; the dump never scrubs back, so no
         * re-arm branch is needed here). */
        if (g_cutPlayer.ended) {
            static int s_dumpEnded = 0;
            if (!s_dumpEnded) {
                s_dumpEnded = 1;
                sh1_cutscene_audio_end();
            }
            /* W183 (the songchange-restore regression, #875's ended-edge
             * composition): the W181-S2 PLAY-OUT POLL — the selfview's
             * ended block runs it EVERY frame while the cutscene stands
             * ended (sh1_playback_selfview.c:773 — "the walk keeps
             * ticking the XA clock there"; the deferred room restore
             * completes once the dialogue stream twin reaches None, the
             * engine's own wait form — the vblank auto-stop is
             * sysState-independent, sd_call.c:1732-1796; warm_boot.c:
             * 102-123). The dump path ended-mid-line set
             * s_csRestorePending at the edge but NEVER POLLED: the
             * restore never delivered for the rest of the dump — the
             * room program stayed down (the sticky song-change class
             * never re-parsed; bgm_songchange_test's "the restore's
             * sticky form (the ended edge)" FAILed on every tree since
             * 41819dc3, bisected green at 0c441579). The dump loop
             * advances the audio clock every chunk (the same device
             * cadence the XA stream expires on), so the per-tick poll
             * here is the selfview's law verbatim. */
            sh1_cutscene_audio_restore_poll();
        }
        /* W137 (the #614 merge interaction): the engine's frame order
         * runs the chara update (the Anim_Timestep playback, npc_main/
         * map0_s00_2.c:226-233) on the SAME tick as the driver walk —
         * the live loop's own pair (sh1_playback_selfview.c:660/:892:
         * sh1_dms_player_step THEN sh1_chara_tick).  The dump path
         * ticked ONLY the walk: the W137 NPC-animation awaits (the
         * fixed inverted strncmp — events_util.c:116-133) query the
         * playback state this tick advances, so a dump without it
         * stalls the walk at the first playtoend await forever (the
         * LAST3 4702 gate's regression: step 10's NPC1 state-21 end
         * never arrived).  The await reads what this tick wrote. */
        sh1_cutscene_anim_script_tick(&g_cutPlayer);   /* W137 */
        sh1_perf_enter(SH1_PERF_CHARA_TICK);   /* W128-F */
        sh1_chara_tick(tickDt, &g_cutPlayer);
        sh1_perf_exit();
        sh1_perf_enter(SH1_PERF_CS_AUDIO);   /* W128-F */
        sh1_audio_cutscene_tick((double)g_cutPlayer.timerQ12 / 4096.0);
        sh1_perf_exit();
        /* W155: THE FADE + BORDER MACHINES — the engine runs them in the
         * SAME MainLoop iteration (Screen_CutsceneCameraStateUpdate
         * game_sys_states.c:142 — the border update may OVERRIDE the
         * projection the driver's feed wrote; Screen_FadeUpdate
         * game_main.c:210). The dump path never ticked either: the
         * walk's fade-completion gate (sh1_dms.c's Screen_IsFadeNone
         * poll — the LAST12 fn1 case-2 hold at timer=112) could NEVER
         * pass, freezing the whole ending chain — the reproducible
         * "the majority of the end of the cutscene doesn't play" (the
         * LAST5 god-birth tail never reached in the E2E dump mode; the
         * live window path walked it because ITS frame loop ticks the
         * pair, sh1_playback_selfview.c:731-732). ONE tick each, the
         * engine's own per-iteration cadence, at this tick's dt. */
        {
            int32_t dtQ12 = (int32_t)(tickDt * 4096.0);   /* the ladder rung (68/136/204/273), truncated like the engine's g_DeltaTime */
            sh1_cutscene_border_tick(dtQ12);
            sh1_screen_fade_tick(dtQ12, 0);   /* Fs_QueueGetLength() = 0: nothing loads in the PoC */
            /* W215 (glassvis): THE GLASS FAMILY'S DUMP TICK — the W178
             * C.2 gap closed: the dump path never ticked the glass at
             * all (no fire/smoke/blood twin exists either — the glass
             * is the family's FIRST dump tick). The module's headless
             * instance (bound to the armed hold's overlay — the rows'
             * own binding) consumes the walk's pending break rows at
             * the head (the engine's driver-then-family order) and
             * advances one 30 Hz family tick; the 4-vblank rung (dtQ12
             * 273) takes the stall form exactly like the live path's
             * stall frame. No armed glass rows (the module's hold
             * unset) = the no-op. */
            sh1_glass_cutscene_dump_tick(dtQ12 > 200);
        }
        s_tickAcc -= tickDt;
    }
}

/* W95-P4b: the DMS NAME resolution — the --cutscene file search paths,
 * the ANM sibling's own candidate set (sh1_anm.c: the {input/anim, input,
 * the GLB's dir} probes): the raw arg first (a direct open — every        */
/* existing --cutscene path argument behaves exactly as before), then the */
/* candidates. Returns 1 with the resolved path in out; 0 = not found.    */
static int sh1_cutscene_name_resolve(char *out, size_t cap,
                                     const char *name, const char *glbDir) {
    if (!name || !name[0]) return 0;
    /* the bounded-name contract: the CLI's own 512-char arg bound (the
     * memcpy joins below carry the checks explicitly — no format math) */
    size_t nl = strlen(name);
    if (nl > 512) return 0;
    FILE *f = fopen(name, "rb");
    if (f) { fclose(f); snprintf(out, cap, "%s", name); return 1; }
    /* W97: the game-name forms — the user types the CUTSCENE's own name
     * ("OPEN", "amuse1"): try the .DMS-suffixed, the upper-cased
     * .DMS-suffixed, then the raw (the staged corpus files are ALL-CAPS
     * .DMS; the raw-name dir listing stays the first-class path). */
    char forms[3][600];
    int nf = 0;
    {
        char *d = forms[nf++];
        if (nl + 4 >= sizeof(forms[0])) return 0;
        memcpy(d, name, nl);
        memcpy(d + nl, ".DMS", 5);
    }
    {
        char up[600];
        size_t n = 0;
        for (; name[n] && n < sizeof(up) - 5; n++)
            up[n] = (name[n] >= 'a' && name[n] <= 'z') ? (char)(name[n] - 32) : name[n];
        up[n] = 0;
        char *d = forms[nf++];
        memcpy(d, up, n);
        memcpy(d + n, ".DMS", 5);
        /* B4-F8: the bare UPPER-CASED name (the exact staged-file form
         * for a lowercase-with-extension input like "open.dms" — the old
         * 3-form list probed open.dms/open.dms.DMS/OPEN.DMS.DMS and
         * missed the file on case-sensitive filesystems) */
        char *b = forms[nf++];
        memcpy(b, up, n + 1);
    }
    const char *cands[3] = { "input/anim", "input",
                             glbDir[0] ? glbDir : "." };
    char cand[1300];
    for (int c = 0; c < 3; c++) {
        size_t dl = strlen(cands[c]);
        if (dl > 512) continue;
        /* cand = cands[c] + "/" + form (name or a .DMS form); the LAST
         * slot is the NULL sentinel the walk below terminates on */
        const char *tries[5] = { name, forms[0], forms[1], forms[2], NULL };
        for (int ti = 0; tries[ti]; ti++) {
            size_t tl = strlen(tries[ti]);
            if (dl + 1 + tl >= sizeof(cand)) continue;
            memcpy(cand, cands[c], dl);
            cand[dl] = '/';
            memcpy(cand + dl + 1, tries[ti], tl + 1);
            FILE *g = fopen(cand, "rb");
            if (g) {
                fclose(g);
                size_t cl = strlen(cand);
                if (cl >= cap) return 0;
                memcpy(out, cand, cl + 1);
                return 1;
            }
        }
    }
    return 0;
}

/* the ONE arm sequence — the --cutscene boot block's own (factored        */
/* verbatim at W95-P4b; the boot block, the Z key, the browser Enter and  */
/* --cutscene-mode ALL land here, so the armed state is identical by       */
/* construction: the player init at the session's rate, the letterbox +   */
/* fade-in (the map driver's case-0 sequence), the camera override).     */
static char g_cutArmPath[600];   /* the armed file (a scene may swap to
                                  * another one: AMUSE2 -> AMUSE2B) */
static void cutscene_arm_loaded(CamOverrideFixed *ovr, double rate,
                                int dynamics, const char *dmsPath) {
    if (dmsPath != g_cutArmPath)
        snprintf(g_cutArmPath, sizeof(g_cutArmPath), "%s",
                 dmsPath ? dmsPath : "");
    /* the disarm restore is captured on the FIRST arm only (a browser    */
    /* re-arm mid-cutscene keeps the original pre-arm camera)             */
    if (!ovr->cut) {
        g_cutPrevUseFixed = ovr->useFixed;
        g_cutPrevEye    = ovr->eye;
        g_cutPrevTarget = ovr->target;
        g_cutPrevFovDeg = ovr->fovDeg;
        g_cutPrevPoseValid = 1;
    }
    /* B4-F4: a RE-ARM must first restore the boot light — the previous
     * cutscene's LIGH/L_IN stream must not leak into the new one's
     * snapshot (the new file's own LIGH re-drives the carrier from the
     * TRUE boot resolution, not the stale scripted beam) */
    sh1_cutscene_light_restore();
    sh1_dms_player_init(&g_cutPlayer, rate);
    sh1_dms_driver_attach(&g_cutPlayer);
    sh1_cutscene_ui_reset();
    sh1_cutscene_anim_script_reset();
    /* W99 (mapmsg): the FONT16 atlas for the driver messages (the engine
     * loads FILE_TIM_FONT16_TIM at boot, fs_queue.c:643-681; the PoC
     * loads lazily at the FIRST cutscene arm, once — the loader is
     * idempotent + a missing TIM is the graceful no-text warning the
     * glyph module itself reports once). Searched beside the DMS's own
     * dir (the rip's ANIM/1ST folders) and the standard input roots. */
    {
        static int s_font16Tried = 0;
        if (!s_font16Tried) {
            s_font16Tried = 1;
            char cand[512];
            /* V48 (D-F2): the array was dir[4] with NULL at [3] — the
             * dir[3] = dmsDir assignment OVERWROTE the sentinel, so when
             * all 4 candidates failed the search loop read dir[4]... past
             * the 32-byte array (ASAN stack-buffer-overflow READ, the
             * uncontrolled stack scan -> SEGV rc=139 — the TRUE root
             * cause of the CI v33.197 RUN_CUTSCENE crash; staging
             * FONT16.TIM only cured it by the early ok=1 exit). The 5th
             * slot keeps the NULL sentinel alive after the assignment. */
            const char *dir[5] = { "input/anim", "input", ".", NULL, NULL };
            char dmsDir[512] = ".";
            if (g_cutPlayer.dms.path[0]) {
                snprintf(dmsDir, sizeof(dmsDir), "%s", g_cutPlayer.dms.path);
                char *slash = strrchr(dmsDir, '/');
                /* V51 B-F4: the W108 both-separator companion */
#ifdef _WIN32
                { char *bs = strrchr(dmsDir, '\\'); if (bs && (!slash || bs > slash)) slash = bs; }
#endif
                if (slash) *slash = 0; else snprintf(dmsDir, sizeof(dmsDir), ".");
            }
            dir[3] = dmsDir;
            int ok = 0;
            for (int i = 0; dir[i] && !ok; i++) {
                snprintf(cand, sizeof(cand), "%s/FONT16.TIM", dir[i]);
                ok = (sh1_glyph_font16_load(cand) == 0);
            }
            LOG_DBG("[cutscene] FONT16.TIM %s (the map messages %s)\n",
                   ok ? "loaded" : "not found",
                   ok ? "render" : "skip the glyph pass (timing exact)");
        }
    }
    /* W134-A6/D2 — the PER-CUTSCENE LETTERBOX CLASS boot (replaces the
     * unconditional map0_s00 form): the drivers arm three different entry
     * presentations (the VERIFIED decomp sweep, tools/gen_cutscene_border_
     * tab.py -> src/sh1_cutscene_border_tab.h — the A5 open-Q1 per-driver
     * walk, flag writes matched in BOTH idioms: symbolic
     * `|= SysFlag_CutsceneActive` and the raw bit `|= 1 << 3`, the same
     * flag, game.h:78):
     *   - ForceShow + the flag (the map0_s00 case-0 form, map0_s00_2.c:
     *     111-114 — 35/44 DMS files incl. the finale chain, whose handoffs
     *     re-arm it: map7_s03_3.c:5301-5303): bars snap on, the flag
     *     suppresses the border zoom, the DMS projection stands; the
     *     black-fade boot chain below is the family's own form
     *     (Screen_FadeTimestepReset + the load-gap park tick + step 2's
     *     Event_ScreenFadeCmd(Start, fadeOut=false, Black, Q12(3.0)) —
     *     map0_s00_2.c:112/:116-131 verbatim).
     *   - FadeInStart + the flag (the type-3 entry fade, events_util.c:
     *     249-254 — CAFE2/LOCKER/PARK/UFO1-5; PARK's own case-0 is the
     *     map6_s04_2.c:1968-1971 pair: ForceShow+flag, then a type-2
     *     re-arm): the bars FADE IN over 1 s; no screen fade is started
     *     (the border ramp IS the entry).
     *   - NONE (NURSE2 — no CutsceneBorder arm, no flag anywhere in the
     *     driver, func_800D7A60; its entry is the black reveal
     *     Event_ScreenFadeCmd(Start, false, 0, Q12(0.0)),
     *     map7_s01_2.c:429): no bars at all.
     * The flag VERDICT of the sweep: 43/44 letterboxed entries SET the
     * flag — HIDDEN1's raw-bit `g_SysWork.sysFlags |= 1 << 3` sits right
     * next to its ForceShow (map7_s02_2.c:1836-1837), so the A5 "31
     * ScreenBorders sites + bare ForceShow sites run the zoom" census
     * resolves (per-driver) to room-entry fades + non-DMS scripted
     * cutscenes, NOT DMS entries. The no-flag zoom law (cutscene_border.c:
     * 179-182) stays WIRED anyway (the class flag + the W134-A6/D1
     * consumer): a no-flag row — or a mid-cutscene flag clear — renders
     * at 224+(377-224)*shade exactly where the engine's does. */
    sh1_cutscene_presentation_boot(dmsPath);
    if (ovr->useFixed)
        LOG_INFO("note: --cutscene overrides --cam/--fixcam\n");
    ovr->cutDynamics = dynamics;
    ovr->useFixed = 1;
    ovr->cut = &g_cutPlayer;
    /* W134-A6/D1 — the boot frame's projection carrier: the driver's own
     * first DMS-feed tick (vcChangeProjectionValue(Dms_CameraTargetsGet(
     * ...)) at timer 0, map0_s00_2.c:230) writes vc_work.geom_screen_dist
     * BEFORE the border tick can override it. The PoC's first output
     * frame renders BEFORE the first playback_step tick, so the arm
     * writes the row-0 sample here — the pre-tick frame carries the DMS
     * projection (the border's zoom lands at the first real tick,
     * exactly like the engine's first Screen_CutsceneCameraStateUpdate
     * pass) and the render path's live read (sh1_preview.c) has a valid
     * carrier instead of a stale/zero one.
     * W194-B: the sample rides the driver's OWN entry timer state (the
     * engine's first post-tick carrier is the DMS sample ONLY when the
     * driver's case 0 turns the timer on — the feed gate
     * `g_Cutscene_Timer >= Q12(0.0f)` (map0_s00_2.c:227) is closed
     * through every NO_VALUE entry: GARAGE1 map5_s03_2.c:332, KITCHEN1
     * map7_s02_2.c:1458, LOOKAR map6_s04_2.c:3298, UFO1-5, and the
     * no-row drivers' load wait — the global's own init is NO_VALUE,
     * map2_s01_2.c:176; the old unconditional row-0 plant rendered the
     * whole DMS-off window at the DMS row-0 fov where the engine holds
     * the standing SCREEN_GEOM_DIST 224). CAFE2's entry turns the timer
     * on at Q12(26.0) (map0_s01_events.c:599) — the boot frame samples
     * THERE, exactly the engine's first feed tick. W201: HSPTL3's entry
     * is ON at 0 too (the case-0 bare `g_Cutscene_Timer = 0;` write,
     * map3_s04_2.c:304 — the raw q19_12 the extractor's timerSetBare
     * form carries; previously mis-classed as a no-row entry). */
    {
        int32_t bootTimerQ12 = 0;
        int entryOn = sh1_dms_entry_timer_probe(&g_cutPlayer, &bootTimerQ12);
        if (entryOn) {
            int32_t bootPos[3], bootLook[3];
            int32_t bootProj = dms_camera_targets_get(bootPos, bootLook,
                                                      bootTimerQ12,
                                                      &g_cutPlayer.dms);
            sh1_vcam_change_projection_value(bootProj);
            LOG_DBG("[cutscene] boot projection: the entry timer is ON (the "
                    "step-0 value %.3f) — the carrier starts at the DMS "
                    "sample %d (fov %.4f deg)\n",
                    (double)bootTimerQ12 / 4096.0, bootProj,
                    sh1_vcam_cutscene_projection_fov());
        } else {
            /* the DMS-off entry: the carrier holds the engine's standing
             * SCREEN_GEOM_DIST (the pre-cutscene value the engine renders
             * the whole off window with; gsScreenHeight, data.h:49) */
            sh1_vcam_change_projection_value(224);
            LOG_DBG("[cutscene] boot projection: the entry timer is NO_VALUE "
                    "(the DMS-off window) — the carrier starts at the "
                    "standing 224 (fov 53.1301 deg), the engine's own "
                    "pre-cutscene hold\n");
        }
        ovr->fovDeg = sh1_vcam_cutscene_projection_fov();
    }
    /* W106: the cutscene's OWN audio program (extras.SH1X.audio.
     * cutscenes[NAME]) — the ACTIVE overlay's song + the driver's SFX
     * timeline, swapped in at the arm (the map0_s00 case-0 form: the
     * Sd_SfxPlay(Sfx_Unk1361...) rides the FIRST cutscene frame, the
     * song under it is the boot map's own). The audio node is re-read
     * from the booted GLB (the JSON is freed after the scene load); a
     * GLB without the block stays silent (the graceful no-op). */
    if (dmsPath && dmsPath[0] && g_audioRoomGlb[0]) {
        Glb g;
        if (glb_open(&g, g_audioRoomGlb)) {
            const JValue *aud = sh1_audio_node(g.json);
            int armed = sh1_audio_cutscene_arm(aud, g.json, dmsPath);
            glb_close(&g);
            if (armed)
                LOG_INFO("[audio] cutscene program armed: %s "
                       "(the overlay song + the driver SFX timeline)\n",
                       dmsPath);
            else {
                /* W107: the arm refusal was SILENT — a pre-W106 corpus GLB
                 * (no SH1X.audio.cutscenes block) is indistinguishable at
                 * the console from "the player is broken", exactly the
                 * owner's bisection dilemma. The W105 discipline: data
                 * failures are loud. */
                LOG_ERR("[audio] NO cutscene program for %s — this "
                        "GLB carries no SH1X.audio.cutscenes block (a "
                        "pre-v33.216 corpus?); the cutscene plays with the "
                        "ROOM program only\n", dmsPath);
                /* W108: the refusal MUST ALSO DELIVER the printed contract
                 * — "the cutscene plays with the ROOM program only". The
                 * old form left the PREVIOUS cutscene's program sounding
                 * (the early return in sh1_audio_cutscene_arm stops
                 * nothing), so browsing OPEN -> a block-less cutscene kept
                 * the OPENING's bed loop + Track3 running through the next
                 * scene: the owner's "two related audio tracks together,
                 * one used in the NEXT cutscene". The engine's law at a
                 * driver switch with no new program is the SysState
                 * Gameplay return (the same restore the disarm runs). */
                cutscene_audio_room_restore();
            }
        } else {
            LOG_ERR("[audio] the cutscene arm re-read of %s failed "
                    "(glb_open) — the room program stands\n",
                    g_audioRoomGlb);
        }
    }
    LOG_INFO("cutscene: camera track active, rate %.6g playback frames / s "
            "(total %.2f s wall)%s%s\n", rate,
            sh1_dms_player_wall_total(&g_cutPlayer),
            g_cutPlayer.driver ? " [driver script: the per-step rates]" :
            (g_cutPlayer.tabIdx >= 0 ? " [table schedule: the file's own "
            "decomp-proven rates]" : ""),
            dynamics ? ", dynamics (the real vcExecCamera, warp every "
            "tick)" : "");
}

/* W137: put the player back at the start of the armed cutscene — the clock
 * AND the driver's walk (its step, message, gates), on the armed file. */
static void cutscene_rewind(void) {
    Sh1Dms d;
    memset(&d, 0, sizeof(d));
    if (strcmp(g_cutPlayer.dms.path, g_cutArmPath) && g_cutArmPath[0] &&
        sh1_dms_load(&d, g_cutArmPath)) {
        sh1_dms_free(&g_cutPlayer.dms);
        g_cutPlayer.dms = d;
        if (g_anmInstCount > 0)
            sh1_chara_bind_dms(&g_cutPlayer.dms);
    }
    int32_t scale = g_cutPlayer.rateScaleQ12;   /* the UP/DOWN choice stays */
    sh1_dms_player_init(&g_cutPlayer, g_cutPlayer.rateQ12 > 0
                        ? (double)g_cutPlayer.rateQ12 / 4096.0 : 1.0);
    g_cutPlayer.rateScaleQ12 = scale;
    sh1_dms_driver_attach(&g_cutPlayer);
    /* W197-XABOOT: the dialogue XA drive returns to its STANDING BOOT
     * form with the walk — every caller of cutscene_rewind is a
     * fresh-session re-entry (the K_R restart's W137 "restart ==
     * fresh-session" contract; the multi-shot loop's V47 "shot i must
     * match a fresh --shot run"), and the walk's msg holds ride the
     * drive state: a replay that carries the previous run's last-line
     * serial volume (the load walk's Initialize write, sd_call.c:900-
     * 901) or its still-streaming clock holds its first pages LONGER
     * than the fresh boot (measured: HSPTL2's replay +4 ticks at step
     * 4's msg-15 page — the carried-84 stop walk vs the zeroed boot's;
     * cutscene_restart_test's HSPTL2 row, first=71). SD_Init's own XA
     * block (sd_call.c:306-380) is the form — volumeXa = 84 (:374). */
    sh1_audio_dialogue_xa_boot_form();
}

/* the runtime arm (the Z key / the browser rows): load the file into the
 * singleton player (freeing any prior), pair the DMS chara records when
 * actors are live (the --chara boot block's own call), then the ONE arm
 * above. The rate carries the session's own (the boot --cutscene-rate or
 * the UP/DOWN runtime choice; 1.0 before the first arm). A failed load is
 * the graceful no-op (a warning, the session keeps its camera).          */
static int live_cutscene_arm(LiveApp *A, const char *path, const char *name) {
    if (!path || !path[0]) return 0;
    /* B1-F1/B4-F1: load into a SCRATCH first and swap only on success —
     * a failed runtime re-arm used to free+zero the LIVE file and return
     * with `ovr->cut` still armed, so the very next tick dereferenced
     * the zeroed DMS (keyframeCount 0 -> the -1 clamp -> a wild read).
     * The scratch form keeps the CURRENT cutscene intact on refusal. */
    Sh1Dms dtmp;
    memset(&dtmp, 0, sizeof(dtmp));
    if (!sh1_dms_load(&dtmp, path)) {
        LOG_WARN("[cutscene] %s: not playable (the load refused) — keeping "
               "the current cutscene/camera\n", name);
        return 0;
    }
    if (g_cutPlayer.dms.buf)
        sh1_dms_free(&g_cutPlayer.dms);
    g_cutPlayer.dms = dtmp;
    if (g_anmInstCount > 0)
        sh1_chara_bind_dms(&g_cutPlayer.dms);
    double rate = g_cutPlayer.rateQ12 > 0
        ? (double)g_cutPlayer.rateQ12 / 4096.0 : 1.0;
    cutscene_arm_loaded(&A->ovr, rate, A->ovr.cutDynamics, path);
    /* W179 (AQRM fire audit): the runtime re-arm's fire hold — the same
     * MAP4_S01 law the boot arm applies (sh1_main.c's fire-init block):
     * the room has no fire outside the driver's own lit, so the standing
     * fire the live session booted is re-booted OFF (every slot FREE)
     * for the armed session; the walk's fireStart/fireKill rows own it
     * from here. A disarm leaves the family as the walk killed it (the
     * engine's post-cutscene state: the active flag stands, nothing
     * burns). */
    if (A->sc && A->sc->sh1x.fireOverlay == 2) {
        sh1_fire_cutscene_hold();
        fire_reset(&A->fire);
    }
    /* W197 (vfxwire): the runtime re-arm's smoke hold — the same
     * MAP6_S04 law the boot arm applies (sh1_main.c's smoke-init
     * block): the room has no smoke outside the AMUSE1 driver's own
     * lit, so the standing column the live session booted is re-booted
     * OFF (every slot FREE) for the armed session; the walk's
     * smokeStage rows own it from here. A disarm leaves the family as
     * the walk killed it (the engine's post-cutscene state: the
     * D_800C4414 bit stays clear, nothing smokes). */
    if (A->sc && A->sc->sh1x.smokeOverlay == 1) {
        sh1_smoke_cutscene_hold();
        smoke_reset(&A->smoke);
    }
    /* W215 (glassvis): the runtime re-arm's glass hold — the same law
     * the boot arm applies (the fire family's W179 discipline): while
     * ANY cutscene is armed in a glass room the room-stand-in fixed
     * tick stands down and the walk's glassBreak rows own the break
     * (the engine fires sharedFunc_800CCB8C_0_s01 from the driver case
     * ONLY — map0_s01_events.c:688/:701; NO room-level path exists).
     * The family re-boots to the held state for the armed session (the
     * shards of a prior stand-in/scrub fire fall away; the walk's rows
     * fire fresh at their own steps). A disarm leaves the family as
     * the walk left it (the engine's post-cutscene state: the windows
     * are already broken, EventFlag_46/47 hold, nothing re-fires). */
    if (A->sc && A->sc->sh1x.glassOverlay >= 0) {
        sh1_glass_cutscene_hold(A->sc->sh1x.glassOverlay);
        glass_reset(&A->glass);
    }
    /* W199: the UFO family's re-arm hold — the same law the boot arm
     * applies (any armed cutscene in a UFO room stands the room-level
     * cadence down). */
    if (A->sc && A->sc->sh1x.ufoOverlay >= 0)
        sh1_ufo_cutscene_hold();
    return 1;
}

/* the runtime disarm: the documented mode-leave (sh1_cutscene_ui_reset —
 * border -> None, fade -> None, both machines' Reset flows) + the camera
 * back to the pre-arm state (the --cam override / the camdat track). The
 * chara actors fall back to their charaSpawns automatically (the DMS TRS
 * read is gated on the cut pointer, sh1_chara_tick).                      */
static void live_cutscene_disarm(LiveApp *A) {
    /* W134-A6/D7 — the engine's cutscene-exit restore stack
     * (vcReturnPreAutoCamWork(true), vc_main.c:259-270 — the drivers'
     * default-step form, e.g. map0_s00_2.c:218): the user flags clear,
     * the warp flags re-arm (the auto camera SNAPS to the map road
     * camera's ideal position on the first post-cutscene tick), and the
     * projection resets to SCREEN_GEOM_DIST (224 — the last DMS/border
     * projection must not leak into the post-cutscene session; the
     * --cutscene-dynamics runtime leaves its user flags armed without
     * this). The pre-arm camera POSE restore below is the PoC-side half
     * of the same handoff. */
    vcam_cutscene_end();
    sh1_cutscene_ui_reset();
    sh1_cutscene_anim_script_reset();
    /* W96: the player's anim status returns to the standing default
     * (the --chara boot's own: the sharedFunc's PlayerState_WalkForward
     * entry status 4 — the disarm is the map driver's release back to
     * gameplay) */
    sh1_anm_player_set_status(4);
    A->ovr.cut = NULL;
    A->ovr.useFixed = g_cutPrevUseFixed;
    /* B4-F3: restore the pre-arm camera POSE too (the engine's
     * vcReturnPreAutoCamWork) — the --cam/--fixcam override's own
     * eye/target/fov, not the cutscene's last DMS sample */
    if (g_cutPrevPoseValid && g_cutPrevUseFixed) {
        A->ovr.eye = g_cutPrevEye;
        A->ovr.target = g_cutPrevTarget;
        A->ovr.fovDeg = g_cutPrevFovDeg;
    }
    /* B4-F4: restore the boot light (a LIGH/L_IN cutscene drove the
     * userLight carrier — without this the scripted beam would keep
     * lighting the room after the disarm) */
    sh1_cutscene_light_restore();
    /* B4-F13: the disarmed file is session garbage — free it (a re-arm
     * loads its own; the player init resets the timer state) */
    if (g_cutPlayer.dms.buf)
        sh1_dms_free(&g_cutPlayer.dms);
    sh1_dms_free(&g_cutPlayer.semDmsIdle);
    /* W106: the ROOM's own audio program returns — the engine's
     * SysState_Gameplay form (Sd_SfxStop of the cutscene loops + the
     * map's own song + the ambient bed re-armed at the BOOT weather:
     * the fresh-session contract of the disarm, the K_R restart's own
     * sh1_audio_bed_start/sh1_bgm_start pair). The audio block is
     * re-read from the booted GLB (the cutscene program REPLACED the
     * parsed room state at the arm).
     * W108: factored into cutscene_audio_room_restore (the SAME law
     * serves the arm refusal + the cutscene END). */
    cutscene_audio_room_restore();
    LOG_DBG("[cutscene] disarmed — camera back to %s\n",
           A->ovr.useFixed ? "the fixed --cam/--fixcam override" :
                             "the camdat track");
}

/* the Z key: toggle the cutscene mode on the CURRENT room — arm the      */
/* selected .DMS of the browser list (the default 0 = OPEN.DMS, the boot  */
/* cutscene; the camera override is absolute, a mismatched room still     */
/* flies the authored path), or disarm.                                    */
static void live_cutscene_toggle(LiveApp *A) {
    if (A->ovr.cut) { live_cutscene_disarm(A); return; }
    if (A->cutDmsCount <= 0) {
        LOG_WARN("[cutscene] no .DMS found (searched input/anim, input, the "
               "GLB dir) — nothing to arm\n");
        return;
    }
    int e = clampi(A->cutDmsSel, 0, A->cutDmsCount - 1);
    A->cutDmsSel = e;
    live_cutscene_arm(A, A->cutDmsPaths[e], A->cutDmsNames[e]);
}

/* W95-P4b: the runtime scrub — the same ±1 s the track clock gets        */
/* (live_action's K_LEFT/K_RIGHT), applied to the DMS's own Q19.12        */
/* playback-frame timer: 1 s of wall time = rate playback frames =        */
/* rateQ12 Q12 frames (the g_Cutscene_Timer's own accumulation law,       */
/* sh1_dms_player_step's DMS_Q12_MULT_PRECISE(dt, rate)). Clamped to      */
/* [0, end] with the end flag re-derived — the boot's own MIN(timer, end) */
/* clamp; a backward scrub clears it (the letterbox retract re-arms if    */
/* the end is reached again).                                             */
static void sh1_dms_scrub(Sh1DmsPlayer *p, double dirS) {
    /* B4-F12: the driver's own end (the LAST row's cap — the engine's
     * exit condition) + the CURRENT row's rate when a driver script
     * owns the advance: the session rate is a silent no-op under a
     * driver, and the scrub must step the schedule's own playback
     * seconds or it cannot keep pace with the running cutscene.
     * W101: the same law on the table schedules + the A1-F1 end fix
     * (the LAST keyframe index, never totalFrames). */
    int32_t end = DMS_Q12(p->dms.totalFrames > 0 ?
                           p->dms.totalFrames - 1 : 0);
    int32_t rate = p->rateQ12;
    if (p->driver) {
        int32_t dEnd = p->driver->rates[p->driver->rateCount - 1].capQ12;
        if (dEnd < end) end = dEnd;
        int row = sh1_dms_driver_row(p, p->timerQ12);
        if (row >= 0) rate = p->driver->rates[row].rateQ12;
    } else if (p->glbRows && p->glbRowCount > 0) {
        /* W132-A2: the GLB-EMBEDDED table schedule (W114-R2/W118-P0) — the
         * step's own glbRows arm (sh1_dms.c: sh1_dms_tab_row_step(p,
         * p->glbRows, p->glbRowCount, &p->glbRow, ...) + dEnd = the LAST
         * glb row's cap) mirrored into the scrub: the old scrub fell
         * through to the fallback rate/totalFrames end for an embed. The
         * same law as the tabIdx arm below: the last row's cap clamped to
         * the end, the current cursor's rate, the cursor re-derived as the
         * first row whose [from, cap] covers the scrubbed timer. (The
         * count guard: a W127/F12 rows[]-EMPTY embed carries no row to
         * read — the compiled/legacy arms stand.) */
        const Sh1DmsTabRow *rows = p->glbRows;
        int count = p->glbRowCount;
        int32_t dEnd = rows[count - 1].capQ12;
        if (dEnd < end) end = dEnd;
        int row = p->glbRow;
        if (row >= count) row = count - 1;
        rate = rows[row].rateQ12;
        int cand = count - 1;
        for (int i = 0; i < count; i++)
            if (p->timerQ12 >= rows[i].fromQ12 &&
                p->timerQ12 <= rows[i].capQ12) { cand = i; break; }
        p->glbRow = cand;
    } else if (p->tabIdx >= 0) {
        const Sh1DmsTabFile *tf = &k_dmsTabFiles[p->tabIdx];
        const Sh1DmsTabRow *rows = &k_dmsTabRows[tf->first];
        int32_t dEnd = rows[tf->count - 1].capQ12;
        if (dEnd < end) end = dEnd;
        int row = p->tabRow;
        if (row >= tf->count) row = tf->count - 1;
        rate = rows[row].rateQ12;
        /* re-derive the cursor from the scrubbed timer: the first row
         * (state order) whose range covers it, else the last row */
        int cand = tf->count - 1;
        for (int i = 0; i < tf->count; i++)
            if (p->timerQ12 >= rows[i].fromQ12 &&
                p->timerQ12 <= rows[i].capQ12) { cand = i; break; }
        p->tabRow = cand;
    }
    /* W132-A1 (amended W133): the rate ladder's SCALE on the scrub's
     * selected rate too (the K_UP/K_DOWN contract above — "the scale
     * applies in sh1_dms_player_step + the scrub"; the step scales the
     * row rate in every branch: the driver/fallback at sh1_dms.c's
     * !tabWalk arm and the table rows inside sh1_dms_tab_row_step).
     * The old scrub stepped the UNscaled rate: at x2 a +1 s scrub
     * advanced only 0.5 s of schedule time.
     * THE GATE (the hostile audit's find, W133): the step stands DOWN
     * under the semantics walk — sh1_dms.c:2992-2995 semWalk owns the
     * timer with the row's own verbatim rate (the W122-A4 law: the
     * walk's per-step Event_CutsceneTimerAdvance law is engine-verbatim
     * and carries no viewer scale).  The scrub mirrors the SAME gate:
     * under semWalk the scrub steps the schedule's own seconds, and
     * the scale must NOT apply or the scrub diverges from the running
     * walk (the exact class this PR fixes). */
    int semWalk = (p->semMsgsN > 0 || p->semTimersN > 0 ||
                   p->semStatesN > 0);
    if (!semWalk)
        rate = DMS_Q12_MULT_PRECISE(rate, p->rateScaleQ12);
    p->timerQ12 += (int32_t)(dirS * (double)rate);
    if (p->timerQ12 >= end) { p->timerQ12 = end; }
    if (p->timerQ12 < 0) p->timerQ12 = 0;
    if (p->timerQ12 < end) p->ended = 0;
    /* W99-F2: the sub-machine drivers — the walk owns `ended` (states
     * 11-13 gate it); a forward scrub to the end enters the terminal
     * chain (the next step tick walks state 10 -> 11); a backward scrub
     * re-derives the phase from the timer (the engine is linear — no
     * scrub — this is the PoC viewer's documented semantics: the mid-
     * run message windows are skipped by a scrub, the timer law holds) */
    if (p->driver && p->driver->msgState7) {
        if (p->timerQ12 >= end) {
            if (p->drvPhase < 10) { p->drvPhase = 10; p->phaseWait = 0.0; }
        } else if (p->timerQ12 >= (26 << 12)) {
            if (p->drvPhase < 10) { p->drvPhase = 10; p->phaseWait = 0.0; }
        } else {
            p->drvPhase = 0;
            p->phaseWait = 0.0;
            sh1_mapmsg_clear();
        }
    } else if (p->timerQ12 >= end) {
        p->ended = 1;
    }
}

/* ---- the CUTSCENES list (the search paths' .DMS inventory) ------------ */

/* the .DMS extension test (case-insensitive) */
static int sh1_cut_is_dms(const char *s) {
    size_t n = strlen(s);
    return n >= 5 &&
           tolower((unsigned char)s[n - 4]) == '.' &&
           tolower((unsigned char)s[n - 3]) == 'd' &&
           tolower((unsigned char)s[n - 2]) == 'm' &&
           tolower((unsigned char)s[n - 1]) == 's';
}

/* add one found file: deduped by name (the FIRST search path wins), kept
 * sorted by name (a stable browser); capped at the LiveApp list.         */
static void live_cutscene_add(LiveApp *A, const char *dir, const char *name) {
    int cap = (int)(sizeof(A->cutDmsNames) / sizeof(A->cutDmsNames[0]));
    if (A->cutDmsCount >= cap) return;
    size_t n = strlen(name);
    if (n >= sizeof(A->cutDmsNames[0])) {
        /* B4-F15: a name too long for the list is still resolvable by
         * name — say so instead of dropping it silently */
        LOG_WARN("[cutscene] %s: name longer than %d chars — not listed "
               "(still boots via --cutscene/--cutscene-mode)\n", name,
               (int)sizeof(A->cutDmsNames[0]) - 1);
        return;
    }
    for (int i = 0; i < A->cutDmsCount; i++)
        if (!sh1_cut_cicmp(A->cutDmsNames[i], name)) return;   /* a dup    */
    int pos = A->cutDmsCount;
    for (int i = 0; i < A->cutDmsCount; i++)
        if (sh1_cut_cicmp(name, A->cutDmsNames[i]) < 0) { pos = i; break; }
    memmove(A->cutDmsNames[pos + 1], A->cutDmsNames[pos],
            (size_t)(A->cutDmsCount - pos) * sizeof(A->cutDmsNames[0]));
    memmove(A->cutDmsPaths[pos + 1], A->cutDmsPaths[pos],
            (size_t)(A->cutDmsCount - pos) * sizeof(A->cutDmsPaths[0]));
    snprintf(A->cutDmsNames[pos], sizeof(A->cutDmsNames[0]), "%s", name);
    snprintf(A->cutDmsPaths[pos], sizeof(A->cutDmsPaths[0]), "%s/%s",
             dir, name);
    A->cutDmsCount++;
}

/* enumerate one search dir (the resolver's own candidate order: the      */
/* input/anim rip folder, then input/, then the booted GLB's dir)          */
static void live_cutscene_scan_dir(LiveApp *A, const char *dir) {
#ifndef _WIN32
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (sh1_cut_is_dms(e->d_name))
            live_cutscene_add(A, dir, e->d_name);
    }
    closedir(d);
#else
    char pat[600];
    snprintf(pat, sizeof(pat), "%s/*.DMS", dir);   /* Win32: case-insens. */
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (sh1_cut_is_dms(fd.cFileName))
            live_cutscene_add(A, dir, fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#endif
}

static void live_cutscene_scan(LiveApp *A) {
    live_cutscene_scan_dir(A, "input/anim");
    live_cutscene_scan_dir(A, "input");
    live_cutscene_scan_dir(A, g_cutGlbDir[0] ? g_cutGlbDir : ".");
}

static int live_action(LiveApp *A, LiveKey k, int down) {
    /* B4-F10: TRUE down-edge tracking — the three backends all feed
     * repeats (Win32 WM_KEYDOWN auto-repeat, SDL repeat=1, X11 press
     * pairs), so every "down edge only" toggle churned at the repeat
     * rate (holding Z cycled arm/disarm, each a full file reload).
     * The per-key held table filters all repeats; K_VIEW stays both-
     * edges (the engine reads held button state every tick). */
    static unsigned char keyHeld[128];
    int bothEdges = (k == K_VIEW);
    if ((int)k >= 0 && (int)k < (int)sizeof(keyHeld)) {
        if (!bothEdges) {
            if (down && keyHeld[k]) return 0;   /* an OS repeat: ignore */
            keyHeld[k] = (unsigned char)(down ? 1 : 0);
        }
    }
    /* --- the R2 (self) view held keys: tracked on BOTH edges —
     * the engine reads buttonFlags.held every tick (vcPreSetDataInVC_WORK) */
    if (k == K_VIEW) {
        A->r2.held = down;
        LOG_DBG("[r2view] view button %s (extraViewMode %s, ctrl %s)\n",
               down ? "HELD" : "released",
               A->r2.featureOn ? "Self_View" : "Normal",
               A->r2.viewCtrl ? "Reverse" : "Normal");
        return 0;
    }
    if (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN) {
        /* while the R2 view is engaged the arrows ARE the D-pad pan (the
         * engine maps the stick/d-pad to the look input in self view);
         * otherwise they scrub the track exactly as before. The pan keys
         * are tracked held on both edges. */
        if (A->r2.active || A->r2.returning || A->r2.held) {
            if (k == K_LEFT)  A->r2.inL = down;
            if (k == K_RIGHT) A->r2.inR = down;
            if (k == K_UP)    A->r2.inU = down;
            if (k == K_DOWN)  A->r2.inD = down;
            return 0;
        }
        if (!down) return 0;             /* release of a scrub key: no-op */
    } else if (!down) {
        return 0;                        /* all other keys: DOWN edge only */
    }
    switch (k) {
    /* v49 (task 3): the runtime USER LIGHT keys — the movement in the
     * camera frame (I/K fwd/back, J/O left/right, U/C up/down) + the
     * aim angle distinction (T/G pitch, A/E yaw). Down-edge only (the
     * generic !down early-out above already enforces it).             */
    case K_LFWD:   user_light_nudge(A, 2, +1.0f); break;
    case K_LBACK:  user_light_nudge(A, 2, -1.0f); break;
    case K_LLEFT:  user_light_nudge(A, 0, -1.0f); break;
    case K_LRIGHT: user_light_nudge(A, 0, +1.0f); break;
    case K_LUP:    user_light_nudge(A, 1, +1.0f); break;
    case K_LDOWN:  user_light_nudge(A, 1, -1.0f); break;
    case K_LPITUP: user_light_aim(A, 0, +5.0f); break;
    case K_LPITDN: user_light_aim(A, 0, -5.0f); break;
    /* v49-audit (A3-1): the engine rot math (func_8003F4DC, the
     * verbatim sh_light_dir_from_rot) maps +yaw to engine +x = the
     * camera's RIGHT — 'yaw left' must SUBTRACT (the pitch pair and the
     * J/O movement pair are label=visual; the shipped signs contradicted
     * the labels and the three key-map comments). */
    case K_LYAWL:  user_light_aim(A, 1, -5.0f); break;
    case K_LYAWR:  user_light_aim(A, 1, +5.0f); break;
    case K_QUIT: return 1;
    case K_ESC:
        /* v9: when the mode browser is open, ESC closes it (the classic
         * menu-dismiss); with the browser closed ESC quits as before.   */
        if (A->menuOpen) { A->menuOpen = 0; break; }
        return 1;
    case K_SPACE:
        /* W183-CS2R: the engine's own page-skip input (map_msg.c:62-69 —
         * the clicked enter/cancel or the held skip finishes the page):
         * while a letterbox dialogue page is ACTIVE the key skips the
         * page through the engine's own sh1_mapmsg_input_advance (the
         * same law the dump walk's auto-take rides — the live viewer's
         * missing input law, the owner's 'freeze' report was the pages'
         * real-second holds with no skip); otherwise the pause. */
        if (g_cutPlayer.dms.buf && g_cutPlayer.msg.active) {
            sh1_mapmsg_input_advance(&g_cutPlayer.msg);
            break;
        }
        A->play.paused ^= 1;
        break;
    case K_R:
        A->play.t = 0;
        A->play.sessionT = 0;         /* v10: restart the session clock too */
        A->tickPending = 0;           /* v20: restart the tick grid too      */
        turn_init(&A->play.turn);    /* w10: the turn filter restarts too —
                                      * the carried pre-restart orientation
                                      * slews at <=160deg/s toward the t=0
                                      * target instead of snapping (the
                                      * fresh-session boot site does this) */
        g_userLightLineT = 0.0;       /* v49: the LINE light restarts too    */
        /* W95-P4b + B4-F11: the cutscene timer restarts too (the restart
         * == fresh-session contract — a booted --cutscene replays from
         * its frame 0; the player init's own timer/ended reset, the
         * loaded file and the Q12 rate untouched) — and the FRAME
         * machines re-run the boot sequence (the old form reset only
         * timer/ended: a restart after the end left the bars retracted
         * and the fade already cleared — NOT the fresh-session contract).
         * The boot part is the same map0_s00 case-0 chain cutscene_arm_
         * loaded runs (ui_reset + ForceShow + TimestepReset + the one
         * park tick + the Q12(3.0) black fade-in), minus the reload. */
        if (A->ovr.cut) {
            /* W137: the walk restarts with the clock. It used to keep its
             * step: R in mid-scene played on from there, and after the END
             * the scene ended again on the next tick. */
            cutscene_rewind();
            sh1_cutscene_ui_reset();
            sh1_cutscene_anim_script_reset();
            /* W108: the audio program rides the SAME restart contract —
             * the replay re-runs the driver from EventState_Initialize
             * (the map0_s00 case-0 form: the Sd_SfxPlay(Sfx_Unk1361) at
             * map0_s00_2.c:116 fires AGAIN at the replay's frame 0), so
             * the one-shot rows' consumed latches (g_csNext = 1e30) must
             * be rebuilt by a fresh ARM, not left behind mid-cutscene;
             * a refusal restores the room program (the arm contract). */
            sh1_cutscene_audio_rearm(A->ovr.cut->dms.path);
            sh1_cutscene_light_restore();   /* the LIGH boot snapshot */
            /* W134-A6/D2: the restart re-arms the cutscene's OWN letterbox
             * class (cutscene_arm_loaded's presentation boot — the
             * fresh-session contract; the old form always re-ran the
             * map0_s00 ForceShow+flag chain) */
            sh1_cutscene_presentation_boot(A->ovr.cut->dms.path);
        }
        /* v41-ENGFX bug 3a: the room-reload weather sync — the engine's
         * WeatherParticle_SystemUpdate case 0 / NO_VALUE arm (particle.c:
         * 396-418, run at every map load): 800DD598 = 0, g_SysWork.field_234A
         * = true, E0CB8 = E0CB0>>12, E0CB6 = E0CB4 = E0CB0 (the room
         * recipe), then WeatherParticle_SnowInit. The PoC's K_R called only
         * snow_reset (which never touches the transition state), so a live
         * cross-fade (the W key / --weather-target) was carried deeper
         * into the restarted session than any fresh boot — the engine
         * reload DROPS the transition and re-syncs to the room recipe
         * (the map event re-arms D0B18 as scripted).
         * v48 (A23-F1): the re-sync reads the STASHED BOOT recipe
         * (g_bootWeatherBits), not the live weatherBits — the old comment
         * claimed "weatherBits is the boot recipe and nothing mutates it
         * during a session", which is FALSE: the W key's runtime event
         * re-packs it (particle_environment_set(2, 127) — the map6_s00.c:184
         * recipe; E0CB0 re-packed at particle.c:3811/3815-3820), so a
         * W-then-R restart re-synced current/target/settings to the
         * recipe-2 SNOW packing where a fresh session boots the original
         * recipe (boot --weather 5 rain + W + R booted SNOW). The engine's
         * reload never inherits a mutated recipe — every map load
         * re-derives E0CB0 from the header (load_screen.c:36). The
         * register itself is restored too, so the post-restart state
         * equals the fresh boot's for any later reader.                 */
        A->snow.weatherTick = 0;
        A->snow.transitionLock = 1;
        /* W95: the ambient bed re-starts with the BOOT weather too (the
         * fresh-session contract of the K_R restart). W99-G: the BGM
         * re-arms with it (the song restarts from its own clock 0). */
        sh1_audio_bed_start(((g_bootWeatherBits >> 14) & 3u) & 2 ? 1 : 0);
        sh1_bgm_start();
        A->snow.weatherBits = g_bootWeatherBits;
        A->snow.weatherCurrent = A->snow.weatherBits;
        A->snow.weatherTarget = A->snow.weatherBits;
        A->snow.weatherSettings = (uint16_t)(A->snow.weatherBits >> 12);
        /* V45 A1-F1 (AUDIT_V45_A1.md F1): the registers the boot arm's
         * Particle_EnvironmentSet writes (sh1_rain.c:127-167 = the engine
         * particle.c:3740-3784, the load_screen.c:35-36 map-load call)
         * were NOT re-derived by the sync above — only the E0CB* family
         * was. After a COMPLETED W cross-fade to rain the restart carried
         * 7 stale divergent registers (rainIntensity/E32D0 ramped to the
         * 135000 max, snowEnable 0, rainEnable 1, weatherClass 2,
         * windFlag 1, sp64 tier 5) where a fresh boot of the same recipe
         * holds 0/1/0/1/1/3 — the window title read [RAIN] over the
         * restarted snow, the spawn type went ParticleType_Unk1 (the
         * separate vy ramp, sh1_snow.c:468), and a later W press packed
         * the D0B18 alchemy from the carried class/wind (sh1_rain.c:240
         * packs 9 where the fresh boot packs 5). The engine's room reload
         * re-derives them all — re-run the boot recipe through the same
         * function. The recipe is derived from the STASHED BOOT bits,
         * the exact inverse of the packing at sh1_rain.c:149-157:
         * class = bits>>14 & 3 (var_s1*16384), wind = bits>>12 & 1
         * (var_s0*4096) -> recipe 1/2/5/6, else 0 — the boot arms pass
         * exactly {0,1,2,5,6} (or a default-branch arg that packs and
         * registers identically to 0), so the inverse is exact. arg1 =
         * 127 keeps drawCase: the room's own field_16 is boot-derived
         * and never mutated mid-session (only this call's arg1 writes
         * it, and the W event passes 127). Re-assert the arm syncs after
         * the call: EnvironmentSet re-packs weatherBits to the same value
         * by construction (low 16 = the recipe packing above, high 16 =
         * the drawCase merge bits, both unchanged since boot) — the
         * re-assert makes the equality hold by assignment. rainGravity
         * stays as-is (the sewer overlays' own E32D4=3 — particle.c:384-
         * 390 — every writer honors the overlay-true value, W133).  */
        {
            int bclass = (int)((g_bootWeatherBits >> 14) & 3u);
            int bwind  = (int)((g_bootWeatherBits >> 12) & 1u);
            int bootRecipe = bclass == 1 ? (bwind ? 2 : 1) :
                             bclass == 2 ? (bwind ? 6 : 5) : 0;
            particle_environment_set(&A->snow, bootRecipe, 127);
            A->snow.weatherBits = g_bootWeatherBits;
            A->snow.weatherCurrent = g_bootWeatherBits;
            A->snow.weatherTarget = g_bootWeatherBits;
            A->snow.weatherSettings = (uint16_t)(g_bootWeatherBits >> 12);
            A->snow.snowTypeEnable = 1;   /* the case-0 arm's 800DD592 = 1
                                          * (particle.c:393; the boot sites
                                          * 4039/4072/4123 do the same)   */
        }
        /* v41-AUDFX: the arm's first hunk (particle.c:396-400) — the
         * density selector re-syncs to the ROOM's own recipe on reload
         * (field_2349/2348 = MapOverlayHdr.field_17; the PoC's GLB
         * SH1X.env.field17). The fresh-boot site above does the same,
         * so restart==fresh holds. */
        {
            Sh1x *sh1xr = (Sh1x *)&A->R.sc->sh1x;
            if (sh1xr->hasEnv && sh1xr->envField17 >= 0)
                A->snow.snowDensitySel = sh1xr->envField17;
            else
                A->snow.snowDensitySel = 0;
        }
        /* V42 D-1 (V45 audit W7: MOVED ABOVE the re-seed): re-arm the
         * boot/camdat weatherTarget cross-fade — the fresh boot's
         * sharedFunc_800D0B18 (CLI --weather-target > the camdat
         * track/env weatherTarget) was never re-applied here, so the
         * restarted session locked at the room recipe (restart !=
         * fresh: THRF9FD --duration 6 745 px stable 3/3, gone when the
         * camdat carries no weatherTarget). transitionLock was just set
         * to 1, so the arm is accepted exactly like the boot call.
         * W7's order fix: the boot's sequence is recipe load, THEN the
         * event arm, THEN the WeatherParticle_SnowInit re-seed (the
         * v41-ENGFX bug 2 boot site ends with snow_reset_seed AFTER the
         * arm) — K_R had the re-seed FIRST, so its warm-up ran on the
         * ROOM recipe's settings byte while a fresh boot's warm-up runs
         * on the post-arm byte. The SnowInit wind-speed seeding
         * (particle.c:718-727: snowType >= SnowType_LightWindy ->
         * g_WeatherParticle_SpeedX/Z = SNOW_COUNT_LIGHT_MAX*2, else 0)
         * and the warm-up density selector (field_2349 = the D0B18 arg0,
         * not the header field_17) both read that byte — THRF9FD's
         * camdat weatherTarget 4 (snow wind 3) booted the field at
         * wind 600/600 while the restart re-seeded it at 0/0 and let
         * the wind ramp climb from zero (604 px at --duration 3). */
        if (g_bootWeatherTarget >= 0)
            sh_particle_weather_target_set(&A->snow, g_bootWeatherTarget);
        /* V45 audit W7: the RAIN world anchor returns to its fresh-session
         * value. g_WeatherParticle_Vectors1 (particle.h:106-108, BSS) is
         * the previous tick's view position — the case-1 movement delta
         * source (particle.c:3274-3275: Vectors1.viewPosition -
         * Vectors0.viewPosition). The engine only ever writes it at the
         * SystemUpdate tail (particle.c:638: Vectors1 = Vectors0); the
         * map-load arm (particle.c:396-418) resets
         * g_WeatherParticle_PrevPosition.vx/vz (lines 406-407) but NOT
         * Vectors1, so an ENGINE room reload carries it — while a fresh
         * process boot has the BSS zero (the first tick's rain delta is
         * the full view position). The PoC's R models the v38/v41-E2/E3
         * restart == fresh-SESSION contract (see the flashlight note
         * below), so the re-seed must also restore the fresh-session
         * zero: DRU0100 (rain recipe 5) restart carried the pre-restart
         * view position, so the first post-restart rain tick applied a
         * small inter-tick camera delta where a fresh boot teleports
         * the bank by the full view position (312 px at --duration 3;
         * --nosnow is md5-identical).
         * v48 audit (A3-1): the zeroing moved INTO snow_reset_seed (the
         * seek/backward-jump re-sim needed the same fresh-session first
         * tick and had no site of its own) — the re-seed below restores
         * it, so the explicit pair this block used to carry is gone. */
        /* V45 audit W7: re-seed with the BOOT seed, not the default — the
         * fresh boot's final warm-up runs snow_reset_seed(&A.snow,
         * snowSeed) (the v41-ENGFX bug 2 site), so --snow-seed N must
         * drive the restart warm-up too, else the re-seeded RNG stream
         * differs from the fresh session's (restart != fresh with any
         * --snow-seed != 1). */
        snow_reset_seed(&A->snow, g_bootSnowSeed);
        /* W77: the fire family restarts engine-fresh too (the same fixed
         * seed, the emitter re-primed — the R == fresh-session contract) */
        fire_reset(&A->fire);
        /* W82: the glass family restarts engine-fresh too (the break event
         * re-fires on the re-simulated 30 Hz grid from tick 0) */
        glass_reset(&A->glass);
        /* W83: the acid + smoke families restart engine-fresh too */
        acid_reset(&A->acid);
        smoke_reset(&A->smoke);
        /* W102 A1-F2: the drool family restarts engine-fresh too (the
         * stand-in emitter + the strand window re-fire on the
         * re-simulated 30 Hz grid from tick 0) */
        drool_reset(&A->drool);
        /* v41-ENGFX bug 3b: the fresh-session flashlight fade + the boot
         * dt=0 prime. The restart had been carrying the env's converged
         * flashlightIntensity (4096) while a fresh session ramps 0->4096
         * over its first 8 ticks — and sh_env_reset only zeroes the tick
         * grid, so the post-restart env ticked on tick 1 where a fresh
         * boot had already consumed that slot with its dt=0 first-frame
         * Gfx_EffectsUpdate (main's boot site runs sh_env_tick(&A.env, 0)
         * right after the fade starts at the memset-zero value). The
         * carried fade made the water-gated D_800AFDAC counter advance on
         * every post-restart tick (91 vs a fresh boot's 87 at t=3 on
         * DRU0100) — the RESTARTTEST restart-final vs fresh md5 mismatch
         * GATE-A probed. Mirror the boot exactly: the fade back at its
         * boot value 0 + the identity-pose dt=0 prime. v43 (E-07-1): the
         * engine's dt=0 frames are NOT 30Hz grid slots (the room-load
         * frames sit outside the Gameplay cadence — game_sys_states.c:118
         * forces dt=0 BEFORE the world-scene block; every Gameplay frame
         * runs WorldEnv_Update + the weather particles on the SAME frame,
         * :164/:168), so the prime no longer consumes slot 1 — both the
         * boot and this restart un-prime ticksDone, and restart == fresh
         * still holds since the two sites change together. NOTE: the
         * engine has no R key — the PoC's R models the v38/v41-E2/E3
         * restart == fresh-session contract, NOT a decomp room-reload of
         * the (persistent-game-state) flashlight; the env's user choices
         * (pair/night/flashlight on-off) still survive R — only the
         * boot-time RAMP re-runs.                                      */
        A->env.flashlightIntensity = 0;
        sh_env_reset(&A->env, 0.0);      /* restart the env simulation    */
        {
            Quat q0 = quat_id();
            v3 p0 = { 0.0f, 0.0f, 0.0f };
            sh_env_tick(&A->env, 0, p0, q0);   /* the boot dt=0 prime */
            A->env.ticksDone = 0;   /* the engine's dt=0 frames are not 30Hz grid slots */
        }
        sh1x_anims_reset((Sh1x *)&A->R.sc->sh1x); /* v38: drivers fresh    */
        sh1x_anims_bind_invalidate();      /* v38-audit-A1: re-seed drvr 9 */
        A->animsPrimed = 0;               /* v38: re-prime the gate state */
        g_propRngSeed = 1u;               /* v41-E3: RNG stream fresh     */
        g_flaresys.counter = 0;           /* v41-E3: D_800AFDAC phase     */
        g_waterTileEverUpdated = 0;       /* v41-E3: lazy tile gate       */
        g_sh1xBeltScroll = 0;             /* v41-E3: belt accumulator     */
        g_tvpaint_pad = 0;                /* v41-E3: TV flicker pad       */
        g_flaresys.nowEffRate = 0;        /* v41-E2 mirror: the per-shot
                                          * six-globals list also resets
                                          * the flare easing accumulator
                                          * (restart == fresh session) */
        g_flaresys.chaseKill = 0;         /* W102 A2: the chase-kill carry
                                          * restarts with it (a stale 1
                                          * from a pre-restart --vcam walk
                                          * would zero the first post-
                                          * restart paint's flare) */
        g_fxEasePending = 0;              /* V46 (A3 §6.2): the PR #348
                                          * tick-ease gate restarts too.
                                          * The flag is armed by EVERY
                                          * tick-fired live frame
                                          * (live_advance, sh1_preview.c)
                                          * and consumed only when the
                                          * flare actually draws (fx_pass
                                          * sits behind the syncDrawExecF
                                          * / flareInhibit early-outs), so
                                          * a session whose flare gate
                                          * was off carried a stale armed
                                          * 1 ACROSS the restart: the
                                          * first post-restart flare
                                          * frame consumed it and fired
                                          * ONE ease no tick paid for —
                                          * the rate one halving-step
                                          * ahead of the fresh session
                                          * this restart must equal.   */
        /* V45 audit (E-9): the R2 (self) view RUNTIME state — the restart
         * == fresh-session contract extends to the R2 feature (the engine
         * has no R key; the PoC's R models the v38/v41-E2/E3 contract, see
         * the note above). The carried state broke it two ways: (1) the
         * entry edge (WARP_WATCH, vc_main.c:769-787) never re-fired
         * post-restart — active stayed 1 — so the view resumed mid-
         * dynamics instead of the fresh entry snap, and (2) selfViewTimer
         * — the noise timebase of r2view_pose's vcSetDataToVwSystem angle
         * noise — kept counting across the restart, so every post-restart
         * frame carried the pre-restart noise phase (t=1.97+3.00 vs a
         * fresh 3.00 s at the boundary). Reset the RUNTIME state via the
         * boot reset; the session's CONFIG (featureOn / viewCtrl /
         * viewKey — the --r2view/--no-r2view + Y toggle, --r2ctrl, --r2-key
         * CLI choices) survives R exactly like the env's user choices
         * (pair/night/flashlight, the note at the flashlight arm above). */
        {
            int cfgFeatureOn = A->r2.featureOn;
            int cfgViewCtrl = A->r2.viewCtrl;
            char cfgViewKey = A->r2.viewKey;
            r2view_reset(&A->r2);
            A->r2.featureOn = cfgFeatureOn;
            A->r2.viewCtrl = cfgViewCtrl;
            A->r2.viewKey = cfgViewKey;
        }
        /* v41 (audit A-3): the room-reload WorldObjectsInit — the engine
         * re-enters Map_WorldObjectsInit -> func_800CB0D8 on every map
         * load, so the restart re-runs the ripple spawn AFTER the fresh
         * stream resets above (the fresh-load order: seed=1, then spawn —
         * the same order as the per-shot site). W231: the map-boot
         * lightning reset rides the same re-entry (Map_WorldObjectsInit
         * :8172-8175 — the scene-load stand-in's own law; the restart ==
         * fresh-session contract extends to the finale FX family). */
        sh1x_water_ripple_spawn((Sh1x *)&A->R.sc->sh1x);
        sh1_lightning_reset();
        break;
    case K_PLUS:  if (A->play.speed < 8.0)    A->play.speed *= 2.0; break;
    case K_MINUS: if (A->play.speed > 0.125)  A->play.speed *= 0.5; break;
    case K_LEFT:  A->play.t = A->play.t > 1.0 ? A->play.t - 1.0 : 0.0;
        /* W95-P4b: the cutscene timer scrubs with the same ±1 s (the
         * g_Cutscene_Timer's own Q12 frames-per-second law; pure — the
         * apply re-samples even while paused). This case is reached
         * only when the R2 view is NOT engaged (the pan branch above
         * returns early), exactly the track-scrub contract.          */
        if (A->ovr.cut) sh1_dms_scrub(&g_cutPlayer, -1.0);
        break;
    case K_RIGHT: A->play.t += 1.0;
        if (A->ovr.cut) sh1_dms_scrub(&g_cutPlayer, +1.0);   /* W95-P4b */
        break;
    case K_N:
        /* NIGHT SEQUENCE — INSTANT slot swap (engine behavior; the smooth
         * S32 blend driver is the IN-MAP cutscene/event family only — see
         * sh1_env.c's sh_env_set_pair note). N cycles through the
         * engine's authentic night street pairs:
         *   {6,3} — the early night street (map0_s01_events.c:979 — the
         *           street where the flashlight is picked up; 14 m black
         *           fog, spot 1.3)
         *   {7,4} — the later/nightmare street (map0_s02_events.c:118,
         *           map6_s01_2.c:557 Game_TurnFlashlightOn + {7,4} +
         *           Game_FlashlightAttributesFix; 9.3 m THICK black fog,
         *           spot 0.7)
         * --nightpair selects which of the two N lands on first.          */
        A->env.night = (A->env.night + 1) % 3;
        if (A->env.night == 1)
            sh_env_set_pair(&A->env, A->env.nightP0, A->env.nightP1);
        else if (A->env.night == 2)
            sh_env_set_pair(&A->env, A->env.nightM0, A->env.nightM1);
        else
            sh_env_set_pair(&A->env, SH_PRESET_DAY_IDX, SH_PRESET_DAY_IDX);
        LOG_DBG("[env] %s (Gfx_MapEnvSet pair {%d,%d})\n",
               A->env.night == 0 ? "DAY" :
               A->env.night == 1 ? "NIGHT" : "NIGHTMARE",
               A->env.night == 1 ? SH_PRESET_DECOMP_IDX(A->env.nightP0)
               : A->env.night == 2 ? SH_PRESET_DECOMP_IDX(A->env.nightM0)
                                   : 1,
               A->env.night == 1 ? SH_PRESET_DECOMP_IDX(A->env.nightP1)
               : A->env.night == 2 ? SH_PRESET_DECOMP_IDX(A->env.nightM1)
                                   : 1);
        break;
    case K_F:
        /* FLASHLIGHT — Game_FlashlightToggle gated by the ENGINE inventory
         * rule (v10): the player can toggle iff !isFlashlightUnavailable
         * (item_screens_2.c:1267) — i.e. on every MIXED preset pair; an
         * identical pair ({1,1} day, {9,9}, ...) is refused up front AND
         * auto-off'd by the engine rule while it stays active
         * (gfx/env_effects.c:672-674, inside func_8005E89C: the
         * isFlashlightUnavailable && sysState==0 auto-off). */
        if (sh_env_flashlight_allowed(&A->env)) {
            sh_flashlight_toggle(&A->env);
            LOG_DBG("[env] flashlight %s (Game_FlashlightToggle; fade %d/4096)\n",
                   A->env.isFlashlightOn ? "ON" : "OFF", A->env.flashlightIntensity);
        } else {
            LOG_WARN("[env] flashlight REFUSED — identical env pair: the engine "
                   "marks the flashlight unavailable (item_screens_2.c:1267; "
                   "auto-off rule gfx/env_effects.c:672-674)\n");
        }
        break;
    case K_M:     /* fog debug override (moved from F; engine has no user
                   * fog toggle — --nofog keeps the same raw-texture look)  */
        A->R.fogEnabled ^= 1; break;
    case K_B:
        A->snow.enabled ^= 1;
        if (A->snow.enabled) snow_reset(&A->snow);
        break;
    case K_X:     /* W95: the ambient bed audio mute toggle */
        sh1_audio_mute(!sh1_audio_muted());
        LOG_DBG("[audio] %s\n", sh1_audio_muted() ? "MUTED" : "UNMUTED");
        break;
    case K_P:     /* PSX wobble: GTE fixed-point transform (+affine+15-bit) */
        A->R.opts.ps1 ^= 1; A->R.opts.linear ^= 1;
        A->R.quantize = A->R.opts.ps1;
        /* W80-c: the toggle switches the whole pipeline, like --ps1/
         * --modern — the GTE fixed-point transform (the console's own
         * vertex arithmetic) rides the opts.ps1 flag with the raster. */
        break;
    case K_D:     /* v15: ordered dither (hardware default ON; D toggles) */
        A->R.dither ^= 1;
        LOG_DBG("[render] ordered dither %s (DuckStation DITHER_MATRIX, 24->15-bit conversion)\n",
               A->R.dither ? "ON" : "OFF");
        break;
    case K_W:
        /* v12 WEATHER CYCLE — the engine's authentic runtime weather EVENT,
         * now with the FULL argument range 0..8 exposed (v8 only cycled
         * 2/6/0):
         *   0 = none                     5 = rain, wind 0
         *   1 = snow, wind 0             6 = rain, wind 1 (the game's own
         *   2 = snow, wind 1                 map0_s00/map6_s00 event arg)
         *   3 = snow, wind 2             7 = rain, wind 2
         *   4 = snow, wind 3             8 = rain, wind 3
         * Wind >= 2 activates the engine's wind machinery (the ramped
         * g_Particle_SpeedX/Z + the windy rest drift + the Unk1 ramp).
         * v43 (E-09-5): the engine's runtime switch is the FULL map6_s00
         * recipe (map6_s00.c:184-186), NOT D0B18 alone:
         *   Particle_EnvironmentSet(2, 127);            — re-pack the snow recipe
         *   WeatherParticle_SystemUpdate(0, mapIdx, 0); — the case-0 re-sync arm
         *   sharedFunc_800D0B18_0_s00(6);               — the target cross-fade
         * The case-0 arm (particle.c:188-423; arg3 = 0, NOT NO_VALUE, so
         * NO field_2349 header re-read): E32D4 = 30, DD592 = 1, DD598 = 0,
         * PrevPosition = 0, field_234A = true (the lock RE-ARMS — an
         * in-flight cross-fade is aborted engine-true), E0CB8 = E0CB0>>12,
         * E0CB6 = E0CB4 = E0CB0, then WeatherParticle_SnowInit re-runs
         * (the countMax/2-iteration warm-up — 150 on the 300-bank
         * overlays, 225 on the MAP7_S03 endings bank, particle.c:660/
         * :740). Chained presses rebuild
         * weatherTarget from the RE-SYNCED recipe bits (the D0B18 alchemy
         * (old|temp)*8 & 0xE38 is old-dependent) and the cross-fade
         * starts from the fresh warm-up, exactly like the engine's event.
         * v12 VERBATIM (D6): D0B18 itself is GATED by g_SysWork.field_234A
         * (particle.c:3886) — always true here (the case-0 arm re-armed it
         * one call earlier, exactly like map6_s00.c:185-186). The count
         * thresholds keep the verbatim snow-spawn-type (800DD592)
         * switching live during the ramps. */
        A->snow.nextWeather = (A->snow.nextWeather + 1) % 9;
        particle_environment_set(&A->snow, 2, 127);   /* map6_s00.c:184   */
        A->snow.rainGravity = A->snow.sewerRain ? 3 : 30;
        /* W133 (the hostile audit's find): E32D4 is the RAIN-COMPILE
         * constant (particle.c:384-390: `#if defined(MAP5_S00) ||
         * defined(MAP6_S03)` -> 3, `#else` -> 30) — the K_W case-0 arm
         * writes the SAME overlay-true value the boot arms do; the old
         * hardcoded 30 jumped a sewer room's gravity 3 -> 30. */
        A->snow.snowTypeEnable = 1;    /* DD592 (case-0 arm, particle.c:393) */
        A->snow.weatherTick = 0;       /* DD598 = 0 (particle.c:402)         */
        A->snow.transitionLock = 1;    /* field_234A = true (particle.c:409) */
        A->snow.weatherSettings = (uint16_t)(A->snow.weatherBits >> 12); /* E0CB8 */
        A->snow.weatherCurrent = A->snow.weatherBits;   /* E0CB6 = E0CB0  */
        A->snow.weatherTarget = A->snow.weatherBits;    /* E0CB4 = E0CB0  */
        snow_reset_switch(&A->snow);   /* the LIVE-stream switch arm (406-418): PrevPosition=0 only — the RNG stream and PrevRotationY carry (particle.c:745/:1424) */
        if (sh_particle_weather_target_set(&A->snow, A->snow.nextWeather)) {
            static const char *WNAMES[9] = {
                "NONE", "SNOW (wind 0)", "SNOW (wind 1)", "SNOW (wind 2)",
                "SNOW (wind 3)", "RAIN (wind 0)", "RAIN (wind 1)",
                "RAIN (wind 2)", "RAIN (wind 3)"
            };
            LOG_DBG("[weather] map6_s00 event recipe: EnvironmentSet(2,127) + "
                   "case-0 re-init + SnowInit, then sharedFunc_800D0B18(%d) "
                   "-> %s (sine cross-fade, 512 ticks; 800DD592 type switch "
                   "live)\n",
                   A->snow.nextWeather, WNAMES[A->snow.nextWeather]);
        } else {
            LOG_WARN("[weather] REFUSED — transition lock (g_SysWork.field_234A "
                   "false): a 512-tick cross-fade is still in flight "
                   "(particle.c:3886)\n");
        }
        break;
    case K_L:
        /* v8 LIGHTNING — func_8003EDA8: arm the one-shot flashEffect; the
         * next Gfx_EffectsUpdate tick applies the env reaction (preset 8
         * swap on dark envs / +Q12(0.3) spot on flashlight envs) for
         * exactly one frame. (The engine's trigger is the overlay-script
         * lightning-bolt actor, func_80063A50 — not part of the room rip.)
         */
        A->env.flashEffect = 1;
        LOG_DBG("[env] flashEffect armed (func_8003EDA8) — one-frame lightning\n");
        break;
    /* ================= v9: WORLD-MODE SELECTION ===================== */
    case K_TAB:
        /* toggle the on-screen mode browser (all 21 presets + the 24
         * authentic pairs + the CUTSCENES rows); the menu draws AFTER
         * render_frame, so the engine render underneath is untouched  */
        A->menuOpen ^= 1;
        LOG_DBG("[modes] browser %s — %d preset rows + %d authentic pairs"
               "%s\n",
               A->menuOpen ? "OPEN" : "closed", 21, SH_PAIR_COUNT,
               A->cutDmsCount > 0 ? " + the CUTSCENES rows" : "");
        break;
    case K_LBRK:
    case K_RBRK:
        /* [ / ] — cycle ALL 21 presets one at a time (Gfx_MapEnvSet(k,k);
         * the engine itself sets identical pairs: {16,16} {13,13} ...).
         * The cursor starts at the active slot-0 preset.                  */
        {
            int idx = A->modeCursor;
            idx = (k == K_RBRK) ? (idx + 1) % SH_PRESET_COUNT
                                : (idx - 1 + SH_PRESET_COUNT) % SH_PRESET_COUNT;
            live_apply_preset(A, idx, "[ ] preset cycle");
        }
        break;
    case K_COMMA:
    case K_PERIOD:
        /* , / . — cycle the engine's authentic env PAIRS (the 10
         * world_effects.c D_800A9F80..A4 map-defaults + every map event
         * pair + the load-screen blend targets)                          */
        {
            int e = A->pairCursor;
            e = (k == K_PERIOD) ? (e + 1) % SH_PAIR_COUNT
                                : (e - 1 + SH_PAIR_COUNT) % SH_PAIR_COUNT;
            live_apply_pair(A, e, ", . pair cycle");
        }
        break;
    case K_H:
        /* HUD overlay toggle (on-screen env status readout)               */
        A->hudOn ^= 1;
        LOG_DBG("[modes] HUD %s\n", A->hudOn ? "ON" : "OFF");
        break;
    case K_UP:
        if (A->menuOpen)
            A->menuSel = clampi(A->menuSel - 1, 0, live_menu_rows(A) - 1);
        else if (A->ovr.cut) {
            /* W101: the rate ladder is now a SCALE on the ACTIVE rate
             * (the driver's row, the table schedule's row, or the
             * fallback) — the old rateQ12 write was a silent no-op
             * under every attached schedule (A1-F3/A2-F3); the scale
             * applies in sh1_dms_player_step + the scrub. */
            double s = (double)g_cutPlayer.rateScaleQ12 / 4096.0;
            s = s < 0.75 ? 1.0 : (s < 1.5 ? 2.0 : s);
            g_cutPlayer.rateScaleQ12 = (int32_t)(s * (double)(1 << DMS_Q12_SHIFT));
            LOG_DBG("[cutscene] rate x%g (the active schedule's scale)\n", s);
        }
        break;
    case K_DOWN:
        if (A->menuOpen)
            A->menuSel = clampi(A->menuSel + 1, 0, live_menu_rows(A) - 1);
        else if (A->ovr.cut) {
            /* W101: the rate ladder Down (2 -> 1 -> 0.5 x scale)          */
            double s = (double)g_cutPlayer.rateScaleQ12 / 4096.0;
            s = s > 1.5 ? 1.0 : (s > 0.75 ? 0.5 : s);
            g_cutPlayer.rateScaleQ12 = (int32_t)(s * (double)(1 << DMS_Q12_SHIFT));
            LOG_DBG("[cutscene] rate x%g (the active schedule's scale)\n", s);
        }
        break;
    case K_ENTER:
        /* W183-CS2R: the START button's page-skip — the engine's skip
         * law (map_msg.c:62-69) takes the clicked enter/cancel: while a
         * dialogue page is active (and the browser is closed) the START
         * finishes the page; the browser's own Enter path follows. */
        if (!A->menuOpen && g_cutPlayer.dms.buf && g_cutPlayer.msg.active) {
            sh1_mapmsg_input_advance(&g_cutPlayer.msg);
            break;
        }
        /* apply the selected browser row: rows 1..21 = single presets,
         * rows 23.. = authentic pairs (row 0 / 22 are section headers),
         * the CUTSCENES rows (after the third header) arm the .DMS on
         * the booted room — the SAME arm path as the Z key.           */
        if (A->menuOpen) {
            int sel = clampi(A->menuSel, 0, live_menu_rows(A) - 1);
            if (sel >= 1 && sel <= 21)
                live_apply_preset(A, sel - 1, "browser Enter");
            else if (sel < SH_MENU_BASE_ROWS)
                live_apply_pair(A, sel - 23, "browser Enter");
            /* B4-F6: `sel >` (NOT `>=`) — row SH_MENU_BASE_ROWS is the
             * CUTSCENES header; Enter on a header must do nothing (the
             * old `>=` armed cutscene #0 off the header, contradicting
             * the documented contract below). */
            else if (sel > SH_MENU_BASE_ROWS && A->cutDmsCount > 0) {
                int e = clampi(sel - SH_MENU_BASE_ROWS - 1, 0,
                               A->cutDmsCount - 1);
                A->cutDmsSel = e;
                live_cutscene_arm(A, A->cutDmsPaths[e], A->cutDmsNames[e]);
            }
            /* header rows (0 / 22 / the CUTSCENES header): nothing */
        } else if (A->ovr.cut) {
            /* W135-A1: the SKIP bind — the engine's Pad_ButtonClickedBind
             * (skip) is the START button in ALL THREE default controller
             * configs (settings_reset.c:46/:62/:78 — .skip =
             * ControllerFlag_Start); the keyboard's Enter is the START
             * twin. The cutscene driver's own pre-switch block consumes
             * the click BEFORE the switch every tick (map7_s01_2.c:223-
             * 227; sh1_dms.c's sem_skip_gate). Only with the browser
             * closed + a cutscene armed — the menu's Enter keeps its own
             * row-apply law above. */
            sh1_dms_skip_click();
            LOG_DBG("[cutscene] the skip bind clicked (the START button — "
                   "Pad_ButtonClickedBind(skip), joy.h:195-196 + settings_"
                   "reset.c:46)\n");
        }
        break;
    case K_D0: case K_D1: case K_D2: case K_D3: case K_D4:
    case K_D5: case K_D6: case K_D7: case K_D8: case K_D9:
        /* 0-9 — quick-jump to preset rows while the browser is open       */
        if (A->menuOpen) {
            int digit = (k >= K_D0 && k <= K_D9) ? (int)(k - K_D0) : 0;
            int row = 1 + digit;                 /* preset row for digit  */
            A->menuSel = clampi(row, 0, live_menu_rows(A) - 1);
            live_apply_preset(A, digit, "browser digit");
        }
        break;
    case K_S: {
        char fn[512];
        ensure_dir_simple("shots");
        snprintf(fn, sizeof(fn), "shots/live_%08.2f.png", A->play.t);
        if (write_frame_png(fn, &A->fb))   /* W78: the 4:3 presentation when --aspect43 */
            LOG_INFO("wrote %s\n", fn);
        else LOG_ERR("failed to write %s\n", fn);
        break;
    }
    case K_Z:
        /* W95-P4b: the CUTSCENE MODE toggle — arm the selected .DMS of
         * the browser list on the CURRENT room (the same arm as
         * --cutscene / --cutscene-mode / the browser Enter), or disarm
         * back to the booted camera. */
        live_cutscene_toggle(A);
        break;
    case K_R2TOGGLE:
        /* the options-screen "Extra View Mode" toggle (Self_View ON/OFF):
         * the feature gate for the R2 view (settings_reset semantics). */
        A->r2.featureOn ^= 1;
        if (!A->r2.featureOn) {
            /* turning the option OFF releases the view (the engine's
             * vcRetCurCamMvType check fails -> back to the road camera) */
            A->r2.held = 0;
        }
        LOG_DBG("[r2view] Extra View Mode: %s (Y toggles; %c = view button, "
               "arrows pan)\n",
               A->r2.featureOn ? "Self_View" : "Normal", A->r2.viewKey);
        break;
    default: break;
    }
    return 0;
}

static int live_done(LiveApp *A) {
    /* v10: compare the MONOTONIC session clock (the phase wraps at the
     * cycle boundary, so a phase comparison never fired for durations
     * beyond one cycle). For durations < T the two are identical, so all
     * v5-v9 bridge goldens are unchanged. */
    /* V42 D-2: the epsilon-tolerant boundary — the 180-tick float
     * accumulation lands 1.15e-13 UNDER the requested duration; the
     * exact >= would miss it (one extra tick fired past the duration).
     * The 1e-9 s tolerance is 3e-8 of one tick — finer than any
     * accumulated float error at these durations by ~4 orders (that
     * form's tolerance; the current form's epsilon is the shot
     * terminator's own 1e-12, below).                                */
    /* V2b audit F1: the terminator is the shot loop's own boundary form
     * (the fast-forward terminator, sh1_main.c:8258-8260): the run ends
     * when the NEXT whole tick would cross the requested duration — the
     * same held tick live_advance's boundary hold stops at (an off-grid
     * --duration, e.g. 6.016, ends at its last whole tick instead of
     * needing the old partial step to reach the raw duration; on-grid
     * durations end on the same frame as the V42 >= D - 1e-9 form — the
     * session clock is tick-quantized, so "one whole tick short of D"
     * only ever happens at the boundary itself). The 1e-12 s epsilon is
     * the shot terminator's own; the speed factor is playback_step's
     * session-clock law (sh1_playback_selfview.c:605-606).               */
    return A->duration > 0 && !A->play.paused &&
           A->play.sessionT +
               (sh1_dms_cutscene_domain(A->ovr.cut)
                    ? sh1_dms_cutscene_tick_nominal() : (1.0 / 30.0))
               * A->play.speed
               > A->duration + 1e-12;
}

/* write the final frame; with --duration the track time is forced to the
 * exact boundary so the result is bit-identical to `--shot t=DURATION` */
static int live_save_final(LiveApp *A) {
    if (!A->saveFinal[0]) return 1;
    if (A->duration > 0) {
        /* v10: force the track phase at the exact session boundary. The
         * phase must follow playback_step's own law: the session clock
         * advances by dt*speed (sh1_playback_selfview.c:605-606), and a
         * LOOP_ONCE track CLAMPS at T (the end pose holds — v40 B-B1 /
         * v45 F-5), while loop/pingPong wrap (fmod). The old form used
         * the raw duration (ignoring speed) and fmod'd even a once track
         * (the once final frame showed the wrapped head pose, not the end
         * pose the --shot at the same session time renders).
         * V2b audit F1: the forcing lands on the SAME held tick the
         * loop stopped at — the last whole tick that fits inside the
         * duration (floor semantics, the boundary epsilon included),
         * so an off-grid --duration (6.016) writes the tick-180 frame
         * exactly like `--shot t=6.016` (the documented parity holds
         * for every D); an on-grid duration lands on D itself,
         * bit-identical to the old raw-duration form.                  */
        double s;
        if (sh1_dms_cutscene_domain(A->ovr.cut)) {
            /* W227: the cutscene domain's own tick grid — the last whole
             * 68-Q12 tick inside the duration (live_done's own boundary
             * above, the --shot terminator's domain-aware law at
             * :8270-8273). The flat 1/30 grid forced a 30-grid phase the
             * loop never reached — a mixed state (camera at
             * floor(D*30)/30, the render-bridge-synced families one
             * floor(t*30) tick past the loop's held state, the anims at
             * the un-forced sessionT) — the save could never equal
             * `--shot t=D` in this domain. */
            const double tickDt = sh1_dms_cutscene_tick_nominal();
            s = floor((A->duration + 1e-12) / tickDt) * tickDt
                   * A->play.speed;
        } else {
            s = floor((A->duration + 1e-12) * 30.0) / 30.0
                       * A->play.speed;
        }
        double T = camtrack_cycle_duration(A->track);
        if (isfinite(T) && T > 0) {
            A->play.t = (A->track && A->track->loopMode == LOOP_ONCE)
                            ? (s < T ? s : T) : fmod(s, T);
        } else {
            A->play.t = s;
        }
    }
    live_render(A);
    ensure_parent_dir(A->saveFinal);
    int ok = write_frame_png(A->saveFinal, &A->fb);   /* W78: the 4:3 presentation */
    if (ok) LOG_INFO("wrote %s (final frame, t=%.3f%s)\n", A->saveFinal, A->play.t,
                   g_presentW > 0 ? ", presented 4:3" : "");
    else LOG_ERR("failed to write %s\n", A->saveFinal);
    return ok;
}

/* ------------------------------------------------------------------ */
/* platform clock + frame pacing                                       */
/* ------------------------------------------------------------------ */
#if defined(_WIN32)
static double now_sec(void) {
    static LARGE_INTEGER f; static int init;
    if (!init) { QueryPerformanceFrequency(&f); init = 1; }
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}
static void sleep_ms(unsigned ms) { Sleep((DWORD)ms); }
#else
static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}
static void sleep_ms(unsigned ms) {
    struct timespec ts = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };
    nanosleep(&ts, NULL);
}
#endif

/* v22 — THE AUTHENTIC 30 fps PRESENTATION LOCK.
 *
 * The engine's in-game loop is g_IntervalVBlanks = 2 (game_sys_states.c:90):
 * ONE game tick (update + OT build + GsDrawOt + double-buffer swap) per TWO
 * VBlanks on the 60 Hz NTSC field rate — the game PRESENTS strictly 30
 * frames per second. Menus use interval 1 (60 fps); the in-game world is
 * 30. The v20/v21 meters measured the BUSY time only (t1-t0 taken BEFORE
 * the pace sleep), reporting the render throughput ("111 fps") instead of
 * the presentation rate — and the default present cap was 60 (the 60 Hz
 * display-duplicate model), so the live window presented each tick's frame
 * twice with UNEVEN pacing whenever the busy time drifted. At a close-up
 * affine-mapped surface (the fence at 1-1.5 m from the camdat track) the
 * texel sweep displaced ~3-9 px/tick; presented with irregular inter-frame
 * intervals that sweep reads as chaotic FLICKER, while the SAME frames
 * presented at an even 33.33 ms cadence read as coherent motion.
 *
 * THE FIX (presentation-only, zero rendering math touched):
 *   - maxFps defaults to 30.0 — one present per engine tick, the authentic
 *     cadence ("--fps 60" remains available as the 60 Hz display-duplicate
 *     presentation; 0 = unlimited for benchmarking).
 *   - live_pace now holds the FULL frame budget (1ms sleeps, then yield,
 *     then a sub-0.5ms spin — the old code broke 0.4 ms early, running
 *     ~1.2% fast and drifting against the tick grid).
 *   - the FPS meter measures the TRUE wall-clock frame period (render +
 *     present + pace), so the title reports the actual presentation rate
 *     (~30.0), not the busy throughput.
 * The tick model itself (live_advance: whole-tick 30 Hz lockstep with the
 * V_BLANKS_MAX=2-tick catch-up clamp) is UNCHANGED — at --fps 30 each
 * presented frame advances exactly one tick, byte-identical content to
 * the --shot/--benchmark goldens.                                        */
static void live_pace(double t0, double budget) {
    if (budget <= 0) return;
    for (;;) {
        double remain = budget - (now_sec() - t0);
        if (remain <= 0.0) break;               /* hold the FULL budget */
        if (remain > 0.0025) { sleep_ms(1u); continue; }
        if (remain > 0.0005) { sleep_ms(0u); continue; }  /* yield */
        /* spin the final <=0.5 ms for sub-ms present-rate accuracy */
    }
}

/* v23: the configurable R2 view-button key (UI plumbing; default 'V') */
static int g_r2_viewkey = 'V';

/* ------------------------------------------------------------------ */
/* Windows backend — native Win32 + GDI (no SDL2, no extra DLLs)       */
/* ------------------------------------------------------------------ */
#ifdef _WIN32

typedef unsigned (WINAPI *time_period_fn)(unsigned);
static LiveApp *g_win32_app;

static void win32_present(HWND hwnd, LiveApp *A) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    HDC dc = GetDC(hwnd);
    if (!dc) return;
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = A->fb.w;
    bi.bmiHeader.biHeight = -A->fb.h;      /* top-down DIB, no flip       */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(dc, COLORONCOLOR);   /* crisp nearest-style upscale */
    StretchDIBits(dc, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                  0, 0, A->fb.w, A->fb.h, A->argb, &bi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(hwnd, dc);
}

static LRESULT CALLBACK live_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE) { DestroyWindow(hwnd); return 0; }
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    if (msg == WM_ERASEBKGND) return 1;                 /* no flicker    */
    if (msg == WM_PAINT) {                              /* repaint on expose */
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        if (g_win32_app) win32_present(hwnd, g_win32_app);
        return 0;
    }
    if ((msg == WM_KEYDOWN || msg == WM_KEYUP) && g_win32_app) {
        LiveKey k = K_NONE;
        switch ((int)wp) {
        case VK_ESCAPE:   k = K_ESC;   break;
        case 'Q':         k = K_QUIT;  break;
        case VK_SPACE:    k = K_SPACE; break;
        case 'R':         k = K_R;     break;
        case 'F':         k = K_F;     break;  /* v4: flashlight */
        case 'M':         k = K_M;     break;  /* v4: fog         */
        case 'B':         k = K_B;     break;  /* v4: snow        */
        case 'P':         k = K_P;     break;
        case 'X':         k = K_X;     break;  /* W95: audio mute */
        case 'Z':         k = K_Z;     break;  /* W95-P4b: cutscene mode */
        case 'D':         k = K_D;     break;  /* v15: dither */
        case 'N':         k = K_N;     break;  /* v4: night       */
        case 'S':         k = K_S;     break;
        case 'W':         k = K_W;     break;  /* v8: weather cycle   */
        case 'L':         k = K_L;     break;  /* v8: lightning       */
        case VK_LEFT:     k = K_LEFT;  break;
        case VK_RIGHT:    k = K_RIGHT; break;
        case VK_OEM_PLUS: case VK_ADD:       k = K_PLUS;  break;
        case VK_OEM_MINUS: case VK_SUBTRACT: k = K_MINUS; break;
        /* v9: world-mode selection keys */
        case VK_TAB:      k = K_TAB;   break;
        case VK_UP:       k = K_UP;    break;
        case VK_DOWN:     k = K_DOWN;  break;
        case VK_RETURN:   k = K_ENTER; break;
        case VK_OEM_4:    k = K_LBRK;  break;   /* '[' */
        case VK_OEM_6:    k = K_RBRK;  break;   /* ']' */
        case VK_OEM_COMMA:  k = K_COMMA;  break;
        case VK_OEM_PERIOD: k = K_PERIOD; break;
        case 'H':         k = K_H;     break;   /* HUD toggle */
        case 'Y':         k = K_R2TOGGLE; break; /* v23: extraViewMode */
        /* v49 (task 3): the runtime USER LIGHT keys */
        case 'I':         k = K_LFWD;   break;  /* light fwd   */
        case 'K':         k = K_LBACK;  break;  /* light back  */
        case 'J':         k = K_LLEFT;  break;  /* light left  */
        case 'O':         k = K_LRIGHT; break;  /* light right */
        case 'U':         k = K_LUP;    break;  /* light up    */
        case 'C':         k = K_LDOWN;  break;  /* light down  */
        case 'T':         k = K_LPITUP; break;  /* aim pitch up   */
        case 'G':         k = K_LPITDN; break;  /* aim pitch down */
        case 'A':         k = K_LYAWL;  break;  /* aim yaw left   */
        case 'E':         k = K_LYAWR;  break;  /* aim yaw right  */
        case '0': case '1': case '2': case '3': case '4':
        case '5': case '6': case '7': case '8': case '9':
            k = (LiveKey)(K_D0 + ((int)wp - '0'));
            break;
        default:
            /* v23: the configurable view-button key (default 'V') */
            if ((int)wp >= 'A' && (int)wp <= 'Z' &&
                (int)wp == g_r2_viewkey) k = K_VIEW;
            break;
        }
        if (k != K_NONE &&
            live_action(g_win32_app, k, msg == WM_KEYDOWN ? 1 : 0))
            DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* returns 1 if the window ran, 0 if window creation failed (headless) */
static int run_window_win32(LiveApp *A, int winW, int winH) {
    g_win32_app = A;
    SetProcessDPIAware();

    /* 1 ms Sleep granularity when winmm is around (optional) */
    void *winmm = sys_dlopen("winmm.dll");
    time_period_fn tbp = NULL, tep = NULL;
    if (winmm) {
        tbp = (time_period_fn)sys_dlsym(winmm, "timeBeginPeriod");
        tep = (time_period_fn)sys_dlsym(winmm, "timeEndPeriod");
        if (tbp) tbp(1u);
    }

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = live_wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hIcon = LoadIconA(NULL, IDI_APPLICATION);
    wc.lpszClassName = "SHFOGPOC_LIVE";
    RegisterClassA(&wc);

    RECT r;
    r.left = 0; r.top = 0; r.right = winW; r.bottom = winH;
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);

    live_title(A);
    HWND hwnd = CreateWindowA("SHFOGPOC_LIVE", A->title,
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              r.right - r.left, r.bottom - r.top,
                              NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        LOG_ERR("realtime: CreateWindow failed (err %lu)\n", GetLastError());
        if (tep) tep(1u);
        g_win32_app = NULL;
        return 0;
    }
    LOG_INFO("realtime: Win32 window %dx%d (render %dx%d, engine fog+snow, camtrack camera)\n",
           winW, winH, A->fb.w, A->fb.h);
    /* W104-A: THE WINDOWS AUDIO ROOT CAUSE — this backend never opened
     * any audio device (sh1_audio_device_open lived only in the SDL
     * path below), so "nothing comes out on Windows" even with SDL2
     * present. Open it HERE with the same contract: the sh1_audio.c
     * W104 fallback resolves SDL2.dll first, then the Windows-native
     * winmm waveOut (needs nothing shipped). Absent both = a silent
     * no-op, never an error — the run_window_sdl contract.          */
    if (sh1_audio_device_open(44100)) {
        char ast[192];
        sh1_audio_status(ast, (int)sizeof(ast));
        LOG_INFO("realtime: ambient bed audio ON (X mutes) — %s\n", ast);
    }
    else
        LOG_WARN("realtime: audio unavailable (no SDL2, no waveOut "
                "device) — silent\n");

    MSG msg;
    double prev = now_sec(), statT = 0;
    int frames = 0, quit = 0;
    while (!quit) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = 1; break; }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (quit) break;

        double t0 = now_sec();
        double dt = t0 - prev;
        prev = t0;
        /* W112-H: the BGM event clock HOLDS on pause — the cutscene
         * clock holds (playback_step at dt=0) and the Android twin
         * freezes the BGM on pause too (Sh1AudioPlayer.java:505); the
         * old raw-wall-dt form let the song outrun the held cutscene
         * (a growing song-vs-voiceline skew, total under a long pause).
         * The device top-up below KEEPS running (the queue must not
         * drain — the unpause pop class). */
        if (!A->play.paused) sh1_bgm_tick(dt);   /* W99-G: the KDT BGM event clock */
        sh1_audio_tick();   /* W104-A: the device top-up on the Windows path */
        /* v20: whole-tick 30 Hz lockstep (see live_advance) — the camera,
         * light pose and snow advance together on the engine tick grid,
         * and the between-tick output frames duplicate the tick state. */
        CamPose cp = live_advance(A, dt);
        if (live_done(A)) break;

        render_frame(&A->fb, &A->R, &cp);
        live_draw_overlay(A);          /* v9: HUD / mode browser (UI only) */
        fb_to_argb(&A->fb, A->argb);
        win32_present(hwnd, A);

        /* v22: pace FIRST (the full engine frame budget), then measure the
         * TRUE wall-clock frame period — the meter reports the actual
         * presentation rate (~30.0 at the authentic cadence), not the
         * busy render throughput that v20/v21 mislabeled "111 fps".   */
        live_pace(t0, A->maxFps > 0 ? 1.0 / A->maxFps : 0.0);
        double t1 = now_sec();
        frames++; statT += t1 - t0;
        if (statT >= 0.25) {
            A->play.fps = (double)frames / statT;
            frames = 0; statT = 0;
            live_title(A);
            SetWindowTextA(hwnd, A->title);
        }
    }

    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
        if (msg.message == WM_QUIT) break;
    sh1_audio_device_close();   /* W104-A: the Windows path closes too */
    g_win32_app = NULL;
    if (tep) tep(1u);
    live_save_final(A);
    return 1;
}

#else /* !defined(_WIN32) — SDL2 preferred, raw X11 fallback ---------- */

/* ------------------------------------------------------------------ */
/* SDL2 backend (dlopen) — upscaled window via SDL_RenderCopy          */
/* ------------------------------------------------------------------ */
typedef int (*sdl_init_t)(unsigned);
typedef void *(*sdl_createwin_t)(const char *, int, int, int, int, unsigned);
typedef void *(*sdl_createrend_t)(void *, int, unsigned);
typedef void *(*sdl_createtex_t)(void *, unsigned, int, int, int);
typedef int (*sdl_update_tex_t)(void *, const void *, int);
typedef int (*sdl_rendercopy_t)(void *, void *, const void *, const void *);
typedef void (*sdl_renderpresent_t)(void *);
typedef int (*sdl_pollevent_t)(void *);
typedef void (*sdl_settitle_t)(void *, const char *);

static LiveKey sdl_key(const unsigned char *ev) {
    unsigned sym, scan;
    memcpy(&sym, ev + 20, 4);     /* SDL_KeyboardEvent.keysym.sym      */
    memcpy(&scan, ev + 16, 4);    /* SDL_KeyboardEvent.keysym.scancode */
    if (sym == 27) return K_ESC;
    if (sym == 'q' || sym == 'Q') return K_QUIT;
    if (sym == ' ') return K_SPACE;
    if (sym == 'r' || sym == 'R') return K_R;
    if (sym == 'f' || sym == 'F') return K_F;   /* v4: flashlight (was fog) */
    if (sym == 'm' || sym == 'M') return K_M;   /* v4: fog (moved from F)   */
    if (sym == 'b' || sym == 'B') return K_B;   /* v4: snow (moved from N)  */
    if (sym == 'p' || sym == 'P') return K_P;
    if (sym == 'x' || sym == 'X') return K_X;   /* W95: audio mute */
    if (sym == 'z' || sym == 'Z') return K_Z;   /* W95-P4b: cutscene mode */
    if (sym == 'd' || sym == 'D') return K_D;   /* v15: dither */
    if (sym == 'n' || sym == 'N') return K_N;   /* v4: night sequence       */
    if (sym == 's' || sym == 'S') return K_S;
    if (sym == 'w' || sym == 'W') return K_W;   /* v8: weather cycle */
    if (sym == 'l' || sym == 'L') return K_L;   /* v8: lightning     */
    if (sym == '+' || sym == '=') return K_PLUS;
    if (sym == '-') return K_MINUS;
    if (scan == 80) return K_LEFT;   /* SDL_SCANCODE_LEFT  */
    if (scan == 79) return K_RIGHT;  /* SDL_SCANCODE_RIGHT */
    /* v9: world-mode selection keys */
    if (sym == '\t') return K_TAB;
    if (sym == '\r') return K_ENTER;
    if (sym == '[') return K_LBRK;
    if (sym == ']') return K_RBRK;
    if (sym == ',') return K_COMMA;
    if (sym == '.') return K_PERIOD;
    if (sym == 'h' || sym == 'H') return K_H;
    if (sym == 'y' || sym == 'Y') return K_R2TOGGLE;  /* v23: extraViewMode */
    /* v49 (task 3): the runtime USER LIGHT keys */
    if (sym == 'i' || sym == 'I') return K_LFWD;
    if (sym == 'k' || sym == 'K') return K_LBACK;
    if (sym == 'j' || sym == 'J') return K_LLEFT;
    if (sym == 'o' || sym == 'O') return K_LRIGHT;
    if (sym == 'u' || sym == 'U') return K_LUP;
    if (sym == 'c' || sym == 'C') return K_LDOWN;
    if (sym == 't' || sym == 'T') return K_LPITUP;
    if (sym == 'g' || sym == 'G') return K_LPITDN;
    if (sym == 'a' || sym == 'A') return K_LYAWL;
    if (sym == 'e' || sym == 'E') return K_LYAWR;
    /* v23: the configurable view-button key (default 'V') */
    if (sym == (unsigned)g_r2_viewkey ||
        sym == (unsigned)(g_r2_viewkey + ('a' - 'A'))) return K_VIEW;
    if (sym >= '0' && sym <= '9') return (LiveKey)(K_D0 + (int)(sym - '0'));
    if (scan == 82) return K_UP;     /* SDL_SCANCODE_UP    */
    if (scan == 81) return K_DOWN;   /* SDL_SCANCODE_DOWN  */
    return K_NONE;
}

/* returns 1 if the SDL2 window ran, 0 if SDL2 is unavailable/failed */
static int run_window_sdl(LiveApp *A, int winW, int winH) {
    if (getenv("FOGPOC_X11")) return 0;   /* debug: force the X11 path */
    void *so = sys_dlopen("libSDL2-2.0.so.0");
    if (!so) so = sys_dlopen("libSDL2.so");
    if (!so) so = sys_dlopen("SDL2.dll");
    if (!so) return 0;
    sdl_init_t init = (sdl_init_t)sys_dlsym(so, "SDL_Init");
    sdl_createwin_t createwin = (sdl_createwin_t)sys_dlsym(so, "SDL_CreateWindow");
    sdl_createrend_t createrend = (sdl_createrend_t)sys_dlsym(so, "SDL_CreateRenderer");
    sdl_createtex_t createtex = (sdl_createtex_t)sys_dlsym(so, "SDL_CreateTexture");
    sdl_update_tex_t updatetex = (sdl_update_tex_t)sys_dlsym(so, "SDL_UpdateTexture");
    sdl_rendercopy_t rendercopy = (sdl_rendercopy_t)sys_dlsym(so, "SDL_RenderCopy");
    sdl_renderpresent_t present = (sdl_renderpresent_t)sys_dlsym(so, "SDL_RenderPresent");
    sdl_pollevent_t pollevent = (sdl_pollevent_t)sys_dlsym(so, "SDL_PollEvent");
    sdl_settitle_t settitle = (sdl_settitle_t)sys_dlsym(so, "SDL_SetWindowTitle");
    if (!init || !createwin || !createrend || !createtex || !updatetex ||
        !rendercopy || !present || !pollevent) return 0;
    if (init(0x20u /*SDL_INIT_VIDEO*/) != 0) return 0;

    live_title(A);
    void *win = createwin(A->title, 0x1FFF0000u, 0x1FFF0000u, winW, winH, 0u);
    if (!win) return 0;
    void *rend = createrend(win, -1, 0u);
    if (!rend) return 0;
    void *tex = createtex(rend, 0x16362004u /*ARGB8888*/, A->fb.w, A->fb.h,
                          0x1u /*STREAMING*/);
    if (!tex) return 0;
    LOG_INFO("realtime: SDL2 window %dx%d (render %dx%d, engine fog+snow, camtrack camera)\n",
           winW, winH, A->fb.w, A->fb.h);
    /* W95: the dynamic SDL2 audio device (the same dlopen contract as
     * the window itself: absent SDL2 audio = a silent no-op). */
    if (sh1_audio_device_open(44100)) {
        char ast[192];
        sh1_audio_status(ast, (int)sizeof(ast));
        LOG_INFO("realtime: ambient bed audio ON (X mutes) — %s\n", ast);
    }
    else
        LOG_WARN("realtime: audio unavailable (no SDL2 audio "
                "device) — silent\n");

    double prev = now_sec(), statT = 0;
    int frames = 0, quit = 0;
    /* v23 test facility (FOGPOC_R2TEST=1): the scripted key sequence
     * V-down @10, RIGHT-down @25, RIGHT-up @55, V-up @70 — drives the
     * REAL live_action path (the same code the window key events take)
     * and prints the R2 state transitions. Deterministic integration
     * test of the interactive feature; no engine math touched.        */
    int r2test = getenv("FOGPOC_R2TEST") ? 1 : 0;
    int r2testV = 0, r2testR = 0;
    int r2testN = 0;               /* its own frame counter (`frames` is
                                     * the 0.25s stat-window counter that
                                     * resets before reaching 10)         */
    /* v38 test facility (FOGPOC_RESTARTTEST=1): frame 60 fires the REAL
     * live_action(K_R) restart path (the same code the window key events
     * take) — deterministic integration test of the v38 SH1X driver-state
     * reset (R must return the propAnims to engine-fresh, not carry the
     * previous session's angles over). Pair with FOGPOC_HUDSNAP for the
     * before/after frames; no engine math touched.                        */
    int rtTest = getenv("FOGPOC_RESTARTTEST") ? 1 : 0;
    int rtFired = 0;
    /* W95-P4b test facility (FOGPOC_CUTTEST=1): the scripted key sequence
     * Z-arm @10, SPACE pause @20, RIGHT scrub +1s @25, UP rate 2x @30,
     * LEFT scrub -1s @35, SPACE unpause @40, TAB browser @50, Z disarm
     * @70 — drives the REAL live_action path (the same code the window
     * key events take) and prints the cutscene state transitions.
     * Deterministic integration test of the interactive feature; no
     * engine math touched. Pair with FOGPOC_HUDSNAP for the HUD/browser
     * captures (the HUD line + the CUTSCENES rows).                     */
    int cutTest = getenv("FOGPOC_CUTTEST") ? 1 : 0;
    /* W102 A3 test facility (FOGPOC_LIGHTTEST=1): the scripted key
     * sequence SPACE pause @10, T aim-up @13, held-check @16 — drives the
     * REAL live_action path (the same code the window key events take)
     * and prints the env light pose around the PAUSED aim press: the
     * A3-F1 gate (user_light_aim must refresh the mesh-light pose while
     * paused, the user_light_nudge A3-4 discipline). Deterministic
     * integration test of the interactive feature; no engine math
     * touched. */
    int ltTest = getenv("FOGPOC_LIGHTTEST") ? 1 : 0;
    int ltAim[3] = {0,0,0};
    while (!quit) {
        sh1_audio_tick();      /* W95: the ambient bed top-up (150 ms) */
        if (cutTest) {
            /* B4-F10 note: the scripted presses model a REAL key — the
             * down edge + the release — so the live_action edge filter
             * (the OS-repeat suppressor) sees two distinct presses, not
             * a held key's repeat stream. */
            if (r2testN == 10 && !A->ovr.cut) {
                live_action(A, K_Z, 1); live_action(A, K_Z, 0);
                printf("[cuttest] frame 10: Z armed -> cut=%s timerQ12=%d "
                       "rate=%gx\n", A->ovr.cut ? "ON" : "OFF",
                       g_cutPlayer.timerQ12,
                       (double)g_cutPlayer.rateQ12 / 4096.0);
            }
            if (r2testN == 20 && !A->play.paused) {
                live_action(A, K_SPACE, 1); live_action(A, K_SPACE, 0);
                printf("[cuttest] frame 20: SPACE -> paused=%d (the DMS "
                       "timer holds)\n", A->play.paused);
            }
            if (r2testN == 25) {
                int32_t before = g_cutPlayer.timerQ12;
                live_action(A, K_RIGHT, 1); live_action(A, K_RIGHT, 0);
                printf("[cuttest] frame 25: RIGHT scrub -> timerQ12 %d -> %d "
                       "(+1 s = +rateQ12 Q12 frames)\n", before,
                       g_cutPlayer.timerQ12);
            }
            if (r2testN == 30) {
                live_action(A, K_UP, 1); live_action(A, K_UP, 0);
                printf("[cuttest] frame 30: UP -> rate %gx\n",
                       (double)g_cutPlayer.rateQ12 / 4096.0);
            }
            if (r2testN == 35) {
                int32_t before = g_cutPlayer.timerQ12;
                live_action(A, K_LEFT, 1); live_action(A, K_LEFT, 0);
                printf("[cuttest] frame 35: LEFT scrub -> timerQ12 %d -> %d\n",
                       before, g_cutPlayer.timerQ12);
            }
            if (r2testN == 40 && A->play.paused) {
                live_action(A, K_SPACE, 1); live_action(A, K_SPACE, 0);
                printf("[cuttest] frame 40: SPACE -> paused=%d (resumed)\n",
                       A->play.paused);
            }
            if (r2testN == 50 && !A->menuOpen) {
                live_action(A, K_TAB, 1); live_action(A, K_TAB, 0);
                printf("[cuttest] frame 50: TAB -> browser open, %d DMS "
                       "rows\n", A->cutDmsCount);
            }
            if (r2testN == 70 && A->ovr.cut) {
                live_action(A, K_Z, 1); live_action(A, K_Z, 0);
                printf("[cuttest] frame 70: Z disarmed -> cut=%s "
                       "useFixed=%d (the pre-arm camera)\n",
                       A->ovr.cut ? "ON" : "OFF", A->ovr.useFixed);
            }
            /* B1-F1 regression: the FAILED runtime re-arm — the browser's
             * own live_cutscene_arm on a junk .DMS must refuse WITHOUT
             * crashing (the old form freed+zeroed the live file and the
             * next tick dereferenced the zeroed DMS: the wild SEGV) */
            if (r2testN == 85) {
                live_action(A, K_Z, 1); live_action(A, K_Z, 0);
                printf("[cuttest] frame 85: re-armed for the junk-file "
                       "test (cut=%s)\n", A->ovr.cut ? "ON" : "OFF");
                live_cutscene_arm(A, "input/anim/BAD.DMS", "BAD.DMS");
                printf("[cuttest] frame 85: junk arm refused, cut=%s "
                       "(still the OPEN cutscene, no crash)\n",
                       A->ovr.cut ? "ON" : "OFF");
            }
        }
        if (ltTest) {
            if (r2testN == 10 && !A->play.paused) {
                live_action(A, K_SPACE, 1); live_action(A, K_SPACE, 0);
                printf("[lighttest] frame 10: SPACE -> paused=%d; light "
                       "dir=(%d,%d,%d) pos=(%d,%d,%d)\n", A->play.paused,
                       A->env.light.dir[0], A->env.light.dir[1],
                       A->env.light.dir[2], A->env.light.pos[0],
                       A->env.light.pos[1], A->env.light.pos[2]);
            }
            if (r2testN == 13) {
                ltAim[0] = A->env.light.dir[0];
                ltAim[1] = A->env.light.dir[1];
                ltAim[2] = A->env.light.dir[2];
                live_action(A, K_LPITUP, 1); live_action(A, K_LPITUP, 0);
                printf("[lighttest] frame 13: T (paused=%d) rot=(%.1f,%.1f) "
                       "dir %d,%d,%d -> %d,%d,%d %s\n", A->play.paused,
                       (double)g_userLightRot[0], (double)g_userLightRot[1],
                       ltAim[0], ltAim[1], ltAim[2],
                       A->env.light.dir[0], A->env.light.dir[1],
                       A->env.light.dir[2],
                       (A->env.light.dir[0] != ltAim[0] ||
                        A->env.light.dir[1] != ltAim[1] ||
                        A->env.light.dir[2] != ltAim[2])
                           ? "[REFRESHED — A3-F1 PASS]"
                           : "[STALE — A3-F1 FAIL]");
            }
            if (r2testN == 16) {
                printf("[lighttest] frame 16 (held, paused=%d): dir=(%d,%d,%d)"
                       " %s\n", A->play.paused,
                       A->env.light.dir[0], A->env.light.dir[1],
                       A->env.light.dir[2],
                       (A->env.light.dir[0] != ltAim[0] ||
                        A->env.light.dir[1] != ltAim[1] ||
                        A->env.light.dir[2] != ltAim[2])
                           ? "[still the refreshed pose]" : "[REVERTED — FAIL]");
                live_action(A, K_SPACE, 1); live_action(A, K_SPACE, 0);
                printf("[lighttest] frame 16: SPACE -> paused=%d (resume)\n",
                       A->play.paused);
            }
            if (r2testN == 18) {
                /* LIVE aim (unpaused): the per-tick sh_env_update_pose must
                 * consume the now-authored rot (A3-F1b: the GLB-default
                 * flag was the live-path kill). */
                ltAim[0] = A->env.light.dir[0];
                ltAim[1] = A->env.light.dir[1];
                ltAim[2] = A->env.light.dir[2];
                live_action(A, K_LPITDN, 1); live_action(A, K_LPITDN, 0);
                printf("[lighttest] frame 18: G live (paused=%d) "
                       "rot=(%.1f,%.1f) dir %d,%d,%d -> %d,%d,%d %s\n",
                       A->play.paused,
                       (double)g_userLightRot[0], (double)g_userLightRot[1],
                       ltAim[0], ltAim[1], ltAim[2],
                       A->env.light.dir[0], A->env.light.dir[1],
                       A->env.light.dir[2],
                       (A->env.light.dir[0] != ltAim[0] ||
                        A->env.light.dir[1] != ltAim[1] ||
                        A->env.light.dir[2] != ltAim[2])
                           ? "[LIVE-AIM PASS]"
                           : "[STALE — ticks will catch up; see frame 21]");
            }
            if (r2testN == 21) {
                printf("[lighttest] frame 21: dir=(%d,%d,%d) %s\n",
                       A->env.light.dir[0], A->env.light.dir[1],
                       A->env.light.dir[2],
                       (A->env.light.dir[0] != ltAim[0] ||
                        A->env.light.dir[1] != ltAim[1] ||
                        A->env.light.dir[2] != ltAim[2])
                           ? "[LIVE-AIM PASS (post-tick)]" : "[LIVE-AIM FAIL]");
                quit = 1;
            }
        }
        if (rtTest && !rtFired && r2testN == 60) {
            rtFired = 1;
            double before = A->play.sessionT;
            live_action(A, K_R, 1);
            printf("[restarttest] frame 60: K_R fired (sessionT was "
                   "%.3f, now %.3f)\n", before, A->play.sessionT);
        }
        if (r2test) {
            if (r2testN == 10 && !r2testV) {
                r2testV = 1; live_action(A, K_VIEW, 1);
            }
            if (r2testN == 25 && !r2testR) {
                r2testR = 1; live_action(A, K_RIGHT, 1);
            }
            if (r2testN == 55 && r2testR) {
                r2testR = 0; live_action(A, K_RIGHT, 0);
            }
            if (r2testN == 70 && r2testV) {
                r2testV = 0; live_action(A, K_VIEW, 0);
                printf("[r2test] frame 70: released; headYaw=%+.2fdeg "
                       "viewYaw=%+.2fdeg\n",
                       (double)A->r2.headYaw * 360.0 / 4096.0,
                       (double)A->r2.viewYaw * 360.0 / 4096.0);
            }
            if (r2testN == 130 || r2testN == 150 || r2testN == 190 ||
                r2testN == 240) {
                printf("[r2test] frame %d: returning=%d active=%d "
                       "headYaw=%+.2fdeg viewYaw=%+.2fdeg\n",
                       r2testN, A->r2.returning, A->r2.active,
                       (double)A->r2.headYaw * 360.0 / 4096.0,
                       (double)A->r2.viewYaw * 360.0 / 4096.0);
            }
        }
        unsigned char ev[64];
        while (pollevent(ev)) {
            unsigned etype;
            memcpy(&etype, ev, 4);
            if (etype == 0x100 /*SDL_QUIT*/) { quit = 1; break; }
            if (etype == 0x300 /*SDL_KEYDOWN*/ || etype == 0x301 /*SDL_KEYUP*/) {
                LiveKey k = sdl_key(ev);
                if (k != K_NONE && live_action(A, k, etype == 0x300))
                    { quit = 1; break; }
            }
        }
        if (quit) break;

        double t0 = now_sec();
        double dt = t0 - prev;
        prev = t0;
        /* W112-H: the BGM event clock HOLDS on pause — the cutscene
         * clock holds (playback_step at dt=0) and the Android twin
         * freezes the BGM on pause too (Sh1AudioPlayer.java:505); the
         * old raw-wall-dt form let the song outrun the held cutscene
         * (a growing song-vs-voiceline skew, total under a long pause).
         * The device top-up below KEEPS running (the queue must not
         * drain — the unpause pop class). */
        if (!A->play.paused) sh1_bgm_tick(dt);   /* W99-G: the KDT BGM event clock */
        /* v20: whole-tick 30 Hz lockstep — same as the Win32 loop above */
        sh1_perf_enter(SH1_PERF_FRAME);   /* W128-F: the frame wall (the freeze meter) */
        sh1_perf_enter(SH1_PERF_ADVANCE);
        CamPose cp = live_advance(A, dt);
        sh1_perf_exit();
        if (live_done(A)) {
            sh1_perf_exit();   /* FRAME (the terminal frame) */
            sh1_perf_frame((now_sec() - t0) * 1000.0);   /* W146: the terminal frame joins the histogram — the benchmark loop's law */
            break;
        }

        sh1_perf_enter(SH1_PERF_RENDER);
        render_frame(&A->fb, &A->R, &cp);
        sh1_perf_exit();
        live_draw_overlay(A);          /* v9: HUD / mode browser (UI only) */
        /* v23 test facility (FOGPOC_HUDSNAP=N): write the Nth presented
         * frame WITH the HUD overlay to shots/hudsnap_N.png — deterministic
         * HUD capture for the verification battery. UI plumbing only.   */
        {
            static int hudSnapN = -2;
            if (hudSnapN == -2)
                hudSnapN = getenv("FOGPOC_HUDSNAP") ?
                           atoi(getenv("FOGPOC_HUDSNAP")) : -1;
            if (hudSnapN >= 0) {
                static int hudSnapCnt = 0;
                if (hudSnapCnt == hudSnapN) {
                    ensure_dir_simple("shots");
                    char fn[64];
                    snprintf(fn, sizeof(fn), "shots/hudsnap_%d.png", hudSnapN);
                    if (write_frame_png(fn, &A->fb))   /* W78 */
                        LOG_INFO("wrote %s (HUD frame %d)\n", fn, hudSnapN);
                    hudSnapN = -1;     /* one shot per run */
                }
                hudSnapCnt++;
            }
        }
        fb_to_argb(&A->fb, A->argb);
        updatetex(tex, A->argb, A->fb.w * 4);
        rendercopy(rend, tex, NULL, NULL);
        present(rend);

        /* v22: pace FIRST, then measure — true presentation rate (see
         * live_pace): the SDL path reports the same ~30.0 as Win32/X11. */
        double perfPre = now_sec();
        sh1_perf_exit();   /* W128-F: FRAME — before the pace sleep */
        sh1_perf_frame((perfPre - t0) * 1000.0);   /* W128-F: histogram */
        live_pace(t0, A->maxFps > 0 ? 1.0 / A->maxFps : 0.0);
        double t1 = now_sec();
        frames++; statT += t1 - t0;
        if (r2test || rtTest || cutTest || ltTest) r2testN++;
        if (statT >= 0.25) {
            A->play.fps = (double)frames / statT;
            frames = 0; statT = 0;
            live_title(A);
            if (settitle) settitle(win, A->title);
        }
    }
    live_save_final(A);
    sh1_audio_device_close();   /* W95: the SDL2 audio device */
    return 1;
}

/* ------------------------------------------------------------------ */
/* Raw X11 backend (dlopen) — no SDL2 required, window at render res   */
/* ------------------------------------------------------------------ */
typedef void *(*x11_open_t)(const char *);
typedef int (*x11_close_t)(void *);
typedef int (*x11_screen_t)(void *);
typedef unsigned long (*x11_root_t)(void *);
typedef void *(*x11_visual_t)(void *, int);
typedef int (*x11_depth_t)(void *, int);
typedef unsigned long (*x11_createwin_t)(void *, unsigned long, int, int,
                                         unsigned, unsigned, unsigned,
                                         unsigned long, unsigned long);
typedef int (*x11_storename_t)(void *, unsigned long, const char *);
typedef unsigned long (*x11_intern_t)(void *, const char *, int);
typedef int (*x11_setprot_t)(void *, unsigned long, unsigned long *, int);
typedef int (*x11_selectinput_t)(void *, unsigned long, long);
typedef int (*x11_map_t)(void *, unsigned long);
typedef void *(*x11_creategc_t)(void *, unsigned long, unsigned long, void *);
typedef void *(*x11_createimg_t)(void *, void *, unsigned, int, int, char *,
                                 unsigned, unsigned, int, int);
typedef int (*x11_putimg_t)(void *, unsigned long, void *, void *,
                            int, int, int, int, unsigned, unsigned);
typedef int (*x11_flush_t)(void *);
typedef int (*x11_pending_t)(void *);
typedef int (*x11_nextev_t)(void *, void *);
typedef int (*x11_lookup_t)(void *, char *, int, unsigned long *, void *);

/* LP64 XImage field offsets we patch after XCreateImage */
typedef struct {
    int width, height, xoffset, format;
    char *data;                        /* @16 */
    int byte_order, bitmap_unit, bitmap_bit_order, bitmap_pad, depth;
    int bytes_per_line, bits_per_pixel; /* @44, @48 */
    unsigned long red_mask, green_mask, blue_mask; /* @56,64,72 */
} XImageHdr;

static LiveKey x11_key(unsigned long keysym) {
    if (keysym == 0xff1b) return K_ESC;        /* XK_Escape */
    if (keysym == 'q' || keysym == 'Q') return K_QUIT;
    if (keysym == ' ') return K_SPACE;
    if (keysym == 'r' || keysym == 'R') return K_R;
    if (keysym == 'f' || keysym == 'F') return K_F;   /* v4: flashlight */
    if (keysym == 'm' || keysym == 'M') return K_M;   /* v4: fog         */
    if (keysym == 'x' || keysym == 'X') return K_X;   /* W95: audio mute */
    if (keysym == 'z' || keysym == 'Z') return K_Z;   /* W95-P4b: cutscene mode */
    if (keysym == 'b' || keysym == 'B') return K_B;   /* v4: snow        */
    if (keysym == 'p' || keysym == 'P') return K_P;
    if (keysym == 'd' || keysym == 'D') return K_D; /* v15: dither */
    if (keysym == 'n' || keysym == 'N') return K_N;   /* v4: night       */
    if (keysym == 's' || keysym == 'S') return K_S;
    if (keysym == 'w' || keysym == 'W') return K_W; /* v8: weather cycle */
    if (keysym == 'l' || keysym == 'L') return K_L; /* v8: lightning     */
    if (keysym == '+' || keysym == '=') return K_PLUS;
    if (keysym == '-') return K_MINUS;
    if (keysym == 0xff51) return K_LEFT;       /* XK_Left   */
    if (keysym == 0xff53) return K_RIGHT;      /* XK_Right  */
    /* v9: world-mode selection keys */
    if (keysym == 0xff09) return K_TAB;        /* XK_Tab    */
    if (keysym == 0xff0d) return K_ENTER;      /* XK_Return */
    if (keysym == 0xff52) return K_UP;         /* XK_Up     */
    if (keysym == 0xff54) return K_DOWN;       /* XK_Down   */
    if (keysym == '[') return K_LBRK;
    if (keysym == ']') return K_RBRK;
    if (keysym == ',') return K_COMMA;
    if (keysym == '.') return K_PERIOD;
    if (keysym == 'h' || keysym == 'H') return K_H;
    if (keysym == 'y' || keysym == 'Y') return K_R2TOGGLE; /* v23: extraViewMode */
    /* v49 (task 3): the runtime USER LIGHT keys */
    if (keysym == 'i' || keysym == 'I') return K_LFWD;
    if (keysym == 'k' || keysym == 'K') return K_LBACK;
    if (keysym == 'j' || keysym == 'J') return K_LLEFT;
    if (keysym == 'o' || keysym == 'O') return K_LRIGHT;
    if (keysym == 'u' || keysym == 'U') return K_LUP;
    if (keysym == 'c' || keysym == 'C') return K_LDOWN;
    if (keysym == 't' || keysym == 'T') return K_LPITUP;
    if (keysym == 'g' || keysym == 'G') return K_LPITDN;
    if (keysym == 'a' || keysym == 'A') return K_LYAWL;
    if (keysym == 'e' || keysym == 'E') return K_LYAWR;
    /* v23: the configurable view-button key (default 'V') */
    if (keysym == (unsigned long)g_r2_viewkey ||
        keysym == (unsigned long)(g_r2_viewkey + ('a' - 'A'))) return K_VIEW;
    if (keysym >= '0' && keysym <= '9')
        return (LiveKey)(K_D0 + (int)(keysym - '0'));
    return K_NONE;
}

/* returns 1 if the X11 window ran, 0 if X11 is unavailable/failed */
static int run_window_x11(LiveApp *A) {
    void *so = sys_dlopen("libX11.so.6");
    if (!so) so = sys_dlopen("libX11.so");
    if (!so) return 0;
    x11_open_t pOpen = (x11_open_t)sys_dlsym(so, "XOpenDisplay");
    x11_close_t pClose = (x11_close_t)sys_dlsym(so, "XCloseDisplay");
    x11_screen_t pScreen = (x11_screen_t)sys_dlsym(so, "XDefaultScreen");
    x11_root_t pRoot = (x11_root_t)sys_dlsym(so, "XDefaultRootWindow");
    x11_visual_t pVisual = (x11_visual_t)sys_dlsym(so, "XDefaultVisual");
    x11_depth_t pDepth = (x11_depth_t)sys_dlsym(so, "XDefaultDepth");
    x11_createwin_t pCreateWin = (x11_createwin_t)sys_dlsym(so, "XCreateSimpleWindow");
    x11_storename_t pStoreName = (x11_storename_t)sys_dlsym(so, "XStoreName");
    x11_intern_t pIntern = (x11_intern_t)sys_dlsym(so, "XInternAtom");
    x11_setprot_t pSetProt = (x11_setprot_t)sys_dlsym(so, "XSetWMProtocols");
    x11_selectinput_t pSelectInput = (x11_selectinput_t)sys_dlsym(so, "XSelectInput");
    x11_map_t pMap = (x11_map_t)sys_dlsym(so, "XMapWindow");
    x11_creategc_t pCreateGC = (x11_creategc_t)sys_dlsym(so, "XCreateGC");
    x11_createimg_t pCreateImg = (x11_createimg_t)sys_dlsym(so, "XCreateImage");
    x11_putimg_t pPutImg = (x11_putimg_t)sys_dlsym(so, "XPutImage");
    x11_flush_t pFlush = (x11_flush_t)sys_dlsym(so, "XFlush");
    x11_pending_t pPending = (x11_pending_t)sys_dlsym(so, "XPending");
    x11_nextev_t pNextEv = (x11_nextev_t)sys_dlsym(so, "XNextEvent");
    x11_lookup_t pLookup = (x11_lookup_t)sys_dlsym(so, "XLookupString");
    if (!pOpen || !pClose || !pScreen || !pRoot || !pVisual || !pDepth ||
        !pCreateWin || !pStoreName || !pIntern || !pSetProt || !pSelectInput ||
        !pMap || !pCreateGC || !pCreateImg || !pPutImg || !pFlush ||
        !pPending || !pNextEv || !pLookup) return 0;

    void *d = pOpen(NULL);
    if (!d) return 0;
    int scr = pScreen(d);
    int depth = pDepth(d, scr);
    if (depth != 24 && depth != 32) { pClose(d); return 0; }
    unsigned long root = pRoot(d);
    void *visual = pVisual(d, scr);
    /* W78: --aspect43 — the raw X11 path cannot stretch (XPutImage is 1:1),
     * so under the flag the window opens at the 4:3 PRESENTATION size and
     * every frame is nearest-scaled into a dedicated buffer (the same
     * mapping as the PNG — the window shows exactly the PNG's pixels).
     * Without the flag nothing changes (the window at render res).        */
    int pw = A->fb.w, ph = A->fb.h;
    uint32_t *pres = NULL;
    if (g_presentW > 0 && g_presentH > 0) {
        pres = (uint32_t *)malloc((size_t)g_presentW * (size_t)g_presentH * 4);
        if (pres) { pw = g_presentW; ph = g_presentH; }
    }
    uint32_t *pix = pres ? pres : A->argb;
    unsigned long win = pCreateWin(d, root, 0, 0, (unsigned)pw,
                                   (unsigned)ph, 0, 0, 0);
    if (!win) { free(pres); pClose(d); return 0; }

    live_title(A);
    pStoreName(d, win, A->title);
    unsigned long wmDel = pIntern(d, "WM_DELETE_WINDOW", 0);
    if (wmDel) pSetProt(d, win, &wmDel, 1);
    pSelectInput(d, win, 1L /*KeyPressMask*/ | (1L << 1) /*KeyReleaseMask*/);
    void *gc = pCreateGC(d, win, 0, NULL);
    void *img = pCreateImg(d, visual, (unsigned)depth, 2 /*ZPixmap*/, 0,
                           (char *)pix, (unsigned)pw, (unsigned)ph,
                           32, pw * 4);
    if (!gc || !img) { free(pres); pClose(d); return 0; }
    /* XCreateImage leaves the RGB masks zeroed — patch them for our
     * 32-bpp LSB BGRX layout (matches fb_to_argb packing exactly)      */
    XImageHdr *im = (XImageHdr *)img;
    im->byte_order = 0;                 /* LSBFirst */
    im->red_mask = 0xFF0000UL;
    im->green_mask = 0xFF00UL;
    im->blue_mask = 0xFFUL;
    pMap(d, win);
    pFlush(d);
    LOG_INFO("realtime: X11 window %dx%d (engine fog+snow, camtrack camera%s)\n",
           pw, ph, pres ? ", the 4:3 presentation of the 320x224 raster" : "");
    /* v50 (C-F3): the X11 fallback NEVER opened an audio device — the
     * W105 sh1_audio_tick() below was dead code (no SDL2 VIDEO on this
     * path does not mean no AUDIO: the SDL path only reaches its open
     * after the window succeeds, and every SDL failure return funnels
     * here with g_audiodev==0 — the fallback was a silent-audio path).
     * The same silent-no-op contract as the win32/SDL loops: try the
     * device, print the status, re-print on failure. */
    if (sh1_audio_device_open(44100)) {
        char ast[192];
        sh1_audio_status(ast, (int)sizeof(ast));
        LOG_INFO("realtime: ambient bed audio ON (X mutes) — %s\n", ast);
    }
    else
        LOG_WARN("realtime: audio unavailable (no SDL2, no waveOut "
                "device) — silent\n");

    unsigned char ev[256];
    double prev = now_sec(), statT = 0;
    int frames = 0, alive = 1;
    while (alive) {
        while (pPending(d)) {
            pNextEv(d, ev);
            int etype;
            memcpy(&etype, ev, 4);
            if (etype == 33 /*ClientMessage*/) {
                unsigned long atom;
                memcpy(&atom, ev + 56, 8);       /* data.l[0] */
                if (atom == wmDel) alive = 0;
            } else if (etype == 2 /*KeyPress*/ || etype == 3 /*KeyRelease*/) {
                char buf[8] = {0};
                unsigned long keysym = 0;
                pLookup((void *)ev, buf, (int)sizeof buf, &keysym, NULL);
                LiveKey k = x11_key(keysym);
                if (k != K_NONE && live_action(A, k, etype == 2)) alive = 0;
            }
        }
        double t0 = now_sec();
        double dt = t0 - prev;
        prev = t0;
        /* W112-H: the BGM event clock HOLDS on pause — the cutscene
         * clock holds (playback_step at dt=0) and the Android twin
         * freezes the BGM on pause too (Sh1AudioPlayer.java:505); the
         * old raw-wall-dt form let the song outrun the held cutscene
         * (a growing song-vs-voiceline skew, total under a long pause).
         * The device top-up below KEEPS running (the queue must not
         * drain — the unpause pop class). */
        if (!A->play.paused) sh1_bgm_tick(dt);   /* W99-G: the KDT BGM event clock */
        sh1_audio_tick();   /* W105: the device top-up on the X11 path — the
                            * W104-audit finding: bgm_tick without the device
                            * top-up starves the queue on the no-SDL2 loop */
        /* v20: whole-tick 30 Hz lockstep — same as the Win32 loop above */
        sh1_perf_enter(SH1_PERF_FRAME);   /* W128-F: the frame wall (the freeze meter) */
        sh1_perf_enter(SH1_PERF_ADVANCE);
        CamPose cp = live_advance(A, dt);
        sh1_perf_exit();
        if (live_done(A)) {
            sh1_perf_exit();   /* FRAME (the terminal frame) */
            sh1_perf_frame((now_sec() - t0) * 1000.0);   /* W146: the terminal frame joins the histogram — the benchmark loop's law */
            break;
        }

        sh1_perf_enter(SH1_PERF_RENDER);
        render_frame(&A->fb, &A->R, &cp);
        sh1_perf_exit();
        live_draw_overlay(A);          /* v9: HUD / mode browser (UI only) */
        fb_to_argb(&A->fb, A->argb);
        if (pres) present_argb_nearest(&A->fb, A->argb, pw, ph, pres);   /* W78 */
        pPutImg(d, win, gc, img, 0, 0, 0, 0, (unsigned)pw, (unsigned)ph);
        pFlush(d);

        /* v22: pace FIRST, then measure — true presentation rate. */
        double perfPre = now_sec();
        sh1_perf_exit();   /* W128-F: FRAME — before the pace sleep */
        sh1_perf_frame((perfPre - t0) * 1000.0);   /* W128-F: histogram */
        live_pace(t0, A->maxFps > 0 ? 1.0 / A->maxFps : 0.0);
        double t1 = now_sec();
        frames++; statT += t1 - t0;
        if (statT >= 0.25) {
            A->play.fps = (double)frames / statT;
            frames = 0; statT = 0;
            live_title(A);
            pStoreName(d, win, A->title);
        }
    }
    sh1_audio_device_close();  /* v50 C-F3: the X11 path closes too */
    pClose(d);
    live_save_final(A);
    free(pres);
    return 1;
}
#endif /* platform backends */

/* ------------------------------------------------------------------ */
/* realtime dispatcher + headless benchmark                            */
/* ------------------------------------------------------------------ */
#ifdef LIVELY_PLAYER

/* S26 audit C2-1: g_drWaveIdx/g_drWaveClut (dr_wave_data.h) are the
 * compiled-in DEFAULTS that the SH1X.envEffects.waterRefract payload
 * overrides IN PLACE at scene load (one-way). This SEAM-owned pristine
 * snapshot + restore lets the LIVE SCENE SWITCH reset a payload-less
 * room to the defaults exactly like that room's fresh boot. The
 * snapshot is taken in the arg pre-scan (R4) BEFORE the boot scene
 * loads (the only seam point that runs ahead of scene_load_glb).     */
static unsigned char  g_lp_drWaveIdxPristine[64][128];
static unsigned short g_lp_drWaveClutPristine[2][16];
static int g_lp_drWavePristineSaved = 0;

static void lp_drwave_snapshot(void) {
    if (!g_lp_drWavePristineSaved) {
        memcpy(g_lp_drWaveIdxPristine, g_drWaveIdx, sizeof(g_lp_drWaveIdxPristine));
        memcpy(g_lp_drWaveClutPristine, g_drWaveClut, sizeof(g_lp_drWaveClutPristine));
        g_lp_drWavePristineSaved = 1;
    }
}

static void lp_drwave_default(void) {
    if (!g_lp_drWavePristineSaved) return;   /* no snapshot: nothing to restore */
    memcpy(g_drWaveIdx, g_lp_drWaveIdxPristine, sizeof(g_drWaveIdx));
    memcpy(g_drWaveClut, g_lp_drWaveClutPristine, sizeof(g_drWaveClut));
}

/* the seam's 3 path probes (boot scene / boot camdat / live scene switch)
 * build their separator through LP_SEP — always '/', the CRT-legal form
 * on BOTH platforms (mingw/ucrt fopen+stat accept it; the C# host passes
 * a backslashed --wallpaper-path and the mixed result still opens).
 * W87-K: the old '\' value silently killed the mapLink neighbor merge
 * on the shipped Windows exe — sh1x_load_neighbors (sh1_sh1x_ot.c) splits
 * the neighbor dir with strrchr(dir, '/') and falls back to "." (CWD)
 * when it finds no '/', so every probe missed (the wallpaper dir holds
 * the neighbor GLBs, the CWD plugins\sh1 does not) and aim 6 streamed
 * nothing. One source, both platforms, no #ifdef at the use sites.    */
#define LP_SEP "/"


#if !defined(_WIN32)
/* ---- LP_POSIX_STUB: the minimal Win32-alike surface for the seam on  --
 * non-Win32 TEST builds only (the shipped exe is Windows; this whole
 * block is compiled out there). Types + no-op window/present + a
 * pthread-backed CreateThread so lp_stdin_thread and the IPC contract
 * run verbatim under the Linux harness. Zero engine impact.            */
#define LP_POSIX_STUB 1
typedef void *HWND;        typedef void *HDC;
typedef unsigned long DWORD; typedef void *LPVOID;
typedef void *WPARAM;      typedef void *LPARAM;
typedef long LRESULT;      typedef unsigned UINT;
typedef void *HANDLE;
typedef void *HMODULE; typedef void *FARPROC;
typedef struct { unsigned style; void *lpfnWndProc; void *hInstance;
                 const char *lpszClassName; } WNDCLASSA;
typedef struct { unsigned message; } MSG;
typedef struct { long left, top, right, bottom; } RECT;
typedef struct { long bmWidth, bmHeight; } STUB_BMIH;
typedef struct { STUB_BMIH bmiHeader; } BITMAPINFO;
#define WINAPI
#define CALLBACK
typedef unsigned (WINAPI *time_period_fn)(unsigned);
typedef struct { int dummy; } PAINTSTRUCT;
#define PM_REMOVE 1
#define CS_OWNDC 1
#define WS_POPUP 0x80000000ul
#define WS_VISIBLE 0x10000000ul
#define BI_RGB 0
#define DIB_RGB_COLORS 0
#define SRCCOPY 0x00CC0020ul
#define COLORONCOLOR 3
#define GetModuleHandleA(x) ((void *)0)
#define RegisterClassA(wc) ((void)(wc), 1)
#define SetStretchBltMode(dc, m) ((void)(dc), (void)(m))
#define StretchDIBits(dc, a, b, c, d, e, f, g, h, i, j, k, l) ((void)0)
#define BeginPaint(h, ps) ((void)(h), memset((ps), 0, sizeof(PAINTSTRUCT)), (HDC)0)
#define EndPaint(h, ps) ((void)(h), (void)(ps))
#define DefWindowProcA(h, m, w, l) ((void)(h), (void)(m), (void)(w), (void)(l), 0L)
/* w8-audit (D6-2): getchar() takes stdin's FILE lock and HOLDS it across
 * the blocking pipe read; after {"Type":5} (cmd_close) the main thread's
 * exit-time stdio cleanup (glibc's _IO_cleanup locks every stream) then
 * blocks on that lock — the process hangs until more stdin bytes or EOF
 * arrive (empirically >10 s frozen; a raw-read falsifier build exits in
 * 0.02 s). The ipc16 CI test masks it by closing stdin; a parent that
 * waits without EOF hangs instead. lp_stdin_thread is the ONLY stdin
 * consumer, so reading fd 0 raw — no FILE lock, no exit-time deadlock.
 * NOTE (Windows, unproven here): ucrt's exit path locks FILEs the same
 * way; if the Windows "Real-user IPC test" gate (which waits WITHOUT
 * closing stdin) hangs after the TIM gate is fixed, swap this thread's
 * getter to _getchar_nolock() there.                                          */
#include <unistd.h>   /* read(2) — the lock-free stdin getter below        */
static int lp_getc_raw(void) { unsigned char ch; return read(0, &ch, 1) == 1 ? (int)ch : EOF; }
#define _fgetchar lp_getc_raw
#define Sleep(ms) sleep_ms((unsigned)(ms))
#define PostQuitMessage(x) ((void)(x))
#define WM_CLOSE 0x0010
#define WM_DESTROY 0x0002
#define WM_QUIT 0x0012
#define WM_ERASEBKGND 0x0014
#define WM_PAINT 0x000F
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
/* V47 (W10-C/A5-M2): VK_TAB joins the routed set — the real winuser.h
 * value, so the stub build and the shipped exe agree on it.            */
#define VK_TAB 0x09
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_LEFT 0x25
#define VK_RIGHT 0x27
#define VK_ADD 0x6B
#define VK_SUBTRACT 0x6D
#define VK_OEM_PLUS 0xBB
#define VK_OEM_MINUS 0xBD
#define DestroyWindow(h) ((void)(h))
#define IsWindow(h) (0)
#define GetClientRect(h, rc) ((void)(h), (void)(rc))
#define GetDC(h) ((HDC)(h))
#define ReleaseDC(h, dc) ((void)(h), (void)(dc))
#define PeekMessageA(m, h, a, b, c) (0)
#define TranslateMessage(m) ((void)(m))
#define DispatchMessageA(m) ((void)(m))
#define SetProcessDPIAware() ((void)0)
#define CreateWindowA(cls, ttl, style, x, y, w, h, p, m, inst, lp) \
    ((void)(cls), (void)(ttl), (void)(style), (void)(x), (void)(y), \
     (void)(w), (void)(h), (void)(p), (void)(m), (void)(inst), (void)(lp), \
     (HWND)lp_posix_stub_window())
#define CloseHandle(h) ((void)(h))
#define WM_USER (0x0400)
DWORD lp_posix_stub_window(void);       /* unique non-NULL cookie */
#include <pthread.h>
typedef DWORD (*LP_STUB_THREAD_FN)(LPVOID);
static void *lp_posix_thread_wrap(void *fnvp) {
    LP_STUB_THREAD_FN fn = (LP_STUB_THREAD_FN)fnvp;
    fn(NULL);
    return NULL;
}
static HANDLE lp_posix_create_thread(void *fn, LPVOID p) {
    (void)p;
    pthread_t *th = (pthread_t *)malloc(sizeof(pthread_t));
    if (!th) return NULL;
    if (pthread_create(th, NULL, lp_posix_thread_wrap, fn) != 0) {
        free(th); return NULL;
    }
    return (HANDLE)th;
}
#define CreateThread(at, st, fn, p, fl, id) \
    lp_posix_create_thread((void *)(fn), (p))
static DWORD lp_posix_stub_window_state = 0;
DWORD lp_posix_stub_window(void) { return ++lp_posix_stub_window_state; }
/* the seam's present call on the stub build: the framebuffer stays in
 * RAM (fb_to_argb); the harness never displays it.                  */
static void win32_present(HWND hwnd, LiveApp *A) { (void)hwnd; (void)A; }
#endif /* !_WIN32 */

static LiveApp *g_lp_app = NULL;
static HWND g_lp_hwnd = NULL;
static volatile int g_lp_quit = 0;      /* cmd_close / WM_DESTROY        */
static volatile int g_lp_suspend = 0;   /* cmd_suspend / cmd_resume      */
static volatile int g_lp_loaded_reported = 0;
static volatile int g_lp_fps_cap = 0;   /* lp_slider "fps" (0 = default) */

/* -- the property request slots (consumed on the render frame ---------- */
#define LP_SCENE_MAX 32
static int g_lp_boot_weather_target = -1;   /* S20 F5: the boot-resolved weather target; the live scene switch re-arms it (V42 D-1 parity) */
static int g_lp_fire_forced = -1;           /* W77: the --fire/--no-fire CLI verdict (-1 = follow SH1X.envEffects); the live scene switch re-applies it */
static int g_lp_glass_forced = -1;   /* W82: the --glass/--no-glass CLI verdict; the live scene switch re-applies it */
static int g_lp_acid_forced = -1;    /* W83: the --acid/--no-acid CLI verdict; same */
static int g_lp_smoke_forced = -1;   /* W83: the --smoke/--no-smoke CLI verdict; same */
static int g_lp_prop_vcam = -1;      /* lp_chekbox "vcam" — the W82 per-tick camera runtime, toggled LIVE */
static int g_lp_prop_mapdata = -1;   /* lp_chekbox "mapdata" — the W80 map-data debug overlay, toggled LIVE */
static char g_lp_scene_new[LP_SCENE_MAX] = {0};   /* "" = no request     */
static volatile int g_lp_scene_reload = 0;
static int  g_lp_prop_fog = -1, g_lp_prop_snow = -1;
static int  g_lp_prop_dither = -1, g_lp_prop_wobble = -1;
static int  g_lp_prop_flashlight = -1;
static int  g_lp_prop_pair0 = -1, g_lp_prop_pair1 = -1;

/* -- tiny JSON scan helpers over a single command line ----------------- *
 * The C# side sends well-formed single-line JSON from known senders
 * (Lively's own JsonConvert.SerializeObject of fixed message classes),
 * so a targeted scan (not a full parser) is the robust minimal core.   */
static int lp_json_int(const char *j, const char *key) {
    char pat[64]; snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(j, pat);
    if (!p) return -1;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"' || *p == '{' || *p == '[' || *p == 0) return -1;
    char *e = NULL;
    long v = strtol(p, &e, 10);
    return (e == p) ? -1 : (int)v;   /* audit A-D2: "DR0000" -> -1, not 0 */
}
static int lp_json_bool(const char *j, const char *key, int dflt) {
    char pat[64]; snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(j, pat);
    if (!p) return dflt;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t') p++;
    if (!strncmp(p, "true", 4)) return 1;
    if (!strncmp(p, "false", 5)) return 0;
    return dflt;
}
/* S19 (audit D2/D2b): the LivelyProperties.json copy the app passes is
 * the PANEL schema — every property is a NESTED OBJECT:
 *   "fog": { "type": "checkbox", "value": true, ... }
 *   "scene": { "type": "dropdown", "value": 42, ... }
 * The flat scans above (bool/int) matched "fog": followed by '{' and
 * silently returned the default, so NO persisted property ever restored.
 * lp_json_value_*() scans INSIDE the key's object for "value": — the
 * exact field the Customise panel writes (CommandHandler.cs writes
 * lp[name]["value"] = ...; the drop copy keeps the bundled schema).
 * A flat "key": <literal> shape (the hand-rolled/test senders) still
 * wins through the original helpers first.                               */
static const char *lp_json_value_ptr(const char *j, const char *key) {
    /* find "key": ... then the "value": inside that object */
    char pat[64]; snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(j, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '{') return NULL;              /* flat shape — not ours  */
    /* scan forward to the matching close brace (depth 1: the panel
     * objects hold no nested objects; "items" is an array of strings) */
    int depth = 0;
    const char *q = p;
    while (*q) {
        if (*q == '{') depth++;
        else if (*q == '}') { depth--; if (!depth) break; }
        else if (*q == '"') {            /* skip string contents incl. braces */
            q++;
            while (*q && *q != '"') { if (*q == '\\' && q[1]) q++; q++; }
            if (!*q) return NULL;
        }
        q++;
    }
    if (!*q) return NULL;
    /* the value: field inside [p, q] */
    const char *v = strstr(p, "\"value\":");
    if (!v || v >= q) return NULL;
    v += 8;
    while (*v == ' ' || *v == '\t') v++;
    return v;
}
static int lp_json_value_int(const char *j, const char *key) {
    const char *v = lp_json_value_ptr(j, key);
    if (!v) return -1;
    if (*v == '"' || *v == '{' || *v == '[' || *v == 0) return -1;
    char *e = NULL;
    long x = strtol(v, &e, 10);
    return (e == v) ? -1 : (int)x;
}
static int lp_json_value_bool(const char *j, const char *key, int dflt) {
    const char *v = lp_json_value_ptr(j, key);
    if (!v) return dflt;
    if (!strncmp(v, "true", 4)) return 1;
    if (!strncmp(v, "false", 5)) return 0;
    return dflt;
}
static int lp_json_value_str(const char *j, const char *key,
                             char *out, size_t outn) {
    const char *v = lp_json_value_ptr(j, key);
    if (!v || *v != '"') return 0;
    const char *e = strchr(v + 1, '"');
    if (!e) return 0;
    size_t n = (size_t)(e - v - 1);
    if (n >= outn) n = outn - 1;
    memcpy(out, v + 1, n); out[n] = 0;
    return 1;
}
/* lp_json_str: copy a JSON string value (no escapes in our senders) */
static int lp_json_str(const char *j, const char *key,
                       char *out, size_t outn) {
    char pat[64]; snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(j, pat);
    if (!p) return 0;
    p += strlen(pat);
    const char *e = strchr(p, '"');
    if (!e) return 0;
    size_t n = (size_t)(e - p);
    if (n >= outn) n = outn - 1;
    memcpy(out, p, n); out[n] = 0;
    return 1;
}

/* the engine scene names (the 61-room bundled corpus — W95-C1: the 44-room
 * list lagged the W94-G2 61-room bundle by 17 rooms, incl. DR01FE (the
 * water room) and ERFFFE; the list == the 2.zip room set, sorted) —
 * validated before reload */
static const char *g_lp_scenes[] = {
"APU0002","APU00FF","APUFFFE","DR0000","DR0100","DR01FE","DRFD00",
"DRU0100","ER00FE","ER01FC","ER01FE","ER0201","ER02FC","ER0301",
"ER03FD","ER0401","ERFCFC","ERFCFD","ERFCFE","ERFCFF","ERFDFD",
"ERFDFE","ERFDFF","ERFEFD","ERFEFE","ERFEFF","ERFFFE","ERFFFF",
"HP0000","HP0001","HP0003","HP00FF","HP0100","HP0101","HP01FF",
"HP0200","HP0201","HP02FF","HU0001","HU0103","HU01FF","SCFD00",
"SCFE00","SPU0100","SPU0301","SPU03FD","SPU0401","SU0001","SU00FF",
"SU01FE","SU0203","SUFE00","SUFFFE","SUFFFF","THR05FE","THRF905",
"THRF906","THRF9FC","THRF9FD","THRF9FE","THRFE08",
};
#define LP_SCENE_COUNT (int)(sizeof(g_lp_scenes)/sizeof(g_lp_scenes[0]))

/* -- IPC OUT (stdout = the wire; chatter is silenced) ------------------ */
static void lp_ipc(const char *json) {
    if (!json || !*json) return;
    char line[576];
    snprintf(line, sizeof(line), "%s\n", json);
    fputs(line, stdout);   /* audit A-D7: one write, no interleaving */
    fflush(stdout);
}
static void lp_send_hwnd(HWND hwnd) {
    char line[96];
    snprintf(line, sizeof(line), "{\"Type\":0,\"Hwnd\":%ld}",
             (long)(intptr_t)hwnd);
    lp_ipc(line);
}
static void lp_send_loaded(int ok) {
    lp_ipc(ok ? "{\"Type\":2,\"Success\":true}"
              : "{\"Type\":2,\"Success\":false}");
}
static void lp_send_console(int error, const char *msg) {
    /* JSON-escape the minimal set that ever appears in engine messages */
    char esc[512]; size_t o = 0;
    for (const char *s = msg; *s && o + 6 < sizeof(esc); s++) {
        char c = *s;
        if (c == '\n') { esc[o++]='\\'; esc[o++]='n'; }
        else if (c == '\r') { esc[o++]='\\'; esc[o++]='r'; }
        else if (c == '"') { esc[o++]='\\'; esc[o++]='"'; }
        else if (c == '\\') { esc[o++]='\\'; esc[o++]='\\'; }
        else if ((unsigned char)c < 0x20) { /* drop other controls */ }
        else esc[o++] = c;
    }
    esc[o] = 0;
    char line[560];
    snprintf(line, sizeof(line),
             "{\"Type\":1,\"Category\":%d,\"Message\":\"%s\"}",
             error ? 1 : 0, esc);
    lp_ipc(line);
}

/* in LIVELY_PLAYER builds the engine's printf(...) chatter is silenced
 * — the D5-1 silencer (w8-audit) lives in fog_poc.c's LIVELY_PLAYER
 * prelude, right after the platform TU and ahead of every engine
 * component #include, so it covers EVERY TU: the userlight/env/r2view
 * printfs in the live_* helpers AND the scene/camdat/audio/mapdata
 * chatter from the components included before sh1_preview.c (the
 * W95-T1 form sat at the top of sh1_preview.c and covered only the
 * tail TUs; the W95-T1b byte-copy dropped it — re-grafted at
 * W97/V46-F7). The C# players keep stdout clean for the IPC wire;
 * Android's seam did the same to logcat. fprintf(stderr,...) stays.     */

static const char *g_lp_glb_path = NULL;
static const char *g_lp_camdat_path = NULL;
/* W73 (audit F1): the live-switch / "camdat" property paths re-derive the
 * env from the camdat; they must honor the SAME --no-camdat-env and
 * auto-camdat rules as the boot path (the boot locals are main()-scoped,
 * so mirror them here). Set in main() after the model-match reset. */
static int g_lp_camdat_env_off = 0;
static int g_lp_camdat_auto = 0;
static const char *g_lp_input_dir = NULL;
static const char *g_lp_props_path = NULL;

/* S19 audit D1: the panel's "Restore default" button (Type 16). The C#
 * CustomiseWallpaperViewModel re-copies the PRISTINE LivelyProperties.json
 * over the property copy BEFORE sending the message, then expects the
 * wallpaper to revert live (the web players re-read the file). The native
 * player must do the same: re-read the props file and stage EVERY value
 * into its live slot — the same slots the boot restore and the Type
 * 12/14/18 handlers write, so there is exactly one code path per value.
 * Missing file / unparsable content = keep current state (no-op revert,
 * same graceful behaviour as the boot restore).                       */
static void lp_reload_props_live(void) {
    if (!g_lp_props_path) return;
    /* R4b-2: a FIFO/special-file path would BLOCK fopen forever — the
     * stdin thread would hang and every later command (incl. Type 5 and
     * EOF) would be lost. Only a regular file is a valid props copy
     * (what the panel's File.Copy always produces).                          */
    {
        struct stat st;
        if (stat(g_lp_props_path, &st) != 0 || !S_ISREG(st.st_mode))
            return;   /* missing or non-regular: the silent no-op */
    }
    FILE *pf = fopen(g_lp_props_path, "rb");
    if (!pf) return;
    long jsz = 0;
    fseek(pf, 0, SEEK_END); jsz = ftell(pf); fseek(pf, 0, SEEK_SET);
    if (jsz <= 0 || jsz >= (1 << 20)) { fclose(pf); return; }
    char *txt = (char *)malloc((size_t)jsz + 1);
    if (!txt) { fclose(pf); return; }
    if (fread(txt, 1, (size_t)jsz, pf) != (size_t)jsz) {
        free(txt); fclose(pf); return;
    }
    txt[jsz] = 0;

    int v;
    if ((v = lp_json_bool(txt, "fog", -1)) < 0)
        v = lp_json_value_bool(txt, "fog", -1);
    if (v >= 0) g_lp_prop_fog = v;
    if ((v = lp_json_bool(txt, "snow", -1)) < 0)
        v = lp_json_value_bool(txt, "snow", -1);
    if (v >= 0) g_lp_prop_snow = v;
    if ((v = lp_json_bool(txt, "dither", -1)) < 0)
        v = lp_json_value_bool(txt, "dither", -1);
    if (v >= 0) g_lp_prop_dither = v;
    if ((v = lp_json_bool(txt, "wobble", -1)) < 0)
        v = lp_json_value_bool(txt, "wobble", -1);
    if (v >= 0) g_lp_prop_wobble = v;
    if ((v = lp_json_bool(txt, "flashlight", -1)) < 0)
        v = lp_json_value_bool(txt, "flashlight", -1);
    if (v >= 0) g_lp_prop_flashlight = v;
    if ((v = lp_json_bool(txt, "vcam", -1)) < 0)
        v = lp_json_value_bool(txt, "vcam", -1);
    if (v >= 0) g_lp_prop_vcam = v;
    if ((v = lp_json_bool(txt, "mapdata", -1)) < 0)
        v = lp_json_value_bool(txt, "mapdata", -1);
    if (v >= 0) g_lp_prop_mapdata = v;
    /* the fps present cap — flat first (hand senders), nested second (the
     * panel schema), the same 1..240 the live Type-12 path accepts       */
    if ((v = lp_json_int(txt, "fps")) < 1 || v > 240)
        v = lp_json_value_int(txt, "fps");
    if (v >= 1 && v <= 240) g_lp_fps_cap = v;
    /* the env pair: "camdat" (or index 0) = revert to the authored env   */
    char ack_env[32] = {0};   /* echoed in the ack (audit R3-D2)        */
    {
        char envp[32] = {0};
        int envRead = lp_json_str(txt, "envpair", envp, sizeof(envp));
        if (!envRead)
            envRead = lp_json_value_str(txt, "envpair", envp, sizeof(envp));
        if (!envRead) {
            int eidx = lp_json_int(txt, "envpair");
            if (eidx < 0) eidx = lp_json_value_int(txt, "envpair");
            static const char *lp_env_items[] = {
                "camdat", "1,1", "2,2", "6,3", "7,4",
                "9,9", "13,13", "16,16"
            };
            if (eidx >= 0 && eidx < (int)(sizeof(lp_env_items)/sizeof(lp_env_items[0]))) {
                snprintf(envp, sizeof(envp), "%s", lp_env_items[eidx]);
                envRead = 1;
            }
        }
        if (envRead && !strcmp(envp, "camdat")) {
            g_lp_prop_pair0 = -2;   /* revert to the authored env (same
                                     * slot semantics as the live Type-14) */
            g_lp_prop_pair1 = -1;
            snprintf(ack_env, sizeof(ack_env), "%s", envp);  /* R3-D2 echo */
        } else if (envRead) {
            int a = -1, b = -1;
            if (sscanf(envp, "%d,%d", &a, &b) == 2 &&
                a >= 0 && a <= 20 && b >= 0 && b <= 20) {
                g_lp_prop_pair0 = a; g_lp_prop_pair1 = b;
                /* r4a-2: echo ONLY accepted values — the ack's comment
                 * says "values actually staged", so a refused "99,99"
                 * must NOT be echoed as if it had landed               */
                snprintf(ack_env, sizeof(ack_env), "%s", envp);
            }
        }
    }
    /* the scene: a revert schedules the same full reload the live Type-14
     * path uses (g_lp_scene_new + g_lp_scene_reload)                    */
    {
        char scene[LP_SCENE_MAX] = {0};
        int idx = -1;
        lp_json_str(txt, "scene", scene, sizeof(scene));
        if (!scene[0]) lp_json_value_str(txt, "scene", scene, sizeof(scene));
        if (!scene[0]) idx = lp_json_int(txt, "scene");
        if (idx < 0) idx = lp_json_value_int(txt, "scene");
        if (scene[0]) {
            snprintf(g_lp_scene_new, LP_SCENE_MAX, "%s", scene);
            g_lp_scene_reload = 1;
        } else if (idx >= 0 && idx < LP_SCENE_COUNT) {
            snprintf(g_lp_scene_new, LP_SCENE_MAX, "%s", g_lp_scenes[idx]);
            g_lp_scene_reload = 1;
        }
    }
    free(txt);
    fclose(pf);
    /* audit R3-D2: the ack echoes the values actually staged so the wire
     * carries an OBSERVABLE of every slot (scene/env/checkboxes/fps) —
     * a revert that stages only the scene cannot pass silently.       */
    {
        char ack[256];
        snprintf(ack, sizeof(ack),
                 "defaults reloaded (scene=%s fog=%d snow=%d dither=%d "
                 "wobble=%d flashlight=%d fps=%d env=%s)",
                 g_lp_scene_new, g_lp_prop_fog, g_lp_prop_snow,
                 g_lp_prop_dither, g_lp_prop_wobble, g_lp_prop_flashlight,
                 g_lp_fps_cap, ack_env[0] ? ack_env : "-");
        lp_send_console(0, ack);
    }
}

/* -- IPC IN: the stdin command thread ---------------------------------- */
static DWORD WINAPI lp_stdin_thread(LPVOID arg) {
    (void)arg;
    char line[1024];
    size_t n = 0;
    int c;
    /* _fgetchar on the redirected pipe; NULL line (EOF) => parent gone */
    while ((c = _fgetchar()) != EOF) {
        if (c == '\n' || c == '\r') {
            if (n == 0) continue;
            line[n] = 0;
            int type = lp_json_int(line, "Type");
            switch (type) {
            case 7: g_lp_suspend = 1; break;             /* cmd_suspend  */
            case 8: g_lp_suspend = 0; break;             /* cmd_resume   */
            case 5: g_lp_quit = 1; break;                /* cmd_close    */
            case 9: { /* cmd_volume — W107: the HOST volume bus. The C#
                        * LivelyVolumeCmd carries 0..100 in "Volume" (the
                        * SetVolume/SetMute AudioTrack path). The bus is
                        * the DE-STACKING fix: N multi-instance players
                        * (duplicate arrangement / multi-display / the
                        * preview) used to each play at FULL gain; this
                        * scales the mixed output linearly in the audio
                        * device thread (sh1_audio_master_volume), and is
                        * orthogonal to the K_X mute. A negative/absent
                        * value is a no-op (the callers' clamp contract:
                        * Lively sends 0..100 only — the w62-E m2 report,
                        * don't drop silently, discipline for the rest). */
                int vol = lp_json_int(line, "Volume");
                if (vol >= 0) {
                    if (vol > 100) vol = 100;   /* the clamp contract */
                    sh1_audio_master_volume(vol);
                    char ack[64];
                    snprintf(ack, sizeof(ack), "volume set to %d%%", vol);
                    lp_send_console(0, ack);
                } else {
                    lp_send_console(1, "volume command carried no \"Volume\" "
                                      "int (0..100)");
                }
                break;
            }
            case 12: { /* lp_slider — LivelySlider.Value is a DOUBLE;
                        * only "fps" (the present cap) is a live concern. */
                char name[64] = {0};
                lp_json_str(line, "Name", name, sizeof(name));
                if (!strcmp(name, "fps")) {
                    const char *p = strstr(line, "\"Value\":");
                    if (p) {
                        double v = atof(p + 8);
                        if (v >= 1.0 && v <= 240.0)
                            g_lp_fps_cap = (int)(v + 0.5);
                        else
                            lp_send_console(1, "fps slider value out of "
                                              "range [1,240]");
                    }
                } else {
                    /* w62-E m2: the slider-name asymmetry — 'scene' reported
                     * unknown values but 'fps' was the only known slider and
                     * everything else fell through SILENTLY. Report it. */
                    lp_send_console(1, "unknown slider name (only fps)");
                }
                break;
            }
            case 14: { /* lp_dropdown — LivelyDropdown.Value is the INT
                        * ITEM INDEX (LivelyDropdown.cs: public int Value);
                        * the bundled LivelyProperties items are STRINGS but
                        * the C# panel serializes the selected index. Accept
                        * int-first; keep a string fallback for hand-rolled
                        * senders (the Wmf-style parity).                      */
                char name[64] = {0}, vals[LP_SCENE_MAX] = {0};
                lp_json_str(line, "Name", name, sizeof(name));
                int idx = lp_json_int(line, "Value");
                int haveStr = lp_json_str(line, "Value", vals, sizeof(vals));
                if (!strcmp(name, "scene")) {
                    const char *nm = NULL;
                    if (idx >= 0 && idx < LP_SCENE_COUNT)
                        nm = g_lp_scenes[idx];
                    else if (haveStr) {
                        for (int i = 0; i < LP_SCENE_COUNT; i++)
                            if (!strcmp(vals, g_lp_scenes[i]))
                                { nm = g_lp_scenes[i]; break; }
                    }
                    if (nm) {
                        snprintf(g_lp_scene_new, LP_SCENE_MAX, "%s", nm);
                        g_lp_scene_reload = 1;
                    } else {
                        lp_send_console(1, "scene dropdown value out of "
                                          "range (int or room name)");
                    }
                } else if (!strcmp(name, "envpair")) {
                    /* items: "camdat","1,1","2,2","6,3","7,4","9,9",
                     * "13,13","16,16" — index or "A,B" string both map    */
                    static const char *lp_pairs[] = { "camdat","1,1","2,2",
                        "6,3","7,4","9,9","13,13","16,16" };
                    const char *pv = NULL;
                    if (idx >= 0 && idx < (int)(sizeof(lp_pairs)/sizeof(lp_pairs[0])))
                        pv = lp_pairs[idx];
                    else if (haveStr) pv = vals;
                    if (!pv) {
                        /* w62-E m2: the asymmetry — 'scene' reported its
                         * out-of-range values; envpair dropped them silently */
                        lp_send_console(1, "envpair dropdown value out of "
                                          "range (int index or \"A,B\"/"
                                          "\"camdat\")");
                    } else if (!strcmp(pv, "camdat")) {
                        g_lp_prop_pair0 = -2;  /* revert to authored env */
                    } else {
                        int a = -1, b = -1;
                        if (sscanf(pv, "%d,%d", &a, &b) == 2 &&
                            a >= 0 && a <= 20 && b >= 0 && b <= 20) {
                            g_lp_prop_pair0 = a; g_lp_prop_pair1 = b;
                        } else {
                            /* w62-E m2: not "camdat", not "A,B" in 0..20 —
                             * report instead of dropping the command */
                            lp_send_console(1, "envpair value not a pair "
                                              "0..20 (got a bad A,B string)");
                        }
                    }
                } else {
                    /* w62-E m2: unknown dropdown name — report (the scene
                     * case's precedent), do not drop silently */
                    lp_send_console(1, "unknown dropdown name (scene or envpair)");
                }
                break;
            }
            case 18: { /* lp_chekbox: fog/snow/dither/wobble/flashlight  */
                char name[64] = {0};
                lp_json_str(line, "Name", name, sizeof(name));
                int v = lp_json_bool(line, "Value", -1);
                if (v >= 0) {
                    if      (!strcmp(name, "fog"))        g_lp_prop_fog = v;
                    else if (!strcmp(name, "snow"))       g_lp_prop_snow = v;
                    else if (!strcmp(name, "dither"))     g_lp_prop_dither = v;
                    else if (!strcmp(name, "wobble"))     g_lp_prop_wobble = v;
                    else if (!strcmp(name, "flashlight")) g_lp_prop_flashlight = v;
                    else if (!strcmp(name, "vcam"))       g_lp_prop_vcam = v;
                    else if (!strcmp(name, "mapdata"))    g_lp_prop_mapdata = v;
                    /* "night" handled at boot only (a boot env, not live) */
                    else
                        /* w62-E m2: unknown checkbox names were dropped
                         * silently while 'scene' reported errors — report */
                        lp_send_console(1, "unknown checkbox name (fog/snow/"
                                          "dither/wobble/flashlight/vcam/"
                                          "mapdata)");
                }
                break;
            }
            case 16: { /* lp_button — the panel's "Restore default" button:
                        * CustomiseWallpaperViewModel.cs re-copies the
                        * PRISTINE LivelyProperties.json over the property
                        * copy BEFORE sending this message, then expects the
                        * wallpaper to revert (the web players re-read the
                        * file). S19 audit D1: the native player ignored it,
                        * so the engine kept the user's modified scene/env/
                        * checkboxes/fps while the panel showed defaults —
                        * state divergence until the next launch.
                        * Re-read the (just-reverted) props file and stage
                        * every value into its live slot — the SAME slots
                        * the boot restore and the Type 12/14/18 handlers
                        * write, so the revert uses one code path only.
                        * W2-A5: ONLY the restore button reverts. The IPC
                        * contract (Form1.cs lp_button) restores the
                        * defaults on IsDefault==true and otherwise
                        * FORWARDS the button to the wallpaper
                        * (livelyPropertyListener) — the UI sends user
                        * buttons with IsDefault=false
                        * (CustomiseWallpaperViewModel.cs:95). The native
                        * player has no button listeners (the shipped
                        * LivelyProperties.json declares none), so a user
                        * button is a no-op here — NOT a pristine revert.
                        * Absent field defaults to true (the shipped
                        * restore button always sets it; older senders
                        * keep the S19 behavior).                            */
                if (lp_json_bool(line, "IsDefault", 1))
                    lp_reload_props_live();
                break;
            }
            default: break;   /* unknown/unsupported: ignore, keep running */
            }
            n = 0;
        } else if (n + 1 < sizeof(line)) {
            line[n++] = (char)c;
        }
    }
    /* stdin closed = parent died: exit soon (the watchdog path) */
    g_lp_quit = 1;
    return 0;
}

/* -- the borderless player window loop --------------------------------- */
static LRESULT CALLBACK lp_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE || msg == WM_DESTROY) {
        g_lp_quit = 1;
        PostQuitMessage(0);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        if (g_lp_app) win32_present(hwnd, g_lp_app);
        return 0;
    }
    /* w5-audit (A7-4, reimplemented NARROWED): the V49 runtime USER
     * LIGHT keys routed to the engine's own live_action — the full
     * live_wndproc map (the PR's form) was rejected by audit: it made
     * Q/ESC TERMINATE the wallpaper, mutated pause/weather/preset state
     * desynced from the panel checkboxes, and referenced 8 VK_ codes
     * the LP_POSIX_STUB did not define (VK_UP/VK_DOWN/VK_RETURN/
     * VK_OEM_4/VK_OEM_6/VK_OEM_COMMA/VK_OEM_PERIOD) — the Linux
     * -DLIVELY_PLAYER ipc16-gate build went red. The LIGHT surface (the
     * shipped task-3 feature, NO panel substitute) is what we route: the
     * nudge (I/K/J/O/U/C — fwd/back/left/right/up/down) + the aim
     * (T/G pitch, A/E yaw) — all plain letters, no VK_ defines needed.
     * V47 (W10-C/A5-M2): the BROWSER pair joins them — Z (the cutscene
     * toggle, W95-P4b) and Tab (the mode browser, v9) are advertised by
     * the boot HUD (sh1_hud.c "Tab mode-browser ... Z cutscene") and
     * the preview panel, but were never routed here — dead keys. Z is a
     * plain letter (no define); VK_TAB is now stub-defined above (the
     * real winuser.h value 0x09) — the stub build stays green. Both are
     * display-interactive, non-quit-class (live_action returns 1 only
     * for quit-class keys — the wallpaper never terminates on them) and
     * both are subject to the engine's own W98 key-edge repeat filter.
     * Unhandled keys still reach DefWindowProcA (the host keeps them). */
    if ((msg == WM_KEYDOWN || msg == WM_KEYUP) && g_lp_app) {
        LiveKey k = K_NONE;
        switch ((int)wp) {
        case 'I': k = K_LFWD;   break;
        case 'K': k = K_LBACK;  break;
        case 'J': k = K_LLEFT;  break;
        case 'O': k = K_LRIGHT; break;
        case 'U': k = K_LUP;    break;
        case 'C': k = K_LDOWN;  break;
        case 'T': k = K_LPITUP; break;
        case 'G': k = K_LPITDN; break;
        case 'A': k = K_LYAWL;  break;
        case 'E': k = K_LYAWR;  break;
        case 'Z': k = K_Z;      break;  /* W95-P4b: cutscene toggle   */
        case 'X': k = K_X;      break;  /* W2-A6: the audio mute the  */
                                    /* boot status line advertises */
                                    /* (K_X mutes — the plain loops */
                                    /* route it, sh1_main.c:1587;  */
                                    /* the seamwndproc forgot it)  */
        case VK_TAB: k = K_TAB; break;  /* v9: the mode browser       */
        default: break;
        }
        if (k != K_NONE) {
            live_action(g_lp_app, k, msg == WM_KEYDOWN ? 1 : 0);
            return 0;
        }
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* W82 (camsys): (re)arm the per-tick camera runtime against the CURRENT
 * scene — the boot site's own recipe (main()'s --vcam block), reused by
 * the live lp_chekbox "vcam" toggle and every live scene switch while the
 * mode is on (a switched room must drive the runtime with ITS OWN
 * SH1X.cameras.zones table — the previous room's roads would steer every
 * camera-zone decision). Harry re-derives from the active track pose
 * exactly like a --vcam boot without --vcam-harry; a GLB without the
 * zones table fails (the boot path's clean-exit condition — here a
 * console error and the track camera stays).                       */
static int lp_vcam_reinit(LiveApp *A) {
    const Scene *ns = (const Scene *)A->R.sc;
    if (!ns->sh1x.hasCameras || !ns->sh1x.camZones || ns->sh1x.camZoneParsed <= 1)
        return 0;
    v3 harry, fwd;
    TrackEv ev = camtrack_eval(A->track, A->play.t);
    harry = ev.pos;
    if (ev.hasLookAt) {
        v3 d = v3_sub(ev.lookAt, ev.pos); d.y = 0.0f;
        fwd = v3_len(d) > 1e-9f ? v3_norm(d) : (v3){0.0f, 0.0f, -1.0f};
    } else {
        double yaw = ev.yaw * CAM_DEG;
        /* V45 F1 twin: camdat yawDeg forward = (-sin, 0, -cos)
         * (three.js YXZ) — the +sin form was X-mirrored. The boot site
         * (main()'s --vcam block) and the sh1_vcam.c runtime were fixed
         * at V45 F1; this seam site was missed. */
        fwd = (v3){(float)-sin(yaw), 0.0f, (float)-cos(yaw)};
    }
    Sh1Vcam *V = vcam_global();
    if (ns->sh1x.mapData.hasMapData)
        vcam_set_map_type(ns->sh1x.mapData.mapType, ns->sh1x.mapData.overlay);
    vcam_boot(V, ns->sh1x.camZones, &harry, &fwd, 0);
    V->hasStatic = 0;
    V->roadCount = ns->sh1x.camZoneParsed - 1;
    A->vcam = V;
    A->ovr.useFixed = 0;   /* the boot site's precedence: --vcam owns the camera */
    return 1;
}

/* apply pending property toggles ONCE per presented frame — using the
 * SAME toggle entry semantics as the keyboard handler (the engine's own
 * live_action cases), never touching the math directly.               */
static void lp_apply_props(LiveApp *A) {
    if (g_lp_prop_fog >= 0) {
        if ((A->R.fogEnabled ? 1 : 0) != g_lp_prop_fog) {
            A->R.fogEnabled = g_lp_prop_fog;   /* K_M semantics, set-not-toggled */
        }
        g_lp_prop_fog = -1;
    }
    if (g_lp_prop_snow >= 0) {
        if ((A->snow.enabled ? 1 : 0) != g_lp_prop_snow) {
            A->snow.enabled = g_lp_prop_snow;
            if (A->snow.enabled) snow_reset(&A->snow);
        }
        g_lp_prop_snow = -1;
    }
    if (g_lp_prop_dither >= 0) {
        if ((A->R.dither ? 1 : 0) != g_lp_prop_dither) A->R.dither = g_lp_prop_dither;
        g_lp_prop_dither = -1;
    }
    if (g_lp_prop_wobble >= 0) {
        int ps1 = A->R.opts.ps1 ? 1 : 0;
        if (ps1 != g_lp_prop_wobble) {
            A->R.opts.ps1 = g_lp_prop_wobble;
            A->R.opts.linear = !g_lp_prop_wobble;
            A->R.quantize = A->R.opts.ps1;
        }
        g_lp_prop_wobble = -1;
    }
    if (g_lp_prop_flashlight >= 0) {
        int fl = A->env.isFlashlightOn ? 1 : 0;
        if (fl != g_lp_prop_flashlight &&
            sh_env_flashlight_allowed(&A->env)) {
            sh_flashlight_toggle(&A->env);   /* K_F semantics verbatim */
        }
        g_lp_prop_flashlight = -1;
    }
    if (g_lp_prop_vcam >= 0) {
        /* W82 (camsys): the per-tick camera runtime toggled LIVE — ON
         * re-arms it against the current scene (the boot recipe; the
         * road-follow lens flare stays a boot-tier rule, the resolved
         * flare is kept); OFF drops the override and the track camera
         * resumes (V->on is what live_advance's vcam_held() consults —
         * clearing it, not just A->vcam, is what returns the camera). */
        if ((A->vcam != NULL ? 1 : 0) != g_lp_prop_vcam) {
            if (g_lp_prop_vcam) {
                if (!lp_vcam_reinit(A))
                    lp_send_console(1, "vcam: this room has no SH1X.cameras."
                                     "zones table — the track camera stays");
            } else {
                vcam_global()->on = 0;
                A->vcam = NULL;
            }
        }
        g_lp_prop_vcam = -1;
    }
    if (g_lp_prop_mapdata >= 0) {
        /* W80 (MapDataRun): the debug overlay's draw gate is the plain
         * global the --map-data-debug CLI sets — the same toggle live. */
        g_mapdataDebug = g_lp_prop_mapdata;
        g_lp_prop_mapdata = -1;
    }
    if (g_lp_prop_pair0 == -2) {   /* "camdat": revert to the authored env */
        /* the boot pair is re-derived from the GLB/camdat exactly like the
         * boot path: the simplest verbatim route is live_apply_preset on
         * the room's own SH1X env indices when present */
        int a = -1, b = -1;
        if (!g_lp_camdat_env_off && !g_lp_camdat_auto &&
            ((Camdat *)A->cd)->hasEnv && ((Camdat *)A->cd)->envPair0 >= 0) {
            a = ((Camdat *)A->cd)->envPair0; b = ((Camdat *)A->cd)->envPair1;
        } else if (A->R.sc && ((Scene *)A->R.sc)->sh1x.hasEnv) {
            a = ((Scene *)A->R.sc)->sh1x.envIdx0;
            b = ((Scene *)A->R.sc)->sh1x.envIdx1;
        }
        if (a >= 0 && b >= 0) sh_env_set_pair(&A->env, a, b); /* audit A-D3: the authored PAIR */
        g_lp_prop_pair0 = -1;
    } else if (g_lp_prop_pair0 >= 0 && g_lp_prop_pair1 >= 0) {
        sh_env_set_pair(&A->env, g_lp_prop_pair0, g_lp_prop_pair1); /* audit A-D1: the PAIR, not (idx,idx) */
        g_lp_prop_pair0 = -1; g_lp_prop_pair1 = -1;
    }
}

static int run_window_lively(LiveApp *A, const char *lpSceneGlb,
                             const char *lpCamdat, const char *lpInput,
                             const char *lpProps) {
    (void)lpProps;   /* restored by the APP before launch (args carry it) */
    g_lp_app = A;
    SetProcessDPIAware();

    void *winmm = sys_dlopen("winmm.dll");
    time_period_fn tbp = NULL, tep = NULL;
    if (winmm) {
        tbp = (time_period_fn)sys_dlsym(winmm, "timeBeginPeriod");
        tep = (time_period_fn)sys_dlsym(winmm, "timeEndPeriod");
        if (tbp) tbp(1u);
    }

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = lp_wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "LIVELY_PLAYER_SH1";
    RegisterClassA(&wc);

    /* borderless WS_POPUP at a lively-plausible size; lively's
     * TrySetWallpaperPerScreen does SetWindowPos to the display bounds
     * right after parenting — the engine just renders whatever client
     * rect it is given (win32_present reads GetClientRect).           */
    HWND hwnd = CreateWindowA("LIVELY_PLAYER_SH1", "Lively SH1 Player",
                              WS_POPUP | WS_VISIBLE,
                              0, 0, 1280, 720,
                              NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        lp_send_console(1, "CreateWindow failed");
        lp_send_loaded(0);   /* audit A-D9: unblock the app's wait */
        return 0;
    }
    g_lp_hwnd = hwnd;

    /* THE HANDSHAKE: report the window handle (msg_hwnd). Lively's
     * app-side then parents this hwnd to the WorkerW. */
    lp_send_hwnd(hwnd);

    /* the stdin command thread */
    HANDLE th = CreateThread(NULL, 0, lp_stdin_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);

    /* W105: THE AUDIO DEVICE OPEN (the W104-audit's REAL-BUG finding:
     * this loop rendered/paced but NEVER opened/ticked any audio — the
     * bed/BGM armed at boot (main()'s sh1_audio_bed_start/sh1_bgm_start)
     * with a device that never opened = guaranteed silence through the
     * Lively seam, the W104-A call-site hole re-introduced one seam over.
     * Same contract as run_window_win32: SDL2 first, then the
     * Windows-native winmm waveOut — nothing shipped, a failure is a
     * stderr line + the silent no-op.) */
    if (sh1_audio_device_open(44100)) {
        char ast[128];
        sh1_audio_status(ast, (int)sizeof(ast));
        lp_send_console(0, "audio: ON (K_X mutes)");
        printf("realtime: ambient bed audio ON (K_X mutes) — %s\n", ast);
    }
    else
        fprintf(stderr, "realtime: audio unavailable (no SDL2, no waveOut "
                "device) — silent\n");

    MSG msg;
    double prev = now_sec();
    int frames = 0; double statT = 0;

    while (!g_lp_quit) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_lp_quit = 1; break; }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (g_lp_quit) break;

        /* LIVE SCENE SWITCH (lp_dropdown scene): full reload like the app
         * restart path — load the new GLB, re-bind camdat, restart state */
        if (g_lp_scene_reload && g_lp_scene_new[0]) {
            g_lp_scene_reload = 0;
            /* R4b-1: snapshot the requested room ONCE — the stdin thread
             * may rewrite g_lp_scene_new while this load runs, so the
             * path AND the 'scene switched: <ROOM>' report must speak of
             * the SAME room (the one actually loaded), never a newer
             * request that raced in (repro: alternating Type-14/16 at
             * <25 ms spacing misreported loaded rooms).                    */
            char req[LP_SCENE_MAX];
            snprintf(req, sizeof(req), "%s", g_lp_scene_new);
            char path[512];
            snprintf(path, sizeof(path), "%s" LP_SEP "sh1" LP_SEP "%s.glb",
                     lpInput ? lpInput : ".", req);
            if (!file_exists(path))
                snprintf(path, sizeof(path), "%s" LP_SEP "%s.glb",
                         lpInput ? lpInput : ".", req);
            Scene nsc;
            if (scene_load_glb(&nsc, path)) {
                Camdat ncd;
                if (camdat_load(&ncd,
                                (g_lp_camdat_path && g_lp_camdat_path[0])
                                    ? g_lp_camdat_path
                                    : (lpCamdat ? lpCamdat : "camdat.json"),
                                path)) {
                    /* swap under the same discipline the boot path uses */
                    scene_free((Scene *)A->R.sc);
                    camdat_free((Camdat *)A->cd);
                    memcpy((Scene *)A->R.sc, &nsc, sizeof(nsc));
                    memcpy((Camdat *)A->cd, &ncd, sizeof(ncd));
                    /* W2-A3: disarm a Z-armed cutscene at the swap. The
                     * switch claims "full reload like the app restart
                     * path" and the host never passes --cutscene, so a
                     * fresh boot of the NEW room has NO cutscene armed —
                     * but the switch block had no ovr.cut handling at
                     * all: the old room's DMS kept driving (the new room
                     * rendered through the OLD room's cutscene camera,
                     * coordinates outside the new geometry) and the tail
                     * audio re-arm contradicted the still-armed cutscene
                     * program. Disarm releases UI/anim/camera/light, and
                     * its audio restore re-arms the OLD room's program
                     * which the tail's unconditional re-arm then replaces
                     * with the NEW room's — the fresh-boot end state.    */
                    if (A->ovr.cut)
                        live_cutscene_disarm(A);
                    /* W89-j (mapdata parity): the --map-data-debug plane
                     * anchor — the boot site captures the MAIN room's own
                     * bmin.y BEFORE the neighbor merge (sh1_main.c boot,
                     * the W80 MapDataRun note in sh1_mapdata.c:797-803: a
                     * merged neighbor at another level would sink the
                     * overlay plane under the room). The switch never
                     * re-captured it, so a live scene switch left the
                     * overlay plane at the PREVIOUS room's floor — a
                     * fresh boot of the switched room re-derives it. Same
                     * point in the order as the boot: after the swap,
                     * BEFORE sh1x_load_neighbors extends the bounds. */
                    g_mapdataPlaneY = ((Scene *)A->R.sc)->bounds.bmin.y;
                    /* W87-K (aim 6): the app restart path merges the room's
                     * present mapLink neighbors right after scene_load_glb,
                     * BEFORE snow_init builds the ground over the assembled
                     * scene (main()'s boot site — the sh1x_load_neighbors
                     * block under scene_load_glb). This switch claims "full
                     * reload like the app restart path", so the same merge
                     * runs at the same point in the order: silent no-op
                     * when the neighbor GLBs are absent, exactly like a
                     * fresh boot of the room. (scene_merge reallocs the
                     * destination arrays and frees the neighbor shell, so
                     * the next switch's scene_free handles the merged
                     * items identically to the boot path's shutdown.)    */
                    sh1x_load_neighbors((Scene *)A->R.sc, path);
                    /* W89-j (fixCam parity): the boot resolves the new
                     * camdat's per-track fixCam references against the
                     * BOOTED GLB's SH1X.cameras right after both loads
                     * (sh1_main.c boot: camdat_resolve_fixcams patches
                     * position/yaw/pitch/fov IN PLACE — "called by the
                     * boot paths right after the scene AND the camdat
                     * are loaded ... so every track is patched in
                     * place", sh1_camdat.c:684-700). The switch binds a
                     * NEW camdat to a NEW room and never re-resolved, so
                     * a fixCam track kept its AUTHORED fallback fields
                     * instead of the game's own fixed-angle camera —
                     * switch != fresh boot of the room (latent on the
                     * shipped corpus: its camdat carries 0 fixCam
                     * tracks; live for any camdat the editor exports
                     * fixCam refs into). Same point in the order as the
                     * boot: after the load, before the track pointer. */
                    camdat_resolve_fixcams((Camdat *)A->cd,
                                           &((Scene *)A->R.sc)->sh1x);
                    A->track = &A->cd->tracks[A->cd->activeTrack];
                    A->play.t = 0; A->play.sessionT = 0;
                    A->play.speed = 1.0;
                    sh1x_anims_reset((Sh1x *)&((Scene *)A->R.sc)->sh1x);
                    turn_init(&A->play.turn);
                    A->tickPending = 0;               /* audit A-D6 */
                    /* S25 audit D-6: Snow.sc pointed at the freed old scene
                     * (snow_init runs only at boot) and the ground grid gh
                     * still described the OLD room — flakes rest on the
                     * previous room's collision surface. snow_init is the
                     * engine's map-load SnowInitialize (SnowInit: sc bind +
                     * snow_ground_build over the NEW scene + datum from the
                     * NEW track; boot site fog_poc.c:19386) — re-run it
                     * against the swapped scene/track exactly like a fresh
                     * load. (The rebuilt gh uses A.env.datumM's boot value;
                     * the boot site refreshes it from the new track right
                     * after snow_init — mirrored below.)                     */
                    /* w5-audit (A7-8): snow_init's memset forces
                     * enabled = 1 — the boot honors the panel's Snow
                     * toggle (:20876); the switch must not re-enable
                     * snow the user turned off. */
                    int lpSnowUserOn = A->snow.enabled;
                    snow_init(&A->snow, (Scene *)A->R.sc, A->track);
                    if (!lpSnowUserOn) A->snow.enabled = 0;
                    A->env.datumM = A->snow.datumM;
                    /* S25 audit D-1/D-5: K_R re-syncs the SystemUpdate
                     * case-0 weather arm UNCONDITIONALLY (15951-15955:
                     * weatherTick=0, transitionLock=1, weatherCurrent=
                     * weatherTarget=weatherBits, weatherSettings=bits>>12)
                     * and re-seeds snow unconditionally (15968). The old
                     * switch skipped the whole arm when envField17==2
                     * (THRF9FD-class rooms) — a live cross-fade carried
                     * into the new room. The env-set recipe still runs
                     * under the fresh-boot guard (field17>=0 — the W65
                     * port of PoC #283: unconditional, arg1=field_16), but
                     * the case-0 re-sync + snow_reset now run ALWAYS.     */
                    A->snow.weatherTick = 0;
                    A->snow.transitionLock = 1;
                    {
                        Scene *ns = (Scene *)A->R.sc; Camdat *nc = (Camdat *)A->cd;
                        int a = -1, b = -1;
                        if (!g_lp_camdat_env_off && !g_lp_camdat_auto &&
                            nc->hasEnv && nc->envPair0 >= 0) { a = nc->envPair0; b = nc->envPair1; }
                        else if (ns->sh1x.hasEnv) { a = ns->sh1x.envIdx0; b = ns->sh1x.envIdx1; }
                        if (a >= 0 && b >= 0) sh_env_set_pair(&A->env, a, b);
                        /* W64-f2: the BOOT recipe precedence is CLI > the
                         * camdat env.bootWeather > the GLB field17 recipe
                         * (the fresh-boot chain, fog_poc.c:21871+: the v13
                         * camdat-env boot branch "applied UNCONDITIONALLY
                         * like the v2 editor's setBootWeather" BEATS the
                         * v33 S20 GLB branch). The switch must mirror it or
                         * an authored boot recipe (the ER MAP7 scenes'
                         * bootWeather 0 — the W64 "no rain in Nowhere"
                         * recipe-layer fix) is silently dropped on every
                         * live switch and the GLB recipe (their raw
                         * field17=6) arms the rain transient the authored
                         * recipe exists to prevent. */
                        if (!g_lp_camdat_env_off && !g_lp_camdat_auto &&
                            nc->hasEnv && nc->envBootWeather >= 0) {
                            particle_environment_set(&A->snow, nc->envBootWeather,
                                            ns->sh1x.hasEnv ? ns->sh1x.envField16 : 1);
                            A->snow.snowTypeEnable = 1;
                        } else if (ns->sh1x.hasEnv && ns->sh1x.envField17 >= 0) {
                            particle_environment_set(&A->snow, ns->sh1x.envField17,
                                            ns->sh1x.envField16);   /* arg1 = field_16 verbatim (load_screen.c:36, W65 port of PoC #283) */
                            A->snow.snowTypeEnable = 1;
                        }
                        /* K_R parity: the case-0 arm's re-sync, always */
                        A->snow.weatherCurrent = A->snow.weatherBits;
                        A->snow.weatherTarget = A->snow.weatherBits;
                        A->snow.weatherSettings = (uint16_t)(A->snow.weatherBits >> 12);
                        /* w5-audit (A7-6): the FINAL warm-up moved to the
                         * END of the chain (after the densitySel re-sync
                         * and the D-3 arm) with the BOOT seed — the early
                         * snow_reset here ran on the pre-arm settings byte
                         * at densitySel 0 (the V45-W7 inverted-order class
                         * fixed for K_R at :17041-17053). */
                    }
                    /* S20 audit F5: the room-reload resets the K_R path
                     * (fog_poc.c:15440-15527) and the fresh boot run on
                     * EVERY map load — the live scene switch is a map
                     * load (scene_load_glb + camdat re-bind) and must
                     * mirror them, else the switched room inherits the
                     * previous room's water/anims/flare state:
                     *  - snowDensitySel re-sync (particle.c:396-400: the
                     *    SystemUpdate case-0 arm sets field_2349/2348 =
                     *    MapOverlayHdr.field_17 on every map load);
                     *  - the boot weatherTarget cross-fade re-arm (V42
                     *    D-1: K_R re-arms it; the switch must too);
                     *  - the fresh-session env fade + the dt=0 prime
                     *    (v41-ENGFX 3b);
                     *  - the v38/v41-E2/E3 fresh-load six-globals +
                     *    the ripple spawn (audit A-3: Map_WorldObjectsInit
                     *    -> func_800CB0D8 re-runs on every map load);
                     *  - animsPrimed re-prime (the new Scene's gate
                     *    state must be computed before the first frame).
                     * The ripple spawn runs AFTER sh1x_anims_reset (the
                     * fresh-load order: the anims reset restores the
                     * parse-fresh RNG stream, then the spawn consumes
                     * it) — same order as the K_R site.                       */
                    {
                        Scene *ns = (Scene *)A->R.sc;
                        Camdat *nc = (Camdat *)A->cd;
                        if (ns->sh1x.hasEnv && ns->sh1x.envField17 >= 0)
                            A->snow.snowDensitySel = ns->sh1x.envField17;
                        else
                            A->snow.snowDensitySel = 0;
                        /* S25 audit D-3: the old switch re-armed the stale
                         * BOOT-time g_lp_boot_weather_target — but the boot
                         * resolution chain (CLI --weather-target > the ACTIVE
                         * TRACK's weatherTarget (19040) > the camdat
                         * models[0].env.weatherTarget (19059)) must be
                         * re-derived against the NEW camdat + the NEW
                         * active track, exactly as a fresh boot would.
                         * g_lp_boot_weather_target (the CLI arm) still
                         * wins; the track/camdat arms are re-read from
                         * the swapped bindings.                            */
                        {
                            int wt = g_lp_boot_weather_target;
                            CamTrack *ntrk = &nc->tracks[nc->activeTrack];
                            if (wt < 0 && ntrk->weatherTarget >= 0)
                                wt = ntrk->weatherTarget;
                            if (wt < 0 && !g_lp_camdat_env_off && !g_lp_camdat_auto &&
                                nc->hasEnv && nc->envWeatherTarget >= 0)
                                wt = nc->envWeatherTarget;
                            if (wt >= 0)
                                sh_particle_weather_target_set(&A->snow, wt);
                        }
                        /* w5-audit (A7-6): the FINAL warm-up at the END of
                         * the chain — the K_R form (g_bootSnowSeed, the
                         * post-arm settings byte, the re-synced density
                         * selector) + the boot's nextWeather parity. */
                        snow_reset_seed(&A->snow, g_bootSnowSeed);
                        A->snow.nextWeather = 2;
                        A->R.snow = A->snow.enabled ? &A->snow : NULL;
                        /* W77: the fire family re-binds for the NEW room
                         * exactly like a fresh boot of it (main()'s boot
                         * site: the seed BEFORE the init, the SH1X.envEffects
                         * Fire gate AND the overlay binding, the --fire/
                         * --no-fire CLI verdict kept). The sheet override is
                         * the waterTex one-way contract (C2-2 above): a fresh
                         * boot of a payload-less room runs the compiled-in
                         * FIRE sheet, so restore it when the new room has no
                         * SH1X.fireTex block (g_fireTexInit = 1 = the defaults
                         * are resident; a new override reloads to 2 in
                         * sh1x_load). The sheet is 192x136 in a 256-wide
                         * index table — row-wise copy, the rest stays 0.   */
                        if (!ns->sh1x.hasFireTex) {
                            memset(g_fireTexIdx, 0, sizeof(g_fireTexIdx));
                            for (int fv = 0; fv < 136; fv++)
                                memcpy(g_fireTexIdx[fv], g_fireTimIdx[fv], 192);
                            memcpy(g_fireTexClut, g_fireTimClut,
                                   sizeof(g_fireTexClut));
                            g_fireTexInit = 1;
                            g_fireTexSrc = 0;
                        }
                        fire_init(&A->fire, ns->sh1x.fireOverlay);
                        A->fire.enabled = ns->sh1x.hasEnvEffects &&
                                          ns->sh1x.envFlagIsFire &&
                                          ns->sh1x.fireOverlay >= 0;
                        if (g_lp_fire_forced >= 0)
                            A->fire.enabled = g_lp_fire_forced &&
                                              ns->sh1x.fireOverlay >= 0;
                        A->R.fire = A->fire.enabled ? &A->fire : NULL;
                        /* W82/W83: the glass/acid/smoke families re-bind
                         * for the NEW room exactly like a fresh boot of it
                         * (main()'s boot sites: the SH1X.envEffects gate
                         * where the engine has one AND the overlay binding,
                         * the --glass/--acid/--smoke CLI verdicts kept) +
                         * the one-way sheet restores for payload-less
                         * rooms (the fireTex contract above).             */
                        if (!ns->sh1x.hasGlassTex) {
                            memset(g_glassTexIdx, 0, sizeof(g_glassTexIdx));
                            memcpy(g_glassTexIdx, g_glassTimIdx,
                                   sizeof(g_glassTexIdx));
                            memcpy(g_glassTexClut, g_glassTimClut,
                                   sizeof(g_glassTexClut));
                            g_glassTexInit = 1;
                            g_glassTexSrc = 0;
                        }
                        glass_init(&A->glass, ns->sh1x.glassOverlay);
                        A->glass.enabled = ns->sh1x.hasEnvEffects &&
                                           ns->sh1x.envFlagIsGlass &&
                                           ns->sh1x.glassOverlay >= 0;
                        if (g_lp_glass_forced >= 0)
                            A->glass.enabled = g_lp_glass_forced &&
                                               ns->sh1x.glassOverlay >= 0;
                        A->R.glass = A->glass.enabled ? &A->glass : NULL;
                        if (!ns->sh1x.hasAcidTex) {
                            memset(g_acidTexIdx, 0, sizeof(g_acidTexIdx));
                            memcpy(g_acidTexIdx, g_acidTimIdx,
                                   sizeof(g_acidTexIdx));
                            memcpy(g_acidTexClut, g_acidTimClut,
                                   sizeof(g_acidTexClut));
                            g_acidTexInit = 1;
                            g_acidTexSrc = 0;
                        }
                        acid_init(&A->acid, ns->sh1x.acidOverlay);
                        A->acid.enabled = ns->sh1x.acidOverlay >= 0;
                        if (g_lp_acid_forced >= 0)
                            A->acid.enabled = g_lp_acid_forced &&
                                              ns->sh1x.acidOverlay >= 0;
                        A->R.acid = A->acid.enabled ? &A->acid : NULL;
                        if (!ns->sh1x.hasSmokeTex) {
                            memset(g_smokeTexIdx, 0, sizeof(g_smokeTexIdx));
                            memcpy(g_smokeTexIdx, g_smokeTimIdx,
                                   sizeof(g_smokeTexIdx));
                            memcpy(g_smokeTexClut, g_smokeTimClut,
                                   sizeof(g_smokeTexClut));
                            g_smokeTexInit = 1;
                            g_smokeTexSrc = 0;
                        }
                        smoke_init(&A->smoke, ns->sh1x.smokeOverlay);
                        A->smoke.enabled = ns->sh1x.smokeOverlay >= 0;
                        if (g_lp_smoke_forced >= 0)
                            A->smoke.enabled = g_lp_smoke_forced &&
                                               ns->sh1x.smokeOverlay >= 0;
                        A->R.smoke = A->smoke.enabled ? &A->smoke : NULL;
                        /* W82 (camsys): vcam stays armed across the switch
                         * — the NEW room's own road table must drive the
                         * runtime (the stale table would steer every zone
                         * decision with the previous room's camera paths);
                         * a zones-less GLB drops the mode with a console
                         * error, exactly like the live toggle's failure. */
                        if (A->vcam && !lp_vcam_reinit(A)) {
                            vcam_global()->on = 0;
                            A->vcam = NULL;
                            lp_send_console(1, "vcam: the switched room has no "
                                             "SH1X.cameras.zones table — the "
                                             "track camera is used");
                        }
                        A->env.flashlightIntensity = 0;
                        sh_env_reset(&A->env, 0.0);
                        {
                            Quat q0 = quat_id();
                            v3 p0 = { 0.0f, 0.0f, 0.0f };
                            sh_env_tick(&A->env, 0, p0, q0); /* dt=0 prime */
                        }
                        /* w5-audit (A7-7): the v43 E-07-1 un-prime — the
                         * dt=0 frame is not a 30Hz grid slot (boot
                         * :20902 / K_R :17114 both carry it). Without it
                         * every switched room runs one env tick behind
                         * AND skips the ticksDone==0 boot-frame light pose
                         * (the REAL camera's anchor) — with V49's ONE
                         * light, both lights sit at the identity-camera
                         * pose for the first ~2/30 s. */
                        A->env.ticksDone = 0;
                        sh1x_anims_reset((Sh1x *)&ns->sh1x);
                        sh1x_anims_bind_invalidate();
                        A->animsPrimed = 0;
                        g_propRngSeed = 1u;
                        g_flaresys.counter = 0;
                        g_waterTileEverUpdated = 0;
                        g_sh1xBeltScroll = 0;
                        g_tvpaint_pad = 0;
                        g_flaresys.nowEffRate = 0;
                        /* V46 (A3 par.6.2) law — the switch == fresh-boot
                         * contract: g_fxEasePending is armed by EVERY
                         * fired tick (live_advance) and consumed only
                         * when the flare actually paints (fx_pass sits
                         * behind the syncDrawExecF/flareInhibit
                         * early-outs). Room A with the gate off carried a
                         * stale armed 1 ACROSS the switch; room B's first
                         * qualifying paint consumed it — nowEffRate one
                         * halving-step ahead of the fresh boot of B this
                         * switch must equal. K_R resets it (the same
                         * rationale); the switch's reset list missed it. */
                        g_fxEasePending = 0;
                        sh1x_water_ripple_spawn((Sh1x *)&ns->sh1x);
                        /* W89-j (mapdata parity): the chara spawn exec —
                         * the boot site runs Game_NpcRoomInitSpawn's slot
                         * derivation on every map load (sh1_main.c boot,
                         * right after the ripple spawn); the switch loaded
                         * a parse-fresh Scene whose nSpawnInst is 0, so
                         * the overlay's actor markers vanished until an
                         * app restart. Re-run it at the same point in the
                         * order (the exec is deterministic — no RNG draw,
                         * unlike the ripple spawn above it).            */
                        sh1x_mapdata_spawn_exec(&ns->sh1x);
                        /* S26 audit C2-1: the waterRefract sheet override is
                         * ONE-WAY — sh1x_load re-overrides g_drWaveIdx/Clut
                         * only when the NEW room carries the payload; a
                         * fresh boot of a payload-less room starts from the
                         * compiled-in DEFAULTS. Restore them now if the new
                         * room has no hasDrWave, so a live switch A(payload)
                         * -> B(none) does not render B's water with A's
                         * sheet. Same contract as C2-2 below (waterTex).   */
                        if (!ns->sh1x.hasDrWave)
                            lp_drwave_default();
                        /* S26 audit C2-2: waterTex is the same one-way
                         * override (g_waterTexInit==2 stays resident when
                         * the new room has no waterTex block; the lazy
                         * sh_watertex_default() early-returns on it). A
                         * fresh boot of a payload-less room runs the
                         * compiled-in sheet — restore it (Init 1 = the
                         * defaults are resident; a new override reloads
                         * to 2 in sh1x_load).                            */
                        if (!ns->sh1x.hasWaterTex) {
                            memcpy(g_waterTexIdx, g_waterTimIdx,
                                   sizeof(g_waterTexIdx));
                            memcpy(g_waterTexClut, g_waterTimClut,
                                   sizeof(g_waterTexClut));
                            g_waterTexInit = 1;
                        }
                        /* S26 audit C2-3: the user light is folded per-boot
                         * from the camdat light block + the GLB
                         * userLightRot extras (the boot precedence: CLI
                         * --userlight (--userlightrot) > the camdat
                         * models[].light > the GLB userLightRot). The old
                         * switch re-bound a NEW camdat but never re-folded,
                         * so fx_light_anchor preferred the OLD room's stale
                         * g_userLight* over the new scene's own light —
                         * the water gates could diverge from a fresh boot
                         * of the new room. Mirror the boot fold exactly
                         * (the CLI keeps precedence via g_userLightCLI;
                         * the GLB rot rides !g_userLightHasRot).          */
                        if (!g_userLightCLI) {
                            /* w5-audit (A7-1): fresh-boot parity — the
                             * static g_userLightLine starts 0; the switch
                             * must clear room A's line before the new
                             * room's fold decides. */
                            g_userLightLine = 0;
                            if (nc->hasLight) {
                                g_userLightMode = nc->lightFollow ? 1 : 0;
                                if (nc->lightFollow == 1) {
                                    g_userLightWorld[0] = nc->lightPos[0];
                                    g_userLightWorld[1] = nc->lightPos[1];
                                    g_userLightWorld[2] = nc->lightPos[2];
                                }
                                if (nc->lightAhead > 0.0f && !nc->lightFollow)
                                    g_userLightMode = 2;
                                g_userLightAheadM = nc->lightAhead;
                                if (nc->hasLightRot) {
                                    g_userLightHasRot = 1;
                                    g_userLightRotGlbDefault = 0;  /* W89-j:
                                     * an AUTHORED rot — the boot's camdat
                                     * fold leaves the W54 flag at its 0
                                     * init; the switch must re-derive it
                                     * (room A's GLB default rot may have
                                     * set it to 1, and rotIsAuthored
                                     * (sh1_billboard.c:428) would then
                                     * misread the authored rot as the
                                     * overridable default) */
                                    g_userLightRot[0] = nc->lightRot[0];
                                    g_userLightRot[1] = nc->lightRot[1];
                                    g_userLightRot[2] = nc->lightRot[2];
                                } else {
                                    /* w5-audit (A7-3): a stale rot from
                                     * room A must not survive (it also
                                     * suppressed B's GLB userLightRot at
                                     * the !HasRot guard) — the offset
                                     * twin's else pattern. */
                                    g_userLightHasRot = 0;
                                }
                                /* re-audit: the boot fold also writes the
                                 * OFFSET (hasLightOffset/lightOffset) — the
                                 * old switch fold omitted it, carrying the
                                 * OLD room's offset into fx_light_anchor */
                                if (nc->hasLightOffset) {
                                    g_userLightHasOffset = 1;
                                    g_userLightOffset[0] = nc->lightOffset[0];
                                    g_userLightOffset[1] = nc->lightOffset[1];
                                    g_userLightOffset[2] = nc->lightOffset[2];
                                } else {
                                    g_userLightHasOffset = 0;
                                }
                                /* w5-audit (A7-1): the V49 LINE light —
                                 * the boot fold arms it per room
                                 * (fog_poc.c:20673-20686); the switch
                                 * never re-folded it: room A's travel
                                 * carried into room B and B's own line
                                 * never armed. */
                                if (nc->lightLine) {
                                    g_userLightMode = 1;
                                    g_userLightLine = 1;
                                    g_userLightLineT = 0.0;
                                    memcpy(g_userLightLineStart,
                                           nc->lightLineStart,
                                           sizeof(float) * 3);
                                    memcpy(g_userLightLineEnd,
                                           nc->lightLineEnd,
                                           sizeof(float) * 3);
                                    g_userLightLineSpeedMS = nc->lightLineSpeedMS;
                                    g_userLightLineLoop = nc->lightLineLoop;
                                }
                            } else {
                                /* re-audit: NO reset when the new camdat
                                 * has no light block — A(light)->B(none)
                                 * kept A's mode/world/ahead AND A's
                                 * HasRot (which suppressed B's own GLB
                                 * userLightRot at the !HasRot guard). A
                                 * fresh boot of B runs the defaults. */
                                g_userLightMode = 0;
                                g_userLightAheadM = 0.0f;
                                g_userLightHasRot = 0;
                                g_userLightHasOffset = 0;
                            }
                        }
                        /* w5-audit (A7-5): the boot's extras-rot fold runs
                         * OUTSIDE the CLI guard (fog_poc.c:20707) — a CLI
                         * world light still folds the scene's GLB rot. */
                        if (!g_userLightHasRot && ns->sh1x.hasUserLight) {
                            g_userLightHasRot = 1;
                            g_userLightRotGlbDefault = 1;  /* W89-j: the
                             * boot's extras fold marks the GLB rot the
                             * UNBIASED DEFAULT (W54, sh1_main.c boot:
                             * "g_userLightRotGlbDefault = 1"); the switch
                             * fold omitted it, so after an authored-rot
                             * room the GLB default read as AUTHORED and
                             * the beam-toward-viewer heuristic was
                             * wrongly suppressed (sh1_billboard.c:428) */
                            g_userLightRot[0] = ns->sh1x.userLightRot[0];
                            g_userLightRot[1] = ns->sh1x.userLightRot[1];
                            g_userLightRot[2] = ns->sh1x.userLightRot[2];
                        }
                        /* w5-audit (A7-2): the V49 extras userLightOffset
                         * twin — the boot fold (fog_poc.c:20719-20724)
                         * resolves the GLB offset with the engine->glTF
                         * (x,-y,-z) flip; the switch re-folded only the
                         * ROT. */
                        if (!g_userLightHasOffset && ns->sh1x.hasUserLight) {
                            g_userLightHasOffset = 1;
                            g_userLightOffset[0] = ns->sh1x.userLightOffset[0];
                            g_userLightOffset[1] = -ns->sh1x.userLightOffset[1];
                            g_userLightOffset[2] = -ns->sh1x.userLightOffset[2];
                        }
                        /* S26 audit C2-4: K_R zeroes prevViewX/prevViewZ
                         * (the rain view anchor — a fresh boot teleports
                         * the bank by the full view position on tick 1);
                         * the switch's snow_reset only zeroes prevX/prevZ,
                         * so the OLD room's rain anchor carried across.
                         * K_R parity (fog_poc.c:16906-16907).               */
                        A->snow.prevViewX = 0;
                        A->snow.prevViewZ = 0;
                        /* v50 (C-F1): the audio re-arm. scene_load_glb is
                         * NON-quiet, so the load already ran sh1_audio_parse
                         * -> sh1_audio_free (the OLD room's bed voices
                         * freed, g_active=0) + sh1_bgm_free (the BGM
                         * stopped); the NEW room's audio was parsed but
                         * NEVER started — after one switch the seam mixed
                         * silence forever (the boot at main() and the K_R
                         * restart were the only re-arms; no key or IPC
                         * could recover it). Mirror the boot start with
                         * the NEW room's weather class — A->snow.weatherBits
                         * IS the new recipe here (the case-0 re-sync above
                         * landed it; g_bootWeatherBits is the stale
                         * BOOT-room stash); the global mute state survives
                         * sh1_audio_free (g_muted is untouched), so no
                         * re-mute is needed. Re-print the status so the
                         * switch is observable in the console.            */
                        {
                            int bclass = (int)((A->snow.weatherBits >> 14) & 3u);
                            sh1_audio_bed_start(bclass & 2 ? 1 : 0);
                            sh1_bgm_start();
                            /* the wire carries ONLY JSON (the PR-#40
                             * printf silencer) — the boot's own audio
                             * status goes out as lp_send_console, the
                             * re-arm reports the same way            */
                            char astat[128], sm[192];
                            sh1_audio_status(astat, (int)sizeof(astat));
                            snprintf(sm, sizeof(sm),
                                     "audio re-armed: %s", astat);
                            lp_send_console(0, sm);
                        }
                    }
                    {   /* audit R3-D1: carry the ROOM so a wrong-index
                         * regression cannot pass as a bare success;
                         * R4b-1: report the SNAPSHOT (the room actually
                         * loaded), not the possibly-raced live slot      */
                        char sm[128];
                        snprintf(sm, sizeof(sm), "scene switched: %s", req);
                        lp_send_console(0, sm);
                    }
                } else {
                    scene_free(&nsc);
                    lp_send_console(1, "camdat re-bind failed");
                }
            } else {
                lp_send_console(1, "GLB load failed");
            }
            prev = now_sec();
        }

        double t0 = now_sec();
        double dt = t0 - prev;
        prev = t0;

        /* suspend = hold the frame (the C# players pause media + notify;
         * the engine equivalent is the paused hold: no ticks, no render;
         * the last presented buffer stays — the WorkerW surface keeps it */
        if (g_lp_suspend) {
            Sleep(50);
            lp_apply_props(A);   /* property changes still apply + repaint */
            CamPose cp = live_current_pose(A);
            A->R.snow = A->snow.enabled ? &A->snow : NULL;   /* audit A-D8 */
            sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
            sh_env_sync_live(&A->env, A->play.t, cp.pos, cp.q, 0);
            /* W2-A4: the boot prime, held-frame form. The scene switch
             * sets A->animsPrimed = 0 and relies on live_advance's prime
             * (sh1_preview.c:364-367 — "event-gated drivers are already
             * hidden on frame 1"), but the suspend branch renders
             * WITHOUT live_advance: a switch executed while suspended
             * (auto-pause on fullscreen + a panel change) held-frame
             * repainted the parse-fresh gate state — drivers the prime
             * contract hides on frame 1 stayed visible for the whole
             * suspension. Same call, same args, same state as the
             * live_advance prime: byte-identical behavior by parity.   */
            if (!A->animsPrimed) {
                A->animsPrimed = 1;
                sh1x_anims_sync((Sh1x *)&A->R.sc->sh1x,
                                A->play.sessionT, &cp.pos);
            }
            render_frame(&A->fb, &A->R, &cp);
            fb_to_argb(&A->fb, A->argb);
            win32_present(hwnd, A);
            continue;
        }

        CamPose cp = live_advance(A, dt);
        /* W105: BOTH audio clocks tick per ACTIVE frame — the suspend
         * branch's continue holds NO ticks (the paused-hold law: frozen
         * cursors, the K_X mute semantics' frozen class). */
        sh1_bgm_tick(dt);
        sh1_audio_tick();
        render_frame(&A->fb, &A->R, &cp);
        fb_to_argb(&A->fb, A->argb);
        win32_present(hwnd, A);

        lp_apply_props(A);

        /* the fps slider cap (0 = the engine's authentic 30) */
        double cap = g_lp_fps_cap > 0 ? (double)g_lp_fps_cap : A->maxFps;
        live_pace(t0, cap > 0 ? 1.0 / cap : 0.0);

        double t1 = now_sec();
        frames++; statT += t1 - t0;
        if (statT >= 0.25) {
            A->play.fps = (double)frames / statT;
            frames = 0; statT = 0;
        }

        /* msg_wploaded AFTER the first presented frame (the C# players
         * report it once the content is on screen) */
        if (!g_lp_loaded_reported) {
            g_lp_loaded_reported = 1;
            lp_send_loaded(1);
        }
    }

    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    g_lp_hwnd = NULL;
    g_lp_app = NULL;
    /* v50 (C-F2): the seam opened the device (W105) but never CLOSED it
     * — the win32/SDL loops in this same file close at exit (:1548/:1936);
     * on the waveOut backend up to 6 prepared/queued WAVEHDRs and the open
     * HWAVEOUT rode to process death (Windows reclaims them, but the
     * opens/ticks/CLOSES contract is the W104-A wave's own law, and the
     * leak would matter on any path that ever reuses the loop). */
    sh1_audio_device_close();
    if (tep) tep(1u);
    return 1;
}
#endif /* LIVELY_PLAYER */
static int run_realtime(LiveApp *A, int winW, int winH) {
#ifdef LIVELY_PLAYER
    (void)winW; (void)winH;
    return run_window_lively(A, g_lp_glb_path, g_lp_camdat_path,
                             g_lp_input_dir, g_lp_props_path);
#elif defined(_WIN32)
    return run_window_win32(A, winW, winH);
#else
    if (run_window_sdl(A, winW, winH)) return 1;
    if (run_window_x11(A)) return 1;
    LOG_ERR(
            "realtime: no window system available (no SDL2, no X11) —\n"
            "          rendering one deterministic shot instead\n");
    return 0;
#endif
}

/* headless realtime-loop simulation: N frames at fixed 1/rate steps.
 * With --duration/--save-final the last frame is bit-identical to
 * `--shot t=DURATION` (both simulate the same 30 Hz tick-lockstep
 * playback session — a 60 fps presentation shows the same frames duplicated),
 * proving the realtime path renders the same pixels as the deterministic
 * pipeline. */
/* V41 audit (E-12): sane scene-time bound for the deterministic time
 * arguments (--t / --shot t= / --r2shot t=) and the benchmark --duration
 * clamp below. One engine tick = 1/30 s, so 3600 s = 108k whole ticks —
 * a typo like t=1e9 would otherwise fast-forward 3e10 ticks (hours of
 * 100% CPU with no progress output).                                       */
#define CLI_T_MAX_S 3600.0

static int run_benchmark(LiveApp *A, int frames) {
    double rate = A->maxFps > 0 ? A->maxFps : 60.0;
    int n = frames;
    if (A->duration > 0) {
        /* --duration drives the run end-to-end (the frame-count arg is a
         * cap only when no duration is given)                              */
        /* V41 audit (E-13): the old `(int)(duration * rate)` cast was UB
         * for huge-but-finite durations — `--benchmark --duration 1e9`
         * cast 3e10 to a negative int, printed "benchmark: 0 frames",
         * exited 0 and silently wrote the t=0 frame as the "final" one.
         * Clamp BEFORE the cast: to the same scene-time bound the
         * --t/--shot caps use (a warning says so), and to INT_MAX so the
         * cast itself can never overflow (a huge --fps widens rate).   */
        double need = A->duration * rate + 2.0;
        double cap = CLI_T_MAX_S * rate + 2.0;
        if (need > cap) {
            LOG_ERR("benchmark: duration %.6g s exceeds the %.0f s "
                    "scene-time bound — clamping the run\n",
                    A->duration, CLI_T_MAX_S);
            need = cap;
            /* clamp the run's duration too, so the auto-quit boundary and
             * the --save-final phase forcing land on the CAPPED end (the
             * actually-simulated boundary), not the requested one      */
            A->duration = CLI_T_MAX_S;
        }
        if (need > (double)INT_MAX) need = (double)INT_MAX;
        n = (int)need;
    }
    double t0 = now_sec();
    int i;
    for (i = 0; i < n; i++) {
        double dt = 1.0 / rate;
        /* clamp the accumulated output time to --duration so the benchmark
         * ends exactly at the requested track time; whole ticks fire only
         * while they fit inside the duration (the engine renders no
         * partial tick). v20: the camera/light/snow advance together on
         * the 30 Hz tick grid via live_advance — between-tick output
         * frames duplicate the tick state (F(2k)==F(2k+1) at 60 fps). */
        if (A->duration > 0 && A->play.sessionT + dt > A->duration)
            dt = A->duration - A->play.sessionT;
        if (dt <= 0) break;
        /* W128-F: the frame wall + the ADVANCE/RENDER sub-zones (the same
         * per-frame body the window loops run — the measurement vehicle;
         * no-op without FOGPOC_STALLTAB) */
        double perfF0 = now_sec();
        sh1_perf_enter(SH1_PERF_FRAME);
        sh1_perf_enter(SH1_PERF_ADVANCE);
        CamPose cp = live_advance(A, dt);
        sh1_perf_exit();
        if (live_done(A)) {
            sh1_perf_exit();
            sh1_perf_frame((now_sec() - perfF0) * 1000.0);
            break;
        }
        sh1_perf_enter(SH1_PERF_RENDER);
        render_frame(&A->fb, &A->R, &cp);
        sh1_perf_exit();
        sh1_perf_exit();   /* FRAME */
        sh1_perf_frame((now_sec() - perfF0) * 1000.0);
    }
    double el = now_sec() - t0;
    LOG_INFO("benchmark: %d frames @ %.0f steps/s in %.3fs = %.2f ms/frame "
           "(%.1f fps sim throughput, NOT the 30 fps presentation) at %dx%d, final t=%.3f\n",
           i, rate, el, el * 1000.0 / (i > 0 ? i : 1),
           (double)i / (el > 0 ? el : 1e-9), A->fb.w, A->fb.h, A->play.t);
    return live_save_final(A) ? 0 : 1;
}

/* ----------------------------------------------------------------- CLI */
typedef struct { double t; char file[512]; } Shot;

/* V41 audit (E-9): the --shot array cap — the old `if (nShots < 64)`
 * silently DROPPED every shot past 64 (66 --shot args -> 64 files, no
 * warning, exit 0). The limit is now a named constant and a hard error. */
#define MAX_SHOTS 64

/* V41 audit (E-8): strict numeric CLI parsing. The numeric flags were
 * parsed with atoi/atof — and --snow-seed with a NULL-endptr strtoul,
 * which accepts trailing garbage IDENTICALLY (it is the END POINTER
 * that validates, not the function choice) — so "--worldstage 2abc"
 * silently booted stage 2 and "--track 0abc" selected track 0. Strict
 * rule: the WHOLE argument must be exactly one number; the existing
 * per-flag range checks then apply unchanged.                            */
static char *cli_long_end(const char *s, long *out) {
    char *end = NULL;
    long v;
    errno = 0;
    v = strtol(s, &end, 10);
    if (errno == ERANGE || end == s) return NULL;   /* no number / overflow */
    *out = v;
    return end;
}

static int cli_int(const char *s, int *out) {
    long v;
    char *end = cli_long_end(s, &v);
    if (!end || *end != '\0' || v < INT_MIN || v > INT_MAX) return 0;
    *out = (int)v;
    return 1;
}

static int cli_dbl(const char *s, double *out) {
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s || *end != '\0' || !isfinite(v)) return 0;
    *out = v;
    return 1;
}

/* V41 audit (E-12): the t= field inside the --shot/--r2shot key=value
 * lists ("t=12.5,file=...") — the number must end at ',' or at the end
 * of the string; anything else is trailing garbage.                      */
static int cli_time_kv(const char *s, double *out) {
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s || (*end != '\0' && *end != ',') || !isfinite(v)) return 0;
    *out = v;
    return 1;
}

/* W87-k (F2): the --acid-at/--acid-to/--smoke-at X,Y,Z triple — the
 * --glass-at parse form factorized: three finite floats, comma- or
 * space-separated inside ONE argument, or space-separated across argv
 * (--glass-at X Y Z). Advances *i past the consumed arguments; returns 0
 * (the caller prints the usage message) on a short/malformed triple. */
static int cli_xyz(int argc, char **argv, int *i, float v[3]) {
    int nv = 0;
    const char *q = argv[*i];
    for (int k = 0; k < 3; k++) {
        char *end = NULL;
        double d = strtod(q, &end);
        if (end == q || !isfinite(d)) break;
        v[nv++] = (float)d;
        q = end;
        while (*q == ',' || *q == ' ') q++;
    }
    /* V46-F12 (V45 A2-4 / V46-R1a A-11): "1,2,3xyz" / "1,2,3,4" — trailing
     * text after the third value was silently dropped; the argv form below
     * enforces *end == '\0' per word, the one-word form must too. */
    if (nv == 3 && *q != '\0') return 0;
    while (nv < 3 && *i + 1 < argc) {
        char *end = NULL;
        double d = strtod(argv[++*i], &end);
        if (end == argv[*i] || *end != '\0' || !isfinite(d)) return 0;
        v[nv++] = (float)d;
    }
    return nv == 3;
}

int main(int argc, char **argv) {
#if defined(LIVELY_PLAYER) && defined(_WIN32)
    /* S20 bug 2: a console window flashed at wallpaper startup. The
     * player exe is built with the CONSOLE subsystem (zig cc default),
     * so when Lively (a GUI app) launches it with redirected stdio the
     * loader still creates a fresh console for it. FreeConsole detaches
     * it; redirected stdio handles survive, so the IPC wire (stdout) and
     * the S18 stderr diagnostics are untouched.                               */
    {
        typedef long (WINAPI *free_console_fn)(void);
        HMODULE k32 = GetModuleHandleA("kernel32.dll");
        if (k32) {
            free_console_fn fc = (free_console_fn)
                (void *)GetProcAddress(k32, "FreeConsole");
            if (fc) fc();
        }
    }
#endif
    sh1_perf_init();   /* W128-F: FOGPOC_STALLTAB arms the freeze table */
    const char *glbPath = NULL, *camdatPath = NULL, *inputDir = NULL;
    char *glbPathOwned = NULL;   /* W72: the camdat-discovery strdup
                                    * (freed on every exit after the
                                    * boot; the discovery boot used
                                    * to leak it on ANY exit) */
    int camdatEnvOff = 0;  /* W59: --no-camdat-env — the camdat (auto or
                             * explicit) supplies the CAMERA TRACK ONLY; the
                             * room's own SH1X.env default boots (the anim
                             * matrix launchers' plain-default contract). */
    int camdatAuto = 0;    /* v33: auto-discovered camdat — its env is NOT
                            * authored for THIS room; the GLB SH1X.env owns
                            * the boot env in that case */
    const char *outdir = "shots";
    const char *timFile = NULL;
    int timView = -1, timPalette = 0;
    int w = 320, h = 224, winW = 960, winH = 672;
    int resExplicit = 0, winSizeExplicit = 0;   /* W78: --res / --window-size given */
    /* W78: --aspect43 [W] — the authentic PS1 4:3 presentation of the
     * engine-native 320x224 raster (resolved after the arg loop)        */
    int aspect43 = 0, presentW = 640;
    RenderOpts opts; memset(&opts, 0, sizeof(opts));
    opts.ps1 = 1; opts.linear = 0;     /* PSX wobble ON by default (v7)    */
    /* v15: DITHER DEFAULT ON — the PSX hardware behavior. DuckStation
     * (gpu_sw_backend.cpp:31 + :69-70 — W186-J re-pointed from the rotted
     * gpu.cpp:2988-2994; swanstation's gpu.cpp is 1499 lines): polygon dithering follows the draw-mode DTE bit
     * for every shaded or texture-modulated polygon (the SH1 engine's mesh
     * quads — the fog composite writes modulated GT4s), and the 4x4 matrix
     * (gpu_types.h:207-210 DITHER_MATRIX) is byte-identical to this PoC's
     * DITHER4 (DuckStation applies (value + offset) >> 3 — the same
     * clamp-then-truncate this PoC's quantize8+rgb_to_15bit_expand
     * performs). GPU RECTANGLE sprites never dither — but the weather/
     * fire particles are POLYGON prims (POLY_FT3/FT4, particle.c:2585/
     * :2815/:2995/:3086, fire.c's FT4s), and W79 brought the particle
     * blitters onto the same rule: a textured non-raw polygon dithers
     * whenever DTE is on (swanstation gpu_types.h:88-102
     * IsDitheringEnabled; the engine keeps dtd=1 via SetDrawMode —
     * bodyprog_80055028.c:130-131/:164 — W186-J: billboard.c has NO
     * SetDrawMode at all, the cite was wrong), so the snow/
     * rain/fire blitters take the flag too (sh1_render.c, W79).
     * --no-dither remains the opt-out; the camdat env dither field and the
     * CLI flag override the default exactly as before.                           */
    int dither = 1, snowEnabled = 1, wantWindow = 0, dbgItem = -1;
    int psxForced = -1;               /* v13: -1 CLI-silent (ps1 default on) */
    int ditherForced = -1;            /* v13: -1 CLI-silent                  */
    int snowForced = -1;              /* v13: -1 CLI-silent                  */
    int fireForced = -1;              /* W77: -1 CLI-silent (--fire / --no-fire) */
    unsigned fireSeed = FIRE_SEED_DEFAULT;   /* W77: --fire-seed            */
    int glassForced = -1;              /* W82: -1 CLI-silent (--glass / --no-glass) */
    int acidForced = -1;               /* W83: -1 CLI-silent (--acid / --no-acid) */
    int smokeForced = -1;              /* W83: -1 CLI-silent (--smoke / --no-smoke) */
    /* W87-k (F2): the two families' documented debug surfaces (the
     * sh1_acid.c / sh1_smoke.c headers) — the flags were documented but
     * never parsed; the globals they feed already existed (sh1_acid.c:443-
     * 449 / sh1_smoke.c:442-444). --acid-throw/--acid-every are seconds on
     * the 30 Hz tick grid (the --glass-break form); --acid-at/--acid-to/
     * --smoke-at are glTF metres (the --glass-at form). */
    unsigned acidSeed = ACID_SEED_DEFAULT;   /* --acid-seed                */
    double acidThrowT = 0.0;                 /* --acid-throw (s; 0 = the boot throw) */
    double acidEveryT = 0.0;                 /* --acid-every (s; 0 = once) */
    int acidAtSet = 0;                       /* --acid-at X,Y,Z (glTF m)   */
    float acidAt[3] = { 0.0f, 0.0f, 0.0f };
    int acidToSet = 0;                       /* --acid-to X,Y,Z (glTF m)   */
    float acidTo[3] = { 0.0f, 0.0f, 0.0f };
    unsigned smokeSeed = SMOKE_SEED_DEFAULT; /* --smoke-seed               */
    int smokeAtSet = 0;                      /* --smoke-at X,Y,Z (glTF m)  */
    float smokeAt[3] = { 0.0f, 0.0f, 0.0f };
    /* W102 A1-F2: the drool family's debug staging — the flags sh1_drool.c's
     * header documents (lines 161-199: --drool-seed, --drool-at, the strand
     * window --drool-strand/--drool-strand-close/--drool-strand-width, and
     * the verbatim idle drip's speed/heading --drool-speed/--drool-heading). */
    int droolForced = -1;               /* -1 CLI-silent (--drool / --no-drool) */
    int ufoForced = -1;                 /* W149: -1 CLI-silent (--ufo / --no-ufo) */
    int ufoBeam = 0;                    /* --ufo-beam: the close-up variant */
    int ufoAtSet = 0;                    /* --ufo-at X,Y,Z (glTF m)            */
    float ufoAt[3] = { 0.0f, 0.0f, 0.0f };
    unsigned ufoSeed = UFO_SEED_DEFAULT; /* W149: --ufo-seed                  */
    unsigned droolSeed = DROOL_SEED_DEFAULT;   /* --drool-seed             */
    int droolAtSet = 0;                 /* --drool-at X,Y,Z (glTF m)     */
    float droolAt[3] = { 0.0f, 0.0f, 0.0f };
    double droolStrandT = 0.0;          /* --drool-strand (s; the window opens) */
    double droolStrandCloseT = 3.0;     /* --drool-strand-close (s)         */
    int droolStrandWidth = 0;           /* --drool-strand-width (0..3)      */
    long droolSpeedL = 0;               /* --drool-speed (Q12, raw)          */
    long droolHeadingL = DROOL_Q12_ANGLE_180; /* --drool-heading (Q12, raw) */
    unsigned glassSeed = GLASS_SEED_DEFAULT;   /* W82: --glass-seed       */
    double glassBreakT = 0.0;          /* W82: --glass-break (seconds on the tick grid) */
    int glassAtSet = 0;                /* W82: --glass-at X,Y,Z (glTF metres, debug) */
    float glassAt[3] = { 0.0f, 0.0f, 0.0f };
    int fogForced = -1;                /* -1: follow camdat.json fogon     */
    int nightForced = -1;              /* v4: -1 camdat nighton, 0 day, 1 night */
    int flashlightForced = -1;         /* v4: -1 camdat flashlighton            */
    int nightPair0 = SH_PRESET_6_IDX;  /* v5: night pair — {6,3} (decomp idxs)   */
    int nightPair1 = SH_PRESET_3_IDX;  /*   (spot 1.3 beam; map0_s01_events.c:979) */
    int envPair0 = -1, envPair1 = -1;  /* v8: --envpair A,B (Gfx_MapEnvSet)      */
    int worldStage = -1;               /* v8: --worldstage N (WorldEnv_MapPresetSet) */
    int lensFlareType = -1;             /* v8: --lensflare N (enum-2 light source).
                                         * V41 audit (E-10): -1 = CLI-silent
                                         * sentinel — 0 is a LEGAL explicit value
                                         * (Default, ambient-only) and must beat
                                         * the camdat env, matching the
                                         * psxForced/ditherForced/snowForced
                                         * house style                               */
    int bootWeather = -1;              /* v8: --weather N (Particle_EnvironmentSet) */
    int bootWeatherTarget = -1;        /* v12: --weather-target N (sharedFunc_800D0B18,
                                         the runtime transition recipe, 0..8) */
    int armLightning = 0;              /* v8: --lightning (func_8003EDA8 at boot) */
    int listModes = 0;                 /* v8: --listmodes                          */
    int hudOn = 1;                     /* v9: on-screen HUD (H toggles)            */
    int bootMenu = 0;                  /* v9: start with the mode browser open     */
    const char *envDumpPath = NULL;
    const char *audioDumpPath = NULL;     /* W95: --audio-dump FILE.wav  */
    double audioDumpSec = 5.0;            /* W95: --audio-dump seconds   */
    int audioStatus = 0;                  /* W95: --audio-status         */
    int audioTest = 0;                    /* W105: --audio-test — the
                                          * 2 s 440 Hz beep through the
                                          * same device path (the silence
                                          * bisection tool) */
    int audioMute = 0;                    /* W95: --mute                 */
    int benchmark = 0, benchFrames = 600;
    unsigned snowSeed = SNOW_SEED_DEFAULT;
    double duration = 0.0, maxFps = 30.0;   /* v22: the authentic 30 fps
                                             * presentation (g_IntervalVBlanks=2);
                                             * --fps 60 = display-duplicate,
                                             * 0 = unlimited (benchmarking) */
    char saveFinal[512] = {0};
    CamOverrideFixed ovr; memset(&ovr, 0, sizeof(ovr)); ovr.fovDeg = 60.0f;
    Shot shots[MAX_SHOTS]; int nShots = 0;
    double tStart = 0.0;
    const char *fpDumpPath = NULL;
    const char *camDumpPath = NULL;
    int camDumpSteps = 200;
    int trackSel = -1;               /* --track N: select track index N */
    int fixcamLensFlare = -1;        /* W76: the booted game camera's own
                                     * per-zone lens flare (vc_main.c:108
                                     * Vc_LensFlareTypeGet reads the active
                                     * road every frame; the --fixcam path
                                     * now carries it into the boot) */
    int fixCamIdx = -1;              /* v50 (W70): --fixcam N — boot the
                                      * game's own Nth fixed camera from the
                                      * GLB's SH1X.cameras.fixedAngles   */
    /* W82 (camsys): --vcam — run the game's PER-TICK camera runtime
     * (src/sh1_vcam.c, the verbatim vcExecCamera port) instead of the
     * camdat track camera. Harry walks the active camdat track's path (or
     * the static --vcam-harry X Y Z spot, facing --vcam-face X Z); the
     * booted GLB's SH1X.cameras.zones is the road table. Opt-in: the
     * default camera paths are untouched.                              */
    int vcamOn = 0, vcamHarrySet = 0, vcamFaceSet = 0;
    v3 vcamHarry = {0, 0, 0}, vcamFace = {0, 0, 0};
    /* W84: --far-watch N (the look button: N >= 0.5 = held; Pad_ButtonHeldBind
     * (view) -> VC_PRS_F_VIEW_F -> vcRetFarWatchRate), --far-watch-t T (the
     * game time the button goes down, default 0 = from the boot),
     * --door-rail [N] (arm the through-door rail at the boot like the room
     * event's setCameraRail; N = the Nth setCameraRail map event, default 0;
     * Harry's boot pose = its destination map point — Game_PlayerMapPositionSet
     * — else the --vcam-harry / track pose), --door-rail-walk V (walk Harry
     * straight on from the door at V m/s).                                 */
    int farWatchOn = 0, farWatchHeld = 0, doorRailOn = 0, doorRailIdx = 0, doorRailWalkMps = 0;
    double farWatchAt = 0.0;
    /* W130: --vcam-walk V (the SCRIPTED WALK — Harry walks straight on from
     * the boot spot at V m/s along the boot facing, WITHOUT the through-door
     * rail; the per-tick gate's driver), --vcam-trace FILE (the per-tick
     * eye/watch/target dump — one line per vcExecCamera tick)          */
    int vcamWalkMps = 0;
    char vcamTracePath[512] = "";
    /* W103-A: --far-chara X,Y,Z — force ONE far chara (GLB metres) into the
     * camera's nearest-enemy scan (vcSetNearestEnemyDataInVC_WORK's analog),
     * the debug proof of the far-watch enemy branch; pairs with --far-watch 1
     * (the look button) to shift the watch target                              */
    int farCharaSet = 0;
    double farCharaX = 0, farCharaY = 0, farCharaZ = 0;
    /* v23: the R2 (self) view boot state (--r2view default ON: the feature
     * the user asked to see = the options-screen "Extra View Mode:
     * Self_View" ON; --no-r2view reverts to the engine's Normal)      */
    int r2Boot = 1;
    int r2Ctrl = 0;                  /* extraViewCtrl: 0 Normal, 1 Reverse */
    int r2Key = 'V';                 /* the view-button key                */
    struct { double t; double panYawDeg, panPitchDeg; char file[512]; }
        r2Shot = { 0, 0, 0, {0} };
    int r2ShotSet = 0;
    /* W80 — the DMS cutscene system (CUTSCENE_LOADER_DESIGN.md): the rip's
     * ANIM folder .DMS camera/actor track read DIRECTLY (no SH1X schema change
     * — the design doc §2/§6 "the PoC operates directly here"). */
    const char *cutPath = NULL;       /* --cutscene FILE.DMS             */
    const char *cutModeName = NULL;   /* W95-P4b: --cutscene-mode NAME —
                                       * the runtime-toggle surface's boot
                                       * form; resolved from the search
                                       * paths into cutPath at the boot    */
    double cutRate = 10.0;            /* --cutscene-rate R (playback fr/s)
                                       * W101/A1-F2: 10.0 — the corpus's
                                       * dominant engine rate (map0_s00_2
                                       * :142; the 1.0 fallback crawled
                                       * every non-OPEN cutscene 4-12x
                                       * slower than the engine) */
    const char *cutDumpPath = NULL;   /* --cutscene-dump FILE.csv         */
    /* W90b — the cutscene frame's engine systems: the border/fade UI
     * (--cutscene arms them; the state machines are verbatim, sh1_raster.c),
     * the velocity camera, and the LIGH/L_IN light audit */
    int cutDynamics = 0;              /* --cutscene-dynamics               */
    const char *cutLightDumpPath = NULL; /* --cutscene-light-dump F.csv     */
    /* W94-F2 — the ANM chara system: the .ANM skeletal playback (the
     * verbatim anim.c port, src/sh1_anm.c) + the chara GLB skin binding.
     * --chara GLB may repeat (up to 6 charas — W111: the ENGINE'S OWN
     * cap, the decomp's NPC_COUNT_MAX 6, chara.h:14 — the old 4 was
     * invented and dropped LITL+MAR from LAST3's 6-name finale roster);
     * each renders at the
     * DMS cutscene record (name-paired), else the room's charaSpawns,
     * else --chara-pos; the skin is driven by the chara's own .ANM. */
    char anmCharaGlbs[6][512]; int anmCharaCount = 0;   /* --chara F.GLB   */
    char anmCharaAnms[6][512]; int anmCharaAnmSet = 0;  /* --chara-anm F   */
    int anmCharaCounts[6]; int anmCharaCountSet = 0;    /* --chara-count N */
    int anmStatus = -1, anmStatusUpper = -1;            /* --anm-status   */
    int anmKfStart = -1, anmKfEnd = -1, anmKfRate = 30;  /* --anm-kf S:E:R */
    int anmKfSet = 0;
    float anmPosSet = 0, anmPosX = 0, anmPosY = 0, anmPosZ = 0; /* --chara-pos */
    float anmRotX = 0, anmRotY = 0, anmRotZ = 0;          /* --chara-rot   */
    const char *anmDumpPath = NULL;                     /* --anm-dump F   */
    const char *charaVertDumpPath = NULL;               /* --chara-vert-dump F (W97) */
    /* W134-A3: the finale's runtime animFileIdx swap — the
     * func_800E94C0 debug twin (--anm-swap CHARA:STEM, up to 4 rows —
     * the engine's own four: EndingCybil:SBL_LAST,
     * BloodyIncubator:BAR_LAST, EndingKaufmann:KAU_LAST,
     * Incubator:MAR_LAST) + the func_800E94F4 restore twin
     * (--anm-restore, applied after the swaps). Calls ONLY the public
     * src/sh1_anm.h API — the same face the sh1_dms.c driver wires. */
    char anmSwapRows[4][72]; int anmSwapCount = 0;      /* --anm-swap C:S */
    int anmRestore = 0;                                 /* --anm-restore   */
    /* W134-A3: the SetState twin (--anm-setstate CHARA:STATUS — the
     * Event_CharaAnimCmdExecute(CharaAnimCmd_SetState, &NPC, state)
     * face, events_util.c:97-113, the NPC branch ->
     * Chara_AnimStateSet -> the controller's
     * Model_AnimStatusKeyframeSet write; the packed status form is the
     * port's own k_dmsNpcSetStateFiles idiom) + the Chara_Load twin
     * (--anm-rebind FROM:TO — the spawn.c:13-20 load law's re-bind:
     * the engine's finale Chara_Load(Chara_EndingCybil) form). The
     * fc48 TIME SEED proof rides the SetState twin (RC-5). */
    char anmSetStateRows[8][72]; int anmSetStateCount = 0; /* C:STATUS */
    char anmRebindRows[8][72];  int anmRebindCount = 0;    /* F:T       */
    /* W135-A3: the GameFs_WeaponInfoUpdate twin (--anm-weapon NAME —
     * the AttackType enum name / the HB_WEP file / the stem; up to 4
     * rows: the arm + the FS_BUFFER_12 read per weapon, in CLI order).
     * Calls ONLY the public src/sh1_anm.h API (the same face the map
     * loader and the sh1_dms.c driver wire). */
    char anmWeaponRows[4][72]; int anmWeaponCount = 0;      /* NAME      */
    (void)anmCharaAnmSet;

    /* W143: the env twin of --verbose (read once, before the CLI loop so
     * an explicit flag is the tiebreaker if both ever appear). */
    if (getenv("FOGPOC_VERBOSE")) g_verbose = 1;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--glb") && i + 1 < argc) glbPath = argv[++i];
        else if (!strcmp(a, "--verbose") || !strcmp(a, "-v")) {
            /* W143: the verbose log tier (see g_verbose above).  The env
             * form FOGPOC_VERBOSE=1 rides the FOGPOC_STEPTRACE pattern so
             * headless harnesses/tests can opt in without a CLI edit. */
            g_verbose = 1;
        }
        else if (!strcmp(a, "--scan-all")) {
            /* W155: the explicit FULL corpus sweep — the lazy-voice scan
             * (only the required chara GLBs open; the voice index maps
             * the needed ids) is the default; this flag restores the
             * pre-W155 behavior (every staged .glb) on demand. */
            sh1_audio_scan_all_set(1);
        }
        else if (!strcmp(a, "--camdat") && i + 1 < argc) camdatPath = argv[++i];
        else if (!strcmp(a, "--no-camdat-env")) camdatEnvOff = 1;
        else if (!strcmp(a, "--input") && i + 1 < argc) inputDir = argv[++i];
        else if (!strcmp(a, "--out") && i + 1 < argc) outdir = argv[++i];
        else if (!strcmp(a, "--res") && i + 1 < argc) {
            int nc = 0;    /* V46-F12 (V41 E-8 completion / V46-R1a A-2):
                            * the WHOLE argument must be exactly WxH —
                            * sscanf("%dx%d") silently accepted "640x360abc" */
            if (sscanf(argv[++i], "%dx%d%n", &w, &h, &nc) != 2 || argv[i][nc] != '\0' ||
                w < 16 || h < 16 || w > 4096 || h > 4096) {
                LOG_ERR("bad --res\n"); return 1;
            }
            resExplicit = 1;
        }
        else if (!strcmp(a, "--aspect43")) {
            /* W78 — THE AUTHENTIC PS1 4:3 PRESENTATION. The console shows
             * its 320x224 NTSC progressive framebuffer (SCREEN_WIDTH x
             * FRAMEBUFFER_HEIGHT_PROGRESSIVE, screen/data.h) on a 4:3 TV; the GTE
             * projection is square-pixel (one focal length for both axes),
             * so the displayed pixel aspect is (4/3)/(320/224) = 0.9333 —
             * pixels 7.14 % taller than wide. The flag (a) locks the render
             * to the engine-native 320x224 raster (the 3D render itself is
             * NEVER scaled or re-projected) and (b) scales ONLY the
             * presentation — every PNG (--shot/--r2shot/--save-final/S) and
             * the realtime window — onto a 4:3 canvas by nearest-neighbor:
             * default 640x480 (x scale 640/320 = 2.0, y scale 480/224 =
             * 2.1428). The optional value is the output WIDTH (multiple of
             * 4; height = width*3/4) — the --benchmark [N] optional-arg
             * precedent. Without the flag nothing changes: a raw --res
             * render (320x224 shown square-pixel, or 640x360 16:9) is the
             * NON-authentic presentation and stays available.            */
            aspect43 = 1;
            /* W89: --aspect43 + --interlace now COMBINE (the 480i 4:3
             * resampler — the fields present at the 240p pixel aspect,
             * the 448-row weave at the 480i pixel aspect 1.8667; the
             * derivation at the W89 block, sh1_raster.c). The old
             * mutual exclusion ("out of this wave's scope") is gone. */
            if (i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])) {
                if (!cli_int(argv[++i], &presentW)) {            /* V41 (E-8) */
                    LOG_ERR("bad --aspect43 width (not a number: '%s')\n", argv[i]);
                    return 1;
                }
                if (presentW < 64 || presentW > 4096 || (presentW % 4) != 0) {
                    LOG_ERR("bad --aspect43 width %d (64..4096, a multiple of 4 "
                            "so the height width*3/4 is whole)\n", presentW);
                    return 1;
                }
            }
        }
        else if (!strcmp(a, "--interlace")) {
            /* W80 — THE AUTHENTIC 480i INTERLACED PRESENTATION. SH1's own
             * interlaced screens (the Konami boot logo 640x448, the credits
             * 512x448, the item inspection 320x448) run the 448-row
             * interlaced framebuffer at VRAM y=32; the ROOMS stay
             * progressive 320x224 (game_main.c:81) — so the default render
             * stays 240p and this flag is OPT-IN. Each written frame is
             * one VSync drawing pass onto the HIDDEN field's lines (the
             * game's SetDrawMode dfe=0 never allows drawing to the
             * displayed field — the 480i GPU skips it), scanned out as
             * `<base>_even.png` / `<base>_odd.png` (every other VRAM row,
             * named by the drawn field's parity); each even-field pass
             * completes a full interlaced frame, also written as the
             * 448-row weave `<base>_480i.png`. Two shots at consecutive
             * ticks render the ODD/EVEN pair; W89: COMBINES with
             * --aspect43 (every interlace PNG presented onto the 4:3
             * canvas — the weave at the 480i pixel aspect). See the full
             * model + citations at frame_interlace_blit (sh1_raster.c). */
            g_interlace = 1;
        }
        else if (!strcmp(a, "--ps1") || !strcmp(a, "--wobble")) {
            /* W80-c: --ps1 = the authentic PS1 look — the GTE fixed-point
             * vertex transform (the console's own arithmetic, via the
             * committed sh1_gte.c TU) with the affine/15-bit raster. */
            opts.ps1 = 1; opts.linear = 0; psxForced = 1;
        }
        else if (!strcmp(a, "--modern") || !strcmp(a, "--no-wobble")) {
            /* W80-c: --modern is the documented OPT-OUT of the PS1 look —
             * the legacy float mvp/NDC vertex transform + perspective-
             * correct UV + 24-bit output (the full modern renderer). */
            opts.ps1 = 0; opts.linear = 1; psxForced = 0;
        }
        else if (!strcmp(a, "--dither")) { dither = 1; ditherForced = 1; }
        else if (!strcmp(a, "--no-dither")) { dither = 0; ditherForced = 0; }
        else if (!strcmp(a, "--nofog")) fogForced = 0;
        else if (!strcmp(a, "--fog")) fogForced = 1;
        else if (!strcmp(a, "--night")) nightForced = 1;      /* v4 */
        else if (!strcmp(a, "--day")) nightForced = 0;        /* v4 */
        else if (!strcmp(a, "--nightpair") && i + 1 < argc) {
            /* v5: the NIGHT preset pair (the first N press), by decomp
             * MAP_EFFECTS_INFOS index. The N key then cycles
             * day -> this pair -> the other authentic pair -> day.
             * 6,3 = the early night street (fog 14 m black + spot 1.3;
             *       map0_s01_events.c:979 — DEFAULT)
             * 7,4 = the later/nightmare street (fog 9.3 m THICK black +
             *       spot 0.7; map0_s02_events.c:118, map6_s01_2.c:557)   */
            int p0 = -1, p1 = -1, nc = 0;   /* V46-F12 (V41 E-8 / V46-R1a A-4):
                                              * no trailing text — "6,3abc" was accepted */
            if (sscanf(argv[++i], "%d,%d%n", &p0, &p1, &nc) == 2 && argv[i][nc] == '\0') {
                int l0 = sh_preset_local_from_decomp(p0);
                int l1 = sh_preset_local_from_decomp(p1);
                if (l0 < 0 || l1 < 0) {
                    LOG_ERR("--nightpair: presets %d,%d out of range "
                            "(available: ALL 0..20 since v8)\n", p0, p1);
                    return 1;
                }
                nightPair0 = l0; nightPair1 = l1;
            } else {
                LOG_ERR("bad --nightpair (use e.g. 7,4 or 6,3)\n");
                return 1;
            }
        }
        else if (!strcmp(a, "--envpair") && i + 1 < argc) {
            /* v8: Gfx_MapEnvSet(A, B) — ANY pair of the 21 presets. The
             * authentic pairs (from the decomp call sites) are listed by
             * --listmodes. Boot override (the N cycle is unchanged).      */
            int p0 = -1, p1 = -1, nc = 0;   /* V46-F12 (V41 E-8 / V46-R1a A-4):
                                              * no trailing text — "6,3abc" was accepted */
            if (sscanf(argv[++i], "%d,%d%n", &p0, &p1, &nc) == 2 && argv[i][nc] == '\0') {
                if (sh_preset_local_from_decomp(p0) < 0 ||
                    sh_preset_local_from_decomp(p1) < 0) {
                    LOG_ERR("--envpair: presets %d,%d out of range 0..20\n", p0, p1);
                    return 1;
                }
                envPair0 = p0; envPair1 = p1;
            } else {
                LOG_ERR("bad --envpair (use e.g. 2,2 or 6,5)\n");
                return 1;
            }
        }
        else if (!strcmp(a, "--worldstage") && i + 1 < argc) {
            /* v8: WorldEnv_MapPresetSet(mapHdr) — field_16 world stage:
             *   1 = day     -> {1,1} (exterior; interior+chunk -> {2,2})
             *   2 = night   -> {6,3} (exterior; interior+chunk -> {7,4})
             *   3 = nowheres-> {9,9}
             * Our room is exterior (THR): hasActiveChunk = false.          */
            if (!cli_int(argv[++i], &worldStage)) {     /* V41 (E-8) */
                LOG_ERR("bad --worldstage (not a number: '%s')\n", argv[i]);
                return 1;
            }
            if (worldStage < 1 || worldStage > 3) {
                LOG_ERR("bad --worldstage (1 day, 2 night, 3 {9,9})\n");
                return 1;
            }
        }
        else if (!strcmp(a, "--anims-demo")) {
            /* v27: treat event gates as SET (engine state after the story
             * events): the cutscene anims play — the drawbridge door slam,
             * the locker kick, the boiler light flicker, the rides spin.
             * v33: this is now the DEFAULT (g_animsDemo starts 1); the
             * flag remains as an explicit force. */
            g_animsDemo = 1;
            g_animsForced = 1;
        }
        else if (!strcmp(a, "--no-anims")) {
            /* v33 (S20): the engine-fresh opt-out — every event-gated
             * driver idles at its authored rot0 pose (the pre-v33
             * default; regression A/B for the byte-identical contracts). */
            g_animsDemo = 0;
            g_animsForced = 0;
        }
        else if (!strcmp(a, "--maplink") && i + 1 < argc) {
            /* v27: 1 = merge neighbor GLBs when present (default), 0 =
             * single room only (regression A/B) */
            int ml = 0;    /* V46-F12 (V41 E-8 completion / V46-R1a A-6):
                            * atoi accepted "1abc" */
            if (!cli_int(argv[++i], &ml)) {
                LOG_ERR("bad --maplink (0 or 1: '%s')\n", argv[i]);
                return 1;
            }
            g_mapLinkLoad = ml != 0;
        }
        else if (!strcmp(a, "--chunk-stream") && i + 1 < argc) {
            /* FLEET-5 (W108-a): 1 = the engine's own per-frame neighbour
             * proximity law (WorldMap_ChunkLoad, world/map.c:740-807 — the
             * neighbours merged at boot get a per-frame 'active chunk'
             * draw flag from the camera's position; DEFAULT), 0 = the
             * v27 static merge (regression A/B: every merged neighbour
             * always draws). The merge itself is unchanged either way. */
            int cs = 0;    /* V46-F12 class: cli_int rejects "1abc" */
            if (!cli_int(argv[++i], &cs)) {
                LOG_ERR("bad --chunk-stream (0 or 1: '%s')\n", argv[i]);
                return 1;
            }
            g_chunkStream = cs != 0;
        }
        else if (!strcmp(a, "--maplink-dir") && i + 1 < argc) {
            /* W90c (the 4-chunk composite): an EXTRA search dir for the
             * mapLink neighbor probe (repeatable, max 8; probed in order
             * AFTER the active GLB's own dir). The engine's chunk grid
             * streams EVERY <tag><XX><ZZ> room of the map (WorldMap_
             * MakeGrid map.c:405-422; WorldMap_ChunkInit :659-702 keeps
             * 4 active chunks) — a full-corpus dir (glbs_all) supplies
             * neighbors a per-room shipped set (glbs_anim) does not
             * carry. A neighbor absent from every probed dir stays the
             * v27 silent no-op. */
            sh1x_maplink_dir_add(argv[++i]);
        }
        else if (!strcmp(a, "--brightness") && i + 1 < argc) {
            /* W90c: the in-game Options brightness slider, 0..7
             * (options.c:2056-2066; default 3 = settings_reset.c:19).
             * Feeds the WorldEnv_Apply knob VERBATIM (effects.c:909:
             * Q12_MULT(brightnessIntensity, cfg*8+4)) — the night
             * screenBrightness G4's color. A capture taken at a
             * different slider position reads a different void base
             * (3 -> 24, 4 -> 33 in 8-bit). */
            int b = atoi(argv[++i]);
            if (b < 0 || b > 7) {
                LOG_ERR("--brightness: N must be 0..7 "
                                "(the Options slider range)\n");
                return 1;
            }
            g_cfgBrightness = b;
        }
        else if (!strcmp(a, "--userlight") && i + 1 < argc) {
            /* v26 task 3: user-programmable light. "off"=engine anchor;
             * "x,y,z"=free world light; "ahead:D"=D m ahead of camera.
             * T7 (v35): sets g_userLightCLI — the CLI beats the camdat
             * models[].light block (the standing precedence).           */
            const char *v = argv[++i];
            g_userLightCLI = 1;
            if (!strcmp(v, "off")) { g_userLightMode = 0; }
            else if (!strncmp(v, "ahead:", 6)) {
                /* V46-F12 (V45 A2 / V46-R1a A-7): the whole value must be
                 * ONE finite number — atof took the "3abc" prefix silently.
                 * cli_dbl also subsumes the old V42 D-3 NaN/Inf reject
                 * (its !isfinite guard). The <0 clamp (the engine anchor's
                 * own rule) is kept. */
                double aheadD;
                if (!cli_dbl(v + 6, &aheadD)) {
                    LOG_ERR("--userlight ahead:D: D must be a finite number: '%s'\n", v + 6);
                    return 1;
                }
                g_userLightMode = 2;
                g_userLightAheadM = (float)aheadD;
                if (g_userLightAheadM < 0) g_userLightAheadM = 0;
            } else {
                float fx2, fy2, fz2;
                if (sscanf(v, "%f,%f,%f", &fx2, &fy2, &fz2) == 3) {
                    /* V42 D-3: reject NaN/Inf world positions */
                    if (!(fx2 == fx2 && fy2 == fy2 && fz2 == fz2) ||
                        fx2 == (float)HUGE_VAL || fx2 == -(float)HUGE_VAL ||
                        fy2 == (float)HUGE_VAL || fy2 == -(float)HUGE_VAL ||
                        fz2 == (float)HUGE_VAL || fz2 == -(float)HUGE_VAL)
                        { LOG_ERR("--userlight x,y,z: values must be finite\n"); return 1; }
                    g_userLightMode = 1;
                    g_userLightWorld[0] = fx2; g_userLightWorld[1] = fy2;
                    g_userLightWorld[2] = fz2;
                } else {
                    LOG_ERR("--userlight expects off | x,y,z | ahead:D\n");
                    return 1;
                }
            }
        }
        else if (!strcmp(a, "--userlightrot") && i + 1 < argc) {
            /* T7 (v35): the user light AIM — pitch,yaw degrees (the roll
             * has no engine term, parsed for symmetry). The VERBATIM
             * default -15,0 = Harry's lightRotation (Game_Flashlight-
             * AttribsSet); any authored value feeds func_8003F4DC's rot
             * math (the angle distinction). */
            float p2 = 0.0f, y2 = 0.0f, r2 = 0.0f;
            int got = sscanf(argv[++i], "%f,%f,%f", &p2, &y2, &r2);
            if (got == 2 || got == 3) {
                /* V42 D-3: reject NaN/Inf aim angles */
                if (!(p2 == p2 && y2 == y2 && r2 == r2) ||
                    p2 == (float)HUGE_VAL || p2 == -(float)HUGE_VAL ||
                    y2 == (float)HUGE_VAL || y2 == -(float)HUGE_VAL ||
                    r2 == (float)HUGE_VAL || r2 == -(float)HUGE_VAL)
                    { LOG_ERR("--userlightrot: values must be finite\n"); return 1; }
                g_userLightCLI = 1;
                g_userLightHasRot = 1;
                g_userLightRot[0] = p2; g_userLightRot[1] = y2;
                g_userLightRot[2] = (got == 3) ? r2 : 0.0f;
            } else {
                LOG_ERR("--userlightrot expects pitch,yaw[,roll] degrees\n");
                return 1;
            }
        }
        else if (!strcmp(a, "--lensflare") && i + 1 < argc) {
            /* v8: the enum-2 directional light source (func_8003F4DC):
             * 0 Default (lightWeight 0 — ambient only) | 1 Custom | 2..5
             * Preset1..4 ((-20,195) (-20,-75) (-20,15) (-20,105) degs).
             * The engine reads the CURRENT ROAD's lens_flare (road data,
             * not part of the room rip) — an explicit parameter here.     */
            if (!cli_int(argv[++i], &lensFlareType)) {  /* V41 (E-8) */
                LOG_ERR("bad --lensflare (not a number: '%s')\n", argv[i]);
                return 1;
            }
            if (lensFlareType < 0 || lensFlareType > 5) {
                LOG_ERR("bad --lensflare (0..5)\n");
                return 1;
            }
        }
        else if (!strcmp(a, "--weather") && i + 1 < argc) {
            /* v41 audit (E-1): the i+1<argc guard was MISSING on this one
             * value flag — a trailing --weather read argv[argc] (NULL) ->
             * atoi(NULL) = SIGSEGV (verified exit 139). With the guard the
             * missing-value case falls to "unknown arg" exactly like every
             * other value flag (--lensflare, --weather-target, ...). */
            /* v8: Particle_EnvironmentSet(arg0, field_16=1) at boot — the
             * map-load recipe (instant weather, no transition):
             * 0 none | 1 snow | 2 snow(+wind flag) | 5 rain | 6 rain(+wind) */
            if (!cli_int(argv[++i], &bootWeather)) {    /* V41 (E-8) */
                LOG_ERR("bad --weather (not a number: '%s')\n", argv[i]);
                return 1;
            }
            if (bootWeather != 0 && bootWeather != 1 && bootWeather != 2 &&
                bootWeather != 5 && bootWeather != 6) {
                LOG_ERR("bad --weather (0 none, 1 snow, 2 snow+, 5 rain, 6 rain+)\n");
                return 1;
            }
        }
        else if (!strcmp(a, "--weather-target") && i + 1 < argc) {
            /* v12: sharedFunc_800D0B18(N) at boot — the RUNTIME weather
             * transition recipe (the map0_s00_2.c:1541 snow->rain event
             * path), full engine argument range 0..8:
             *   0 none            5 rain wind0
             *   1 snow wind0      6 rain wind1 (the game's own event arg)
             *   2 snow wind1      7 rain wind2
             *   3 snow wind2      8 rain wind3
             *   4 snow wind3
             * Starts the 512-tick sine cross-fade with the verbatim bank
             * counts, the 800DD592 spawn-type switch and (for wind >= 2)
             * the live wind ramp. */
            if (!cli_int(argv[++i], &bootWeatherTarget)) {  /* V41 (E-8) */
                LOG_ERR("bad --weather-target (not a number: '%s')\n", argv[i]);
                return 1;
            }
            if (bootWeatherTarget < 0 || bootWeatherTarget > 8) {
                LOG_ERR("bad --weather-target (0..8: 0 none, 1-4 snow wind0-3, 5-8 rain wind0-3)\n");
                return 1;
            }
        }
        else if (!strcmp(a, "--lightning")) {
            /* v8: arm func_8003EDA8's one-shot flashEffect at boot        */
            armLightning = 1;
        }
        else if (!strcmp(a, "--listmodes")) {
            listModes = 1;
        }
        else if (!strcmp(a, "--preset") && i + 1 < argc) {
            /* v9: Gfx_MapEnvSet(N,N) at boot — sugar for --envpair N,N.
             * ALL 21 presets selectable (identical pairs are engine-legal:
             * {16,16} {13,13} {18,18} ...).                                 */
            int p;
            if (!cli_int(argv[++i], &p)) {              /* V41 (E-8) */
                LOG_ERR("bad --preset (not a number: '%s')\n", argv[i]);
                return 1;
            }
            if (sh_preset_local_from_decomp(p) < 0) {
                LOG_ERR("bad --preset (0..20)\n");
                return 1;
            }
            envPair0 = p; envPair1 = p;
        }
        else if (!strcmp(a, "--no-hud")) hudOn = 0;      /* v9 */
        else if (!strcmp(a, "--menu")) bootMenu = 1;      /* v9: browser open at boot */
        /* ---- v23: the R2 (self) view — the engine SELF_VIEW system ---- */
        else if (!strcmp(a, "--r2view")) r2Boot = 1;   /* extraViewMode Self_View  */
        else if (!strcmp(a, "--no-r2view")) r2Boot = 0;/* extraViewMode Normal     */
        else if (!strcmp(a, "--r2ctrl") && i + 1 < argc) {
            /* extraViewCtrl: normal = self view while held, reverse = unless held */
            const char *m = argv[++i];
            if (!strcmp(m, "normal") || !strcmp(m, "n")) r2Ctrl = 0;
            else if (!strcmp(m, "reverse") || !strcmp(m, "r")) r2Ctrl = 1;
            else { LOG_ERR("bad --r2ctrl (normal|reverse)\n"); return 1; }
        }
        else if (!strcmp(a, "--r2-key") && i + 1 < argc) {
            /* the view-button key (the engine's configurable controller
             * mapping, settings_reset.c; PoC default 'V')                 */
            const char *k = argv[++i];
            if (strlen(k) != 1 || !isalpha((unsigned char)k[0])) {
                LOG_ERR("bad --r2-key (single letter A-Z)\n"); return 1;
            }
            r2Key = toupper((unsigned char)k[0]);
        }
        else if (!strcmp(a, "--r2shot") && i + 1 < argc) {
            /* --r2shot t=12.5,pan=60,-3,file=name.png — deterministic R2-view
             * still: the view button held from t=0, the pan input driven to
             * the target yaw/pitch at the engine rate; prints the achieved
             * head offsets + the effective corrected pan (restriction proof) */
            double tt = 0, py = 0, pp = 0; char fn[512] = {0};
            const char *s = argv[++i];
            const char *c1 = strstr(s, "t=");
            const char *c2 = strstr(s, "file=");
            const char *c3 = strstr(s, "pan=");
            /* w63 (f2, ex-W62-B): same fieldless-argument hole as --shot —
             * a bare path/name booted the R2 still at t=0 under the default
             * r2shot_00000.00.png name, exit 0, the argument ignored. */
            if (!c1 && !c2 && !c3) {
                LOG_ERR("bad --r2shot '%s' (use t=SEC,pan=Y,P and/or file=NAME.png)\n", s);
                return 1;
            }
            if (c1 && !cli_time_kv(c1 + 2, &tt)) {   /* V41 (E-8/E-12) */
                LOG_ERR("bad --r2shot t= (not a finite number)\n");
                return 1;
            }
            if (tt < 0) {                             /* V41 (E-12) */
                LOG_ERR("bad --r2shot t= (must be >= 0 seconds)\n");
                return 1;
            }
            if (tt > CLI_T_MAX_S) {
                LOG_ERR("--r2shot t=%.6g s exceeds the %.0f s scene-time "
                        "bound — capping\n", tt, CLI_T_MAX_S);
                tt = CLI_T_MAX_S;
            }
            if (c3) {
                /* V46-F12 (V41 E-8/E-12 / V46-R1a A-8): each pan= number
                 * must be a full token ending at ',' or the end (the
                 * cli_time_kv rule) — the sscanf/atof prefix-parse silently
                 * took "60abc" as 60 and "abc" as 0. A trailing ",file=..."
                 * stays LEGAL (the value may end at its ',' — the field
                 * order t=,pan=,file= is the documented form). */
                char *e1 = NULL, *e2 = NULL;
                py = strtod(c3 + 4, &e1);
                if (e1 == c3 + 4 || (*e1 != '\0' && *e1 != ',')) {
                    LOG_ERR("bad --r2shot pan= (values must be finite)\n");
                    return 1;
                }
                if (*e1 == ',') {
                    pp = strtod(e1 + 1, &e2);
                    if (e2 == e1 + 1 || (*e2 != '\0' && *e2 != ',')) {
                        LOG_ERR("bad --r2shot pan= (values must be finite)\n");
                        return 1;
                    }
                }
            }
            /* v41 audit (E-4, pr_25): cli_time_kv already rejects inf/nan
             * (its !isfinite(v) guard); the pan= pair feeds
             * llround(deg/360*4096) — non-finite pan is UB there. */
            if (c3 && (!isfinite(py) || !isfinite(pp))) {
                LOG_ERR("bad --r2shot pan= (values must be finite)\n");
                return 1;
            }
            if (c2) snprintf(fn, sizeof(fn), "%s", c2 + 5);
            if (!fn[0]) snprintf(fn, sizeof(fn), "r2shot_%08.2f.png", tt);
            r2Shot.t = tt; r2Shot.panYawDeg = py; r2Shot.panPitchDeg = pp;
            snprintf(r2Shot.file, sizeof(r2Shot.file), "%s", fn);
            r2ShotSet = 1; nShots = 0;          /* the r2shot replaces shots */
        }
        else if (!strcmp(a, "--flashlight")) flashlightForced = 1;   /* v4 */
        else if (!strcmp(a, "--no-flashlight")) flashlightForced = 0;/* v4 */
        else if (!strcmp(a, "--env-dump") && i + 1 < argc) envDumpPath = argv[++i];
        else if (!strcmp(a, "--audio-dump") && i + 1 < argc) audioDumpPath = argv[++i];
        else if (!strcmp(a, "--audio-seconds") && i + 1 < argc) {
            if (!cli_dbl(argv[++i], &audioDumpSec) || audioDumpSec <= 0 ||
                audioDumpSec > 600) {
                /* W186-F: exit 1 — the CLI's own error convention (the
                 * lone 'return 2' among ~100 arg errors; scripts that
                 * branch on rc saw an undocumented third code). */
                LOG_ERR("bad --audio-seconds\n"); return 1;
            }
        }
        else if (!strcmp(a, "--audio-status")) audioStatus = 1;
        else if (!strcmp(a, "--audio-test")) audioTest = 1;
        else if (!strcmp(a, "--mute")) audioMute = 1;
        else if (!strcmp(a, "--nosnow")) { snowEnabled = 0; snowForced = 0; }
        else if (!strcmp(a, "--snow")) { snowEnabled = 1; snowForced = 1; }
        /* W77: the fire particle family (fire.c) — --fire force-enables it
         * for the room's overlay even without the SH1X.envEffects gate
         * (the test-render switch), --no-fire disables it. */
        else if (!strcmp(a, "--no-fire")) { fireForced = 0; }
        else if (!strcmp(a, "--fire")) { fireForced = 1; }
        /* W82: the glass particle family (glass.c) — --glass force-enables it
         * for the room's overlay even without the SH1X.envEffects gate and
         * fires the overlay's cutscene break(s) at the --glass-break tick (the
         * test-render switch: the family is event-driven, no sustained
         * emitter); --no-glass disables it. --glass-at X,Y,Z shifts the break
         * origin to the glTF point (a room without the cafe chunk can stage
         * it; the pane normal moves with it). */
        else if (!strcmp(a, "--no-glass")) { glassForced = 0; }
        else if (!strcmp(a, "--glass")) { glassForced = 1; }
        else if (!strcmp(a, "--no-acid")) { acidForced = 0; }
        else if (!strcmp(a, "--acid")) { acidForced = 1; }
        else if (!strcmp(a, "--no-smoke")) { smokeForced = 0; }
        else if (!strcmp(a, "--smoke")) { smokeForced = 1; }
        /* W87-k (F2): the acid/smoke debug surfaces — VERBATIM the flags
         * the family headers document (sh1_acid.c:101-133 event/RNG
         * sections, sh1_smoke.c:100-129). The seconds flags take the
         * --glass-break validation form; the triples take the --glass-at
         * form (cli_xyz). */
        else if (!strcmp(a, "--acid-seed") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            unsigned long n = strtoul(v, &end, 0);
            /* V46-F12 (V46-R1a A-9): strtoul wraps "-1" to ULONG_MAX
             * silently (legal C negation) — reject the leading '-' like
             * every other flag. */
            if (*v == '-' || end == v || *end != '\0') {
                LOG_ERR("bad --acid-seed (not a number: '%s')\n", v);
                return 1;
            }
            acidSeed = (unsigned)n;
        }
        else if (!strcmp(a, "--acid-throw") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            double d = strtod(v, &end);
            if (end == v || *end != '\0' || !isfinite(d) || d < 0.0) {
                LOG_ERR("bad --acid-throw (must be a finite >= 0 number of seconds: '%s')\n", v);
                return 1;
            }
            acidThrowT = d;
        }
        else if (!strcmp(a, "--acid-every") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            double d = strtod(v, &end);
            if (end == v || *end != '\0' || !isfinite(d) || d < 0.0) {
                LOG_ERR("bad --acid-every (must be a finite >= 0 number of seconds: '%s')\n", v);
                return 1;
            }
            acidEveryT = d;
        }
        else if (!strcmp(a, "--acid-at") && i + 1 < argc) {
            i++;                               /* the triple's first argument */
            if (!cli_xyz(argc, argv, &i, acidAt)) {
                LOG_ERR("bad --acid-at (expect X,Y,Z glTF metres)\n");
                return 1;
            }
            acidAtSet = 1;
        }
        else if (!strcmp(a, "--acid-to") && i + 1 < argc) {
            i++;                               /* the triple's first argument */
            if (!cli_xyz(argc, argv, &i, acidTo)) {
                LOG_ERR("bad --acid-to (expect X,Y,Z glTF metres)\n");
                return 1;
            }
            acidToSet = 1;
        }
        else if (!strcmp(a, "--smoke-seed") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            unsigned long n = strtoul(v, &end, 0);
            /* V46-F12 (V46-R1a A-9): strtoul wraps "-1" to ULONG_MAX
             * silently (legal C negation) — reject the leading '-' like
             * every other flag. */
            if (*v == '-' || end == v || *end != '\0') {
                LOG_ERR("bad --smoke-seed (not a number: '%s')\n", v);
                return 1;
            }
            smokeSeed = (unsigned)n;
        }
        else if (!strcmp(a, "--smoke-at") && i + 1 < argc) {
            i++;                               /* the triple's first argument */
            if (!cli_xyz(argc, argv, &i, smokeAt)) {
                LOG_ERR("bad --smoke-at (expect X,Y,Z glTF metres)\n");
                return 1;
            }
            smokeAtSet = 1;
        }
        /* W102 A1-F2: the drool debug surfaces — VERBATIM the flags
         * sh1_drool.c's header documents (the --acid/--smoke discipline:
         * the seed/seconds/number validation forms; the triple takes the
         * --glass-at cli_xyz form). */
        else if (!strcmp(a, "--no-drool")) { droolForced = 0; }
        else if (!strcmp(a, "--drool")) { droolForced = 1; }
        else if (!strcmp(a, "--drool-seed") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            unsigned long n = strtoul(v, &end, 0);
            if (*v == '-' || end == v || *end != '\0') {
                LOG_ERR("bad --drool-seed (not a number: '%s')\n", v);
                return 1;
            }
            droolSeed = (unsigned)n;
        }
        else if (!strcmp(a, "--drool-at") && i + 1 < argc) {
            i++;                               /* the triple's first argument */
            if (!cli_xyz(argc, argv, &i, droolAt)) {
                LOG_ERR("bad --drool-at (expect X,Y,Z glTF metres)\n");
                return 1;
            }
            droolAtSet = 1;
        }
        else if (!strcmp(a, "--drool-strand") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            double d = strtod(v, &end);
            if (*v == '-' || end == v || *end != '\0' || !isfinite(d) || d < 0.0) {
                LOG_ERR("bad --drool-strand (must be a finite >= 0 number of seconds: '%s')\n", v);
                return 1;
            }
            droolStrandT = d;
        }
        else if (!strcmp(a, "--drool-strand-close") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            double d = strtod(v, &end);
            if (*v == '-' || end == v || *end != '\0' || !isfinite(d) || d < 0.0) {
                LOG_ERR("bad --drool-strand-close (must be a finite >= 0 number of seconds: '%s')\n", v);
                return 1;
            }
            droolStrandCloseT = d;
        }
        else if (!strcmp(a, "--drool-strand-width") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            long n = strtol(v, &end, 0);
            if (end == v || *end != '\0' || n < 0 || n > 3) {
                LOG_ERR("bad --drool-strand-width (expect 0..3: '%s')\n", v);
                return 1;
            }
            droolStrandWidth = (int)n;
        }
        else if (!strcmp(a, "--drool-speed") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            long n = strtol(v, &end, 0);
            if (end == v || *end != '\0') {
                LOG_ERR("bad --drool-speed (not a Q12 number: '%s')\n", v);
                return 1;
            }
            droolSpeedL = n;
        }
        else if (!strcmp(a, "--drool-heading") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            long n = strtol(v, &end, 0);
            if (end == v || *end != '\0') {
                LOG_ERR("bad --drool-heading (not a Q12 angle: '%s')\n", v);
                return 1;
            }
            droolHeadingL = n;
        }
        /* W149: the UFO family's debug surfaces — the flags sh1_ufo.c's
         * header documents (the --drool/--acid discipline: the --ufo force
         * pair, the seed validation form, the --ufo-at triple the
         * --drool-at cli_xyz form, and the beam arm switch). */
        else if (!strcmp(a, "--no-ufo")) { ufoForced = 0; }
        else if (!strcmp(a, "--ufo")) { ufoForced = 1; }
        else if (!strcmp(a, "--ufo-seed") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            unsigned long n = strtoul(v, &end, 0);
            if (*v == '-' || end == v || *end != '\0') {
                LOG_ERR("bad --ufo-seed (not a number: '%s')\n", v);
                return 1;
            }
            ufoSeed = (unsigned)n;
        }
        else if (!strcmp(a, "--ufo-at") && i + 1 < argc) {
            i++;                               /* the triple's first argument */
            if (!cli_xyz(argc, argv, &i, ufoAt)) {
                LOG_ERR("bad --ufo-at (expect X,Y,Z glTF metres)\n");
                return 1;
            }
            ufoAtSet = 1;
        }
        else if (!strcmp(a, "--ufo-beam")) { ufoBeam = 1; }
        else if (!strcmp(a, "--glass-seed") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            unsigned long n = strtoul(v, &end, 0);
            /* V46-F12 (V46-R1a A-9): strtoul wraps "-1" to ULONG_MAX
             * silently (legal C negation) — reject the leading '-' like
             * every other flag. */
            if (*v == '-' || end == v || *end != '\0') {
                LOG_ERR("bad --glass-seed (not a number: '%s')\n", v);
                return 1;
            }
            glassSeed = (unsigned)n;
        }
        else if (!strcmp(a, "--glass-break") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            double d = strtod(v, &end);
            if (end == v || *end != '\0' || !isfinite(d) || d < 0.0) {
                LOG_ERR("bad --glass-break (must be a finite >= 0 number of seconds: '%s')\n", v);
                return 1;
            }
            glassBreakT = d;
        }
        else if (!strcmp(a, "--glass-at") && i + 1 < argc) {
            /* three glTF metres, comma- or space-separated (the --cam form) */
            float v[3];
            int nv = 0;
            const char *q = argv[++i];
            for (int k = 0; k < 3; k++) {
                char *end = NULL;
                double d = strtod(q, &end);
                if (end == q || !isfinite(d)) break;
                v[k] = (float)d;
                nv++;
                q = end;
                while (*q == ',' || *q == ' ') q++;
            }
            /* V46-F12 (V45 A2-4 / V46-R1a A-11): the same trailing-text
             * rule as cli_xyz — "1,2,3xyz" was silently accepted as
             * {1,2,3}. */
            if (nv == 3 && *q != '\0') {
                LOG_ERR("bad --glass-at (expect X,Y,Z glTF metres)\n");
                return 1;
            }
            if (nv < 3) {
                /* the space-separated argv form: --glass-at X Y Z */
                while (nv < 3 && i + 1 < argc) {
                    char *end = NULL;
                    double d = strtod(argv[++i], &end);
                    if (end == argv[i] || *end != '\0' || !isfinite(d)) {
                        LOG_ERR("bad --glass-at (expect X,Y,Z glTF metres)\n");
                        return 1;
                    }
                    v[nv++] = (float)d;
                }
            }
            if (nv < 3) {
                LOG_ERR("bad --glass-at (expect X,Y,Z glTF metres)\n");
                return 1;
            }
            for (int k = 0; k < 3; k++) glassAt[k] = v[k];
            glassAtSet = 1;
        }
        else if (!strcmp(a, "--fire-seed") && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            unsigned long n = strtoul(v, &end, 0);
            /* V46-F12 (V46-R1a A-9): strtoul wraps "-1" to ULONG_MAX
             * silently (legal C negation) — reject the leading '-' like
             * every other flag. */
            if (*v == '-' || end == v || *end != '\0') {
                LOG_ERR("bad --fire-seed (not a number: '%s')\n", v);
                return 1;
            }
            fireSeed = (unsigned)n;
        }
        else if (!strcmp(a, "--snow-seed") && i + 1 < argc) {
            /* V41 audit (E-8): the NULL-endptr strtoul accepted trailing
             * garbage exactly like atoi — validate the end pointer (the
             * base-0 "0x..." hex seed parsing is unchanged)              */
            const char *v = argv[++i];
            char *end = NULL;
            unsigned long n = strtoul(v, &end, 0);
            /* V46-F12 (V46-R1a A-9): strtoul wraps "-1" to ULONG_MAX
             * silently (legal C negation) — reject the leading '-' like
             * every other flag. */
            if (*v == '-' || end == v || *end != '\0') {
                LOG_ERR("bad --snow-seed (not a number: '%s')\n", v);
                return 1;
            }
            snowSeed = (unsigned)n;
        }
        else if (!strcmp(a, "--window")) wantWindow = 1;
        else if (!strcmp(a, "--window-size") && i + 1 < argc) {
            int nc = 0;    /* V46-F12 (V41 E-8 completion / V46-R1a A-3):
                            * the WHOLE argument must be exactly WxH */
            if (sscanf(argv[++i], "%dx%d%n", &winW, &winH, &nc) != 2 || argv[i][nc] != '\0' ||
                winW < 16 || winH < 16 || winW > 8192 || winH > 8192) {
                LOG_ERR("bad --window-size\n"); return 1;
            }
            winSizeExplicit = 1;
        }
        else if (!strcmp(a, "--duration") && i + 1 < argc) {
            /* V41 audits (E-8/E-13): strict parse — a negative duration
             * silently disabled the auto-quit (every consumer guards on
             * `> 0`), and a non-finite one made run_benchmark's frame
             * count cast UB. Reject both loudly.                          */
            if (!cli_dbl(argv[++i], &duration) || duration < 0) {
                LOG_ERR("bad --duration (not a finite number >= 0: '%s')\n", argv[i]);
                return 1;
            }
        }
        else if (!strcmp(a, "--save-final") && i + 1 < argc) {
            snprintf(saveFinal, sizeof(saveFinal), "%s", argv[++i]);
        }
        else if (!strcmp(a, "--fps") && i + 1 < argc) {
            if (!cli_dbl(argv[++i], &maxFps)) {         /* V41 (E-8) */
                LOG_ERR("bad --fps (not a finite number: '%s')\n", argv[i]);
                return 1;
            }
        }
        else if (!strcmp(a, "--benchmark")) {
            benchmark = 1;
            /* V41 audits (E-8/E-12): strict parse — the old atoi accepted
             * trailing garbage ("1e9" -> 1 frame) and overflowed past
             * INT_MAX with UB; cli_int rejects both                       */
            if (i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])) {
                if (!cli_int(argv[++i], &benchFrames)) {
                    LOG_ERR("bad --benchmark frame count (not a number: '%s')\n", argv[i]);
                    return 1;
                }
            }
        }
        else if (!strcmp(a, "--tim-file") && i + 1 < argc) timFile = argv[++i];
        else if (!strcmp(a, "--tim") && i + 1 < argc) {
            /* --tim N or --tim N,PAL — V41 (E-8): strict; N and PAL must
             * be clean integers with nothing else following.
             * DEAD FLAG (V45 E-5): N (timView) is parsed + validated but
             * NEVER APPLIED — the standalone viewer below blits only the
             * PAL palette (timPalette, default 0), so `--tim 3` renders
             * palette 0 while the help text says "view page N".         */
            const char *v = argv[++i];
            long n;
            char *end = cli_long_end(v, &n);
            if (!end || n < INT_MIN || n > INT_MAX ||
                (*end != '\0' && *end != ',')) {
                LOG_ERR("bad --tim (not a number: '%s')\n", v);
                return 1;
            }
            if (*end == ',') {
                long pal;
                char *end2 = cli_long_end(end + 1, &pal);
                if (!end2 || *end2 != '\0' || pal < INT_MIN || pal > INT_MAX) {
                    LOG_ERR("bad --tim palette (not a number: '%s')\n", end + 1);
                    return 1;
                }
                timPalette = (int)pal;
            }
            timView = (int)n;
        }
        else if (!strcmp(a, "--t") && i + 1 < argc) {
            /* v40 audit (E-F1): NaN/Inf --t poisoned the session clock
             * (UBSAN signed-overflow cascade in the Q12 math; --t nan
             * hangs the realtime window — V-c repro). Reject like
             * --window-size does. cli_dbl (V41 E-8) additionally rejects
             * trailing garbage now. */
            if (!cli_dbl(argv[++i], &tStart)) {
                LOG_ERR("bad --t (not a finite number)\n"); return 1;
            }
            /* V41 audit (E-12): a negative --t silently rendered the t=0
             * pose (the fast-forward loops never run below 0) — reject. */
            if (tStart < 0) {
                LOG_ERR("bad --t (must be >= 0 seconds: '%s')\n", argv[i]);
                return 1;
            }
            if (tStart > CLI_T_MAX_S) {
                LOG_ERR("--t %.6g s exceeds the %.0f s scene-time "
                        "bound — capping\n", tStart, CLI_T_MAX_S);
                tStart = CLI_T_MAX_S;
            }
        }
        else if (!strcmp(a, "--cam") && i + 1 < argc &&
                 (i + 6 < argc || strpbrk(argv[i + 1], " ,\t"))) {
            /* W70-a5 (the W69 "CLI trap"): --cam takes its 6-7 values in
             * TWO forms — (a) 6-7 SEPARATE argv words (--cam px py pz
             * tx ty tz [fov]; every in-repo consumer: animtests/RUN_ANIMS.*,
             * tools/tests/special_case_gifs.py, the wallpaper twin's
             * bench/anim_suite.py) — parsed exactly as before — or (b) ONE
             * argv word carrying the same 6-7 values separated by spaces
             * and/or commas (--cam 53.0,4.3,53.2,50.0,0.7,50.6,53.1301 —
             * the tools/camera_roads.py print form). WHY: the old guard
             * was `i + 6 < argc` alone, so a pasted single-word spec
             * (--cam "px py pz tx ty tz fov") fell into the per-word atof
             * chain — atof stops at the first space, eye.y ate the NEXT
             * argv word ("--userlight" -> 0.0), the following args were
             * silently swallowed as camera numbers, and the quoted word
             * collapsed to atof(its leading number) — every pasted spec
             * was the SAME broken camera (W69: the two renders that first
             * "validated" the game cam were identical), or a trailing
             * arg died as a bogus "unknown arg" (repro: --cam "53.000
             * 4.300 53.200 50.019 0.700 50.574 53.1301" --userlight
             * 49.2,1.3,50.0 --userlightrot -15,125 --shot t=0.8,file=f.png
             * -> "unknown arg: t=..." with the light args gone). Form (b)
             * counts its values FIRST (exactly 6 or 7, else a clean error)
             * and flows into the same finite + domain gates below. */
            if (strpbrk(argv[i + 1], " ,\t")) {
                /* form (b): ONE word, 6-7 values, spaces and/or commas —
                 * the --userlight x,y,z parsing precedent, strict: any
                 * junk (not a number where one is expected, or trailing
                 * garbage on a value) is a clean error, never a silent
                 * partial acceptance (sscanf %f would silently ignore
                 * trailing junk after 6 values — strtod gives the end). */
                float cv[7];
                int n = 0, junk = 0;
                const char *s = argv[i + 1];
                while (*s) {
                    char *end;
                    while (*s == ' ' || *s == ',' || *s == '\t') s++;
                    if (!*s) break;
                    if (n == 7) { n = 8; break; }   /* an 8th value */
                    double d = strtod(s, &end);
                    if (end == s || (*end && *end != ' ' && *end != ',' && *end != '\t'))
                        { junk = 1; break; }
                    cv[n++] = (float)d;
                    s = end;
                }
                if (junk) {
                    LOG_ERR("bad --cam (the single-word form needs 6 "
                            "or 7 numbers separated by spaces and/or commas: '%s')\n",
                            argv[i + 1]);
                    return 1;
                }
                if (n < 6 || n > 7) {
                    LOG_ERR("bad --cam (the single-word form needs "
                            "exactly 6 or 7 values px,py,pz,tx,ty,tz[,fov] — "
                            "got %d: '%s')\n", n, argv[i + 1]);
                    return 1;
                }
                ovr.useFixed = 1;
                ovr.eye.x = cv[0]; ovr.eye.y = cv[1]; ovr.eye.z = cv[2];
                ovr.target.x = cv[3]; ovr.target.y = cv[4]; ovr.target.z = cv[5];
                if (n == 7) ovr.fovDeg = cv[6];
                /* form (a) never consumes a '-'-leading word as the fov
                 * (the isdigit/'.' gate below) — such words die as
                 * "unknown arg"s there; keep form (b) as strict. */
                if (ovr.fovDeg < 0) {
                    LOG_ERR("bad --cam (fov must be >= 0 degrees: '%s')\n",
                            argv[i + 1]);
                    return 1;
                }
                ++i;   /* consume the camera word (the loop's i++ then
                        * moves PAST it, like form (a)'s six ++i) */
            } else {
                /* form (a): 6-7 SEPARATE argv words — parsed exactly as
                 * before (backward compat: the guard above still requires
                 * i + 6 < argc on this path) */
                ovr.useFixed = 1;
                ovr.eye.x = (float)atof(argv[++i]); ovr.eye.y = (float)atof(argv[++i]);
                ovr.eye.z = (float)atof(argv[++i]);
                ovr.target.x = (float)atof(argv[++i]); ovr.target.y = (float)atof(argv[++i]);
                ovr.target.z = (float)atof(argv[++i]);
                if (i + 1 < argc && (isdigit((unsigned char)argv[i + 1][0]) || argv[i + 1][0] == '.')) {
                    double fovA;   /* V46-F12 (V45 A2-2 / V46-R1a A-1): the
                                     * WHOLE token is one number — atof gave
                                     * ".png" -> 0.0, silently consumed junk
                                     * (the V41 E-8 rule). */
                    if (!cli_dbl(argv[i + 1], &fovA)) {
                        LOG_ERR("bad --cam fov (not a finite number: '%s')\n", argv[i + 1]);
                        return 1;
                    }
                    ovr.fovDeg = (float)fovA;
                    ++i;
                }
            }
            /* v40 audit (E-F1): NaN/Inf coordinates cast to int are UB
             * (NaN->INT_MIN feeding the Q12 pipeline — 8 UBSAN reports,
             * the flat 730-byte frame presented as a valid render).
             * Reject non-finite camera args with a clean error. */
            if (!isfinite(ovr.eye.x) || !isfinite(ovr.eye.y) ||
                !isfinite(ovr.eye.z) || !isfinite(ovr.target.x) ||
                !isfinite(ovr.target.y) || !isfinite(ovr.target.z) ||
                !isfinite(ovr.fovDeg)) {
                LOG_ERR("bad --cam (all values must be finite)\n");
                return 1;
            }
            /* w62-B F3: FINITE but out-of-domain values (e.g. 1e30) still
             * overflow the engine's Q12 int32 conversions downstream
             * ((int)floorf(v*4096) past INT_MAX = UB, 3 sites). The engine's
             * world domain is room-scale (largest joined diag ~130 m);
             * |v| <= 1e5 m is far beyond any legitimate camera and keeps
             * v*4096 inside int32 with headroom. */
            if (fabsf(ovr.eye.x) > 1e5f || fabsf(ovr.eye.y) > 1e5f ||
                fabsf(ovr.eye.z) > 1e5f || fabsf(ovr.target.x) > 1e5f ||
                fabsf(ovr.target.y) > 1e5f || fabsf(ovr.target.z) > 1e5f) {
                LOG_ERR("bad --cam (out of engine domain |v| <= 1e5)\n");
                return 1;
            }
            /* V46-F12 (V45 A2-2 / V46-R1a A-1): the fov DOMAIN gate (both
             * forms) — the engine's own camera loaders bound it (sh1_scene.c
             * gates the SH1X.cameras fov: non-finite / <= 1e-3 / > 175 ->
             * the block default; sh1_camdat.c clamps 5..140). An explicit
             * fov 0 (or a '.'-leading junk token via form (a) above) made
             * mat4_perspective's 1/tan(fov/2) +inf and gte_build_view's
             * (int)floorf(geomScreenH + 0.5f) a non-finite->int UB (the
             * v40 E-F1 class its own comment documents). */
            if (ovr.fovDeg < 1e-3f || ovr.fovDeg > 175.0f) {
                LOG_ERR("bad --cam (fov must be in (0, 175] degrees: %g)\n", ovr.fovDeg);
                return 1;
            }
        }
        else if (!strcmp(a, "--shot") && i + 1 < argc) {
            /* --shot t=12.5,file=name.png */
            double tt = 0; char fn[512] = {0};
            const char *s = argv[++i];
            const char *c1 = strstr(s, "t=");
            const char *c2 = strstr(s, "file=");
            /* w63 (f2, ex-W62-B): an argument with NO recognized field (a
             * bare `--shot /nonexistent-dir/foo.png`, or `--shot ""`) was
             * SILENTLY IGNORED — the shot booted at t=0 under the default
             * name and exited 0 printing "wrote shots/shot_00000.00.png"
             * while the requested path was never written (probed). The
             * documented syntax is key=value only (--help: "--shot
             * t=S,file=F.png"; every package_release.sh self-test uses
             * t=,file=) — reject like the V41 E-8/E-12 argument fixes. */
            if (!c1 && !c2) {
                LOG_ERR("bad --shot '%s' (use t=SEC and/or file=NAME.png)\n", s);
                return 1;
            }
            if (c1 && !cli_time_kv(c1 + 2, &tt)) {   /* V41 (E-8/E-12) */
                LOG_ERR("bad --shot t= (not a finite number)\n");
                return 1;
            }
            /* V41 audit (E-12): a negative t silently rendered the t=0
             * pose (the fast-forward loop never runs below 0) — reject;
             * a huge finite t (1e9 -> 3e10 ticks, hours of CPU) — cap. */
            if (tt < 0) {
                LOG_ERR("bad --shot t= (must be >= 0 seconds)\n");
                return 1;
            }
            if (tt > CLI_T_MAX_S) {
                LOG_ERR("--shot t=%.6g s exceeds the %.0f s scene-time "
                        "bound — capping\n", tt, CLI_T_MAX_S);
                tt = CLI_T_MAX_S;
            }
            if (c2) snprintf(fn, sizeof(fn), "%s", c2 + 5);
            if (!fn[0]) snprintf(fn, sizeof(fn), "shot_%08.2f.png", tt);
            if (nShots < MAX_SHOTS) { shots[nShots].t = tt; strcpy(shots[nShots].file, fn); nShots++; }
            else {   /* V41 audit (E-9): used to be silently dropped */
                LOG_ERR("too many --shot arguments (max %d)\n", MAX_SHOTS);
                return 1;
            }
        }
        else if (!strcmp(a, "--fp-dump") && i + 1 < argc) fpDumpPath = argv[++i];
        else if (!strcmp(a, "--map-data-debug")) {
            /* W80 (MapDataRun): the SH1X.mapData debug overlay — the
             * collision trigger rects / speed zones / map points +
             * event trigger shapes / the exec'd chara spawn instances
             * at the decomp world positions (src/sh1_mapdata.c — the
             * findings live in the module header's own exclusion list
             * + the worklog's W80 record; the old fleet-w80 findings
             * file never landed). */
            g_mapdataDebug = 1;
        }
        else if (!strcmp(a, "--fixcam") && i + 1 < argc) {
            /* v50 (W70): boot the game's OWN fixed camera N (the decomp
             * g_MapOverlayHdr.cameraPaths tables — SH1X.cameras.
             * fixedAngles; docs/CAMERA_SYSTEM.md). Resolved after the GLB
             * loads (the block must be parsed); overrides --cam when both
             * are given. */
            char *end = NULL;
            long v = strtol(argv[++i], &end, 10);
            if (end == argv[i] || *end || v < 0 || v > 999) {
                LOG_ERR("bad --fixcam (an integer 0..999, or leave "
                        "it off)\n");
                return 1;
            }
            fixCamIdx = (int)v;
        }
        else if (!strcmp(a, "--vcam")) {
            /* W82 (camsys): the per-tick camera runtime (sh1_vcam.c) —
             * docs/CAMERA_SYSTEM.md "The per-tick runtime (--vcam)".   */
            vcamOn = 1;
        }
        else if (!strcmp(a, "--vcam-harry") && i + 3 < argc) {
            /* Harry's FEET position in GLB metres (the camera_roads.py
             * --harry convention); without it Harry walks the camdat
             * track's path. */
            double hx, hy, hz;
            if (!cli_dbl(argv[++i], &hx) || !cli_dbl(argv[++i], &hy) ||
                !cli_dbl(argv[++i], &hz) ||
                fabs(hx) > 1e5 || fabs(hy) > 1e5 || fabs(hz) > 1e5) {
                LOG_ERR("bad --vcam-harry (three finite GLB metres, |v| <= 1e5)\n");
                return 1;
            }
            vcamHarry.x = (float)hx; vcamHarry.y = (float)hy; vcamHarry.z = (float)hz;
            vcamHarrySet = 1;
        }
        else if (!strcmp(a, "--vcam-face") && i + 2 < argc) {
            /* a GLB (x,z) point Harry looks at (camera_roads.py --face);
             * default: the static Harry faces -Z (glTF)                  */
            double fx, fz;
            if (!cli_dbl(argv[++i], &fx) || !cli_dbl(argv[++i], &fz) ||
                fabs(fx) > 1e5 || fabs(fz) > 1e5) {
                LOG_ERR("bad --vcam-face (two finite GLB metres)\n");
                return 1;
            }
            vcamFace.x = (float)fx; vcamFace.z = (float)fz;
            vcamFaceSet = 1;
        }
        else if (!strcmp(a, "--far-watch")) {
            /* W84: the look button (Pad_ButtonHeldBind(view)) — N is the
             * held state 0..1 (>= 0.5 = held); the engine's own
             * VC_PRS_F_VIEW_F plumbing + vcRetFarWatchRate do the rest. The
             * optional second token is the game time the button goes down
             * (--far-watch 1 2.0 == --far-watch 1 --far-watch-t 2).    */
            double v;
            if (i + 1 >= argc || !cli_dbl(argv[i + 1], &v) || v < 0.0 || v > 1.0) {
                LOG_ERR("bad --far-watch (the held state 0..1, e.g. --far-watch 1)\n");
                return 1;
            }
            i++;
            farWatchOn = 1;
            farWatchHeld = v >= 0.5;
            if (i + 1 < argc && cli_dbl(argv[i + 1], &v) && v >= 0.0 && v < 3600.0) { i++; farWatchAt = v; }
        }
        else if (!strcmp(a, "--far-watch-t") && i + 1 < argc) {
            /* W84: the game time (s) the look button goes down (default 0) */
            double v;
            if (!cli_dbl(argv[++i], &v) || v < 0.0 || v >= 3600.0) {
                LOG_ERR("bad --far-watch-t (seconds 0..<3600)\n");
                return 1;
            }
            farWatchAt = v;
        }
        else if (!strcmp(a, "--far-chara") && i + 3 < argc) {
            /* W103-A: force ONE far chara (GLB metres, y-up) into the vcam's
             * nearest-enemy scan — the vcMakeFarWatchTgtPos enemy branch
             * fires on it (use_dist shrinks toward it, the watch y anchors
             * to its CHARA_FILE_INFOS offset); the scan's window law is the
             * engine's (15 m)                                     */
            double x, y, z;
            if (!cli_dbl(argv[++i], &x) || !cli_dbl(argv[++i], &y) || !cli_dbl(argv[++i], &z) ||
                fabs(x) > 1e5 || fabs(y) > 1e5 || fabs(z) > 1e5) {
                LOG_ERR("bad --far-chara (three finite GLB metres, e.g. --far-chara 4 1.5 0)\n");
                return 1;
            }
            farCharaX = x; farCharaY = y; farCharaZ = z;
            farCharaSet = 1;
        }
        else if (!strncmp(a, "--far-chara,", 12)) {
            /* the comma form: --far-chara X,Y,Z in ONE argv token        */
            double x, y, z;
            char tail[2];
            if (sscanf(a + 12, "%lf,%lf,%lf%1s", &x, &y, &z, tail) != 3 ||
                fabs(x) > 1e5 || fabs(y) > 1e5 || fabs(z) > 1e5) {
                LOG_ERR("bad --far-chara (three finite GLB metres, e.g. --far-chara 4,1.5,0)\n");
                return 1;
            }
            farCharaX = x; farCharaY = y; farCharaZ = z;
            farCharaSet = 1;
        }
        else if (!strcmp(a, "--vcam-walk") && i + 1 < argc) {
            /* W130: the SCRIPTED WALK — Harry walks straight on from the
             * boot pose at V m/s along the boot facing (the --vcam-face
             * bearing or the -Z default) WITHOUT arming the through-door
             * rail: the engine's own per-tick position integration (the
             * same law --door-rail-walk runs), the driver of the per-tick
             * gate's scripted walk (tools/tests/camera_pertick_gate.py). */
            double v;
            if (!cli_dbl(argv[++i], &v) || v < 0.0 || v > 20.0) {
                LOG_ERR("bad --vcam-walk (m/s 0..20)\n");
                return 1;
            }
            vcamWalkMps = (int)(v * 1000.0 + 0.5);
        }
        else if (!strcmp(a, "--vcam-trace") && i + 1 < argc) {
            /* W130: the per-tick trajectory dump — one line per vcExecCamera
             * tick (eye/watch/target in the engine's raw q19.12, the decomp
             * frame); the per-tick gate asserts this trace against its own
             * decomp-integrated reference.                              */
            snprintf(vcamTracePath, sizeof(vcamTracePath), "%s", argv[++i]);
        }
        else if (!strcmp(a, "--door-rail")) {
            /* W84: arm the THROUGH-DOOR rail at the boot — the room event's
             * setCameraRail (game_sys_states.c:646-653 -> SysFlag_SetCameraRail
             * -> vcSetCameraUseWarp -> vcSetFirstCamWork, vc_util.c:51). The
             * optional value N picks the Nth setCameraRail map event of the
             * GLB's SH1X.mapData (default 0): Harry boots at its DESTINATION
             * map point (mapPoints[eventParam] — Game_PlayerMapPositionSet,
             * player_pos_update.c:11-40: the point's x/z, its triggerParam0
             * heading, +0.4 m on when triggerParam1 >= 2, the feet on the
             * floor). Without mapData the --vcam-harry / track pose is the
             * (documented) test pose and the rail still arms.             */
            doorRailOn = 1;
            if (i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])) {
                if (!cli_int(argv[++i], &doorRailIdx) || doorRailIdx < 0 || doorRailIdx > 255) {
                    LOG_ERR("bad --door-rail index (0..255)\n");
                    return 1;
                }
            }
        }
        else if (!strcmp(a, "--door-rail-walk") && i + 1 < argc) {
            /* W84: walk Harry straight on from the door pose at V m/s (the
             * player's moveSpeed tops at 4.0 — 3.5 slow / 5.0 fast speed
             * zones, Player_LowerBodyUpdate GET_MOVE_SPEED, player_control.c
             * :4603) so the rail's distance / yaw fall-offs and its 2.3 m
             * END run live                                                    */
            double v;
            if (!cli_dbl(argv[++i], &v) || v < 0.0 || v > 20.0) {
                LOG_ERR("bad --door-rail-walk (m/s 0..20)\n");
                return 1;
            }
            doorRailWalkMps = (int)(v * 1000.0 + 0.5);
        }
        else if (!strcmp(a, "--cam-dump") && i + 1 < argc) {
            /* --cam-dump FILE[,STEPS] — audit dump: evalTrack(t) for the
             * active track over one cycleDuration at STEPS+1 samples.
             * CSV: idx,t,px,py,pz,look?,lx,ly,lz,yaw,pitch,fov          */
            const char *s = argv[++i];
            const char *comma = strchr(s, ',');
            static char cdBuf[512];
            if (comma) {
                size_t bl = (size_t)(comma - s);
                if (bl >= sizeof(cdBuf)) bl = sizeof(cdBuf) - 1;
                memcpy(cdBuf, s, bl); cdBuf[bl] = 0;
                {
                    /* V46-F12 (V41 E-8 completion / V46-R1a A-10): the
                     * steps tail must be exactly ONE integer — atoi
                     * accepted "200abc" (200) and mapped "abc" to the 1
                     * clamp silently. */
                    char *end = NULL;
                    long st = strtol(comma + 1, &end, 10);
                    if (end == comma + 1 || *end != '\0') {
                        LOG_ERR("bad --cam-dump steps '%s'\n", comma + 1);
                        return 1;
                    }
                    camDumpSteps = (st < 1) ? 1 : (st > 100000) ? 100000 : (int)st;
                }
            } else {
                snprintf(cdBuf, sizeof(cdBuf), "%s", s);
            }
            camDumpPath = cdBuf;
        }
        else if (!strcmp(a, "--cutscene") && i + 1 < argc) {
            /* W80: the DMS cutscene file (the rip's ANIM folder .DMS) — the
             * camera + actor blocking track, played by the verbatim dms.c
             * port (src/sh1_dms.c). */
            cutPath = argv[++i];
        }
        else if (!strcmp(a, "--cutscene-mode") && i + 1 < argc) {
            /* W95-P4b: boot the CUTSCENE MODE — the runtime-toggle surface's
             * boot form. The NAME is resolved from the --cutscene search
             * paths (the raw path, then input/anim, input, the GLB dir —
             * the ANM sibling's candidate set) and arms through the SAME
             * boot block as --cutscene (the byte-identity is the
             * tools/tests/cutscene_mode_test.py gate). A missing name is
             * the GRACEFUL no-op: a warning, the room renders without a
             * cutscene, exit 0 (the Z key's own not-found contract). */
            cutModeName = argv[++i];
        }
        else if (!strcmp(a, "--cutscene-rate") && i + 1 < argc) {
            /* the event-step rate knob: the engine's g_Cutscene_Timer +=
             * g_DeltaTime * Q12(rate) with the real drivers' per-step rates
             * 10x/8x/5x/4x/1x (map0_s00_2.c:142-177, map6_s04_2.c:2492+).
             * R = playback frames per SECOND of wall time (the decomp's own
             * Event_CutsceneTimerAdvance doc: "Rate of timer advancement in
             * DMS frames per second"); default 1.0 = the formula's neutral
             * rate literal. W81-a3: cli_dbl (the file's own strict parse —
             * raw atof accepted trailing junk, e.g. --cutscene-rate 12abc
             * silently read as 12). */
            if (!cli_dbl(argv[++i], &cutRate) || cutRate <= 0.0 || cutRate > 1000.0) {
                LOG_ERR("bad --cutscene-rate %s (must be > 0 and "
                        "finite, <= 1000)\n", argv[i]);
                return 1;
            }
        }
        else if (!strcmp(a, "--cutscene-dump") && i + 1 < argc) {
            /* the design doc §6 --dump audit (the --cam-dump practice):
             * one CSV row per (playback frame x actor) — the camera
             * pos/look/projDist/fov + every chara entry's TRS. */
            cutDumpPath = argv[++i];
        }
        else if (!strcmp(a, "--cutscene-dynamics")) {
            /* W90b: the camera rides the engine's scripted-camera velocity
             * system — the Event_CameraPosSet/Event_CameraLookAtSet form
             * (events_util.c:570-713): the DMS targets feed
             * vcUserCamTarget/vcUserWatchTarget -> vcExecCamera with the
             * cam_mv_prm_user {accel_xz 10, accel_y 3, max_spd_xz 6,
             * max_spd_y 2} + deflt_watch_mv_prm {1.2, 2.2, 0.22, 0.7}
             * move params, WARP ON THE FIRST TICK ONLY (no spring-up from
             * a stale position). The default --cutscene stays the drivers'
             * own hard-glued warp-every-tick form (map0_s00_2.c:231-232). */
            cutDynamics = 1;
        }
        else if (!strcmp(a, "--cutscene-light-dump") && i + 1 < argc) {
            /* W90b: the cutscene LIGHT audit — one CSV row per playback
             * frame of the DMS LIGH/L_IN entries (which lights exist, where
             * they stand, the verbatim -ratan2/ratan2 aim — map7_s01_2.c:
             * 450-454); needs --cutscene (the file is the subject), exits
             * after writing (the --cutscene-dump practice). */
            cutLightDumpPath = argv[++i];
        }
        else if (!strcmp(a, "--chara") && i + 1 < argc) {
            /* W94-F2: a chara GLB (the F1b glbs_chara set: HERO/AR/SRL/COC)
             * rendered as a SKINNED, ANM-animated actor. Repeatable (up to
             * 4, ANM_MAX_CHARAS). The ANM defaults to the chara's own file
             * (extras.chara.charaFileInfo.animFile, resolved against
             * input/ then the GLB's own dir) - HB_BASE.ANM for Harry,
             * COC.ANM for the Creeper. */
            if (anmCharaCount >= 6) {
                LOG_ERR("--chara: max 6 charas\n");
                return 1;
            }
            snprintf(anmCharaGlbs[anmCharaCount], 512, "%s", argv[++i]);
            /* B4-F9: only write the auto sentinel when no explicit
             * --chara-count was parsed — `--chara-count 4 --chara X`
             * used to clobber the 4 back to the -1 auto form (the
             * reversed CLI order worked; the parse is now order-free) */
            if (!anmCharaCountSet)
                anmCharaCounts[anmCharaCount] = -1;   /* auto: the spawn census */
            anmCharaCount++;
        }
        else if (!strcmp(a, "--chara-anm") && i + 1 < argc) {
            /* the explicit ANM override (all charas; "" = render the bind
             * pose through the GLB's own skeleton) */
            snprintf(anmCharaAnms[0], 512, "%s", argv[++i]);
            anmCharaAnmSet = 1;
            for (int k = 1; k < 6; k++) anmCharaAnms[k][0] = 0;
        }
        else if (!strcmp(a, "--chara-count") && i + 1 < argc) {
            if (!cli_int(argv[++i], &anmCharaCounts[0]) ||
                anmCharaCounts[0] < 1 || anmCharaCounts[0] > 16) {
                LOG_ERR("bad --chara-count %s (1..16)\n", argv[i]);
                return 1;
            }
            anmCharaCountSet = 1;
        }
        else if (!strcmp(a, "--anm-status") && i + 1 < argc) {
            /* the player's LOWER-body packed status (the HARRY_BASE_ANIM_
             * INFOS table index; 4 = WalkForward-blend, 5 = the loop).
             * W135-A3: the gate 0..55 -> 0..155 — the table's full extent
             * (slots 56..75 = the weapon rows, 76+ = the armed map rows);
             * the engine's own `&animInfos[animStatus]` is UNBOUNDED
             * (anim.c:181-203) — the port's bound is the table, the
             * unarmed rows refuse loudly at playback (anm_playback_
             * exec's no-row skip) exactly like the engine's uncopied
             * gap */
            if (!cli_int(argv[++i], &anmStatus) || anmStatus < 0 ||
                anmStatus > 155) {
                LOG_ERR("bad --anm-status %s (0..155)\n", argv[i]);
                return 1;
            }
        }
        else if (!strcmp(a, "--anm-status-upper") && i + 1 < argc) {
            /* the UPPER-body packed status (the two-pass mask: pass 1
             * drives bones 11..17, pass 2 bones 0..10, player_control.c:
             * 1250-1260); defaults to --anm-status */
            if (!cli_int(argv[++i], &anmStatusUpper) || anmStatusUpper < 0 ||
                anmStatusUpper > 155) {
                LOG_ERR("bad --anm-status-upper %s (0..155)\n", argv[i]);
                return 1;
            }
        }
        else if (!strcmp(a, "--anm-weapon") && i + 1 < argc) {
            /* W135-A3: the GameFs_WeaponInfoUpdate twin (player_control.c:
             * 8306-8468) — arms the weapon's 20 HARRY_WEAPON_ANIM_INFOS
             * rows at slots 56..75 (:8409-8412) + reads its HB_WEP file
             * into the FS_BUFFER_12 mirror (kf 568, :8427-8464). Applied
             * AFTER the chara adds (the player instance must exist); the
             * paired --anm-status 57..75 fires the weapon statuses (the
             * gameplay equip/attack class — NO cutscene driver row fires
             * them, the A3 census). */
            if (strlen(argv[i + 1]) >= (int)sizeof(anmWeaponRows[0])) {
                LOG_ERR("bad --anm-weapon %s (too long)\n", argv[i + 1]);
                return 1;
            }
            if (anmWeaponCount >= (int)(sizeof(anmWeaponRows) /
                                       sizeof(anmWeaponRows[0]))) {
                LOG_ERR("too many --anm-weapon rows (max %d)\n",
                        (int)(sizeof(anmWeaponRows) /
                              sizeof(anmWeaponRows[0])));
                return 1;
            }
            snprintf(anmWeaponRows[anmWeaponCount++],
                     sizeof(anmWeaponRows[0]), "%s", argv[++i]);
        }
        else if (!strcmp(a, "--anm-kf") && i + 1 < argc) {
            /* the synthetic NPC keyframe range START:END:RATE (PlayLoop,
             * the documented CREEPER_ANIM_INFOS substitution); the default
             * is the Creeper spawn seed kf 94 (Chara_AnimSet, creeper.c:69)
             * to the file's last keyframe at 30 kf/s */
            int s = -1, e = -1, r = 30;
            int got = sscanf(argv[++i], "%d:%d:%d", &s, &e, &r);
            if (got < 2 || s < 0 || e < s || r < 1 || r > 1000) {
                LOG_ERR("bad --anm-kf %s (need START:END[:RATE])\n",
                        argv[i]);
                return 1;
            }
            anmKfStart = s; anmKfEnd = e; anmKfRate = r; anmKfSet = 1;
        }
        else if (!strcmp(a, "--chara-pos") && i + 1 < argc) {
            /* the standalone actor TRS override (engine frame: x,y,z
             * meters, y-DOWN like the decomp world) */
            float x = 0, y = 0, z = 0;
            if (sscanf(argv[++i], "%f,%f,%f", &x, &y, &z) != 3) {
                LOG_ERR("bad --chara-pos %s (need X,Y,Z)\n", argv[i]);
                return 1;
            }
            anmPosX = x; anmPosY = y; anmPosZ = z; anmPosSet = 1;
        }
        else if (!strcmp(a, "--chara-rot") && i + 1 < argc) {
            /* the actor rotation override (deg, x,y,z) */
            float rx = 0, ry = 0, rz = 0;
            if (sscanf(argv[++i], "%f,%f,%f", &rx, &ry, &rz) != 3) {
                LOG_ERR("bad --chara-rot %s (need RX,RY,RZ)\n", argv[i]);
                return 1;
            }
            anmRotX = rx; anmRotY = ry; anmRotZ = rz;
        }
        else if (!strcmp(a, "--anm-dump") && i + 1 < argc) {
            /* the bone-matrix audit CSV: one row per (tick x chara x bone),
             * the LOCAL Anim_BonesUpdate products (t Q8, m Q12) - the
             * numeric-vs-independent-decoder proof's engine side */
            anmDumpPath = argv[++i];
        }
        else if (!strcmp(a, "--anm-swap") && i + 1 < argc) {
            /* W134-A3: the finale's runtime animFileIdx swap — the
             * func_800E94C0 debug twin (map7_s03_3.c:8106-8117):
             * CHARA:STEM rewrites that chara row's resolved anim set to
             * the named alias set (SBL_LAST for EndingCybil, BAR_LAST for
             * BloodyIncubator, KAU_LAST for EndingKaufmann, MAR_LAST for
             * Incubator). Applied at the chara boot (after the adds, the
             * first tick) — the same public API the sh1_dms.c driver
             * wires at the finale's Chara_Load steps. */
            const char *arg = argv[++i];
            const char *colon = strchr(arg, ':');
            if (!colon || colon == arg || !colon[1] ||
                strlen(arg) >= sizeof(anmSwapRows[0])) {
                LOG_ERR("bad --anm-swap %s (need CHARA:STEM, e.g. "
                        "EndingCybil:SBL_LAST)\n", arg);
                return 1;
            }
            if (anmSwapCount >= 4) {
                LOG_ERR("too many --anm-swap rows (max 4 — the "
                        "engine's own func_800E94C0 rewrite count)\n");
                return 1;
            }
            snprintf(anmSwapRows[anmSwapCount++],
                     sizeof(anmSwapRows[0]), "%s", arg);
        }
        else if (!strcmp(a, "--anm-restore")) {
            /* W134-A3: the func_800E94F4 twin (map7_s03_3.c:8122-8140) —
             * every swapped row returns to its static animFileIdx file;
             * applied after the --anm-swap rows (a boot can prove the
             * swap redirect AND the return in one run) */
            anmRestore = 1;
        }
        else if (!strcmp(a, "--anm-setstate") && i + 1 < argc) {
            /* W134-A3: the SetState debug twin — the NPC branch of
             * Event_CharaAnimCmdExecute (events_util.c:97-113):
             * CHARA:STATUS drives sh1_anm_npc_set_status (the
             * name-keyed write: the primary row OR an alias row —
             * EndingCybil/EndingDahlia/EndingKaufmann/Incubator). The
             * write seeds anim.time = Q12(row kfStart) wherever the
             * row resolves a start kf (Model_AnimStatusKeyframeSet,
             * model.h:129-136 — the fc48 law). */
            const char *arg = argv[++i];
            const char *colon = strchr(arg, ':');
            int st = -1;
            if (!colon || colon == arg || !colon[1] ||
                !cli_int(colon + 1, &st) || st < 0 ||
                strlen(arg) >= sizeof(anmSetStateRows[0])) {
                LOG_ERR("bad --anm-setstate %s (need "
                        "CHARA:STATUS, e.g. EndingCybil:5)\n", arg);
                return 1;
            }
            if (anmSetStateCount >= (int)(sizeof(anmSetStateRows) /
                                         sizeof(anmSetStateRows[0]))) {
                LOG_ERR("too many --anm-setstate rows (max %d)\n",
                        (int)(sizeof(anmSetStateRows) /
                              sizeof(anmSetStateRows[0])));
                return 1;
            }
            snprintf(anmSetStateRows[anmSetStateCount++],
                     sizeof(anmSetStateRows[0]), "%s", arg);
        }
        else if (!strcmp(a, "--anm-rebind") && i + 1 < argc) {
            /* W134-A3: the Chara_Load debug twin (spawn.c:13-20's
             * Fs_CharaAnimDataAlloc read through the row's CURRENT
             * animFileIdx cell — the engine's finale
             * Chara_Load(0, Chara_EndingCybil, ...) form,
             * map7_s03_3.c:8052-8067): FROM:TO re-points a live
             * instance's identity row (an Ending* row shares the
             * host's ILM — chara_file_infos.c:34/:35). */
            const char *arg = argv[++i];
            const char *colon = strchr(arg, ':');
            if (!colon || colon == arg || !colon[1] ||
                strlen(arg) >= sizeof(anmRebindRows[0])) {
                LOG_ERR("bad --anm-rebind %s (need FROM:TO, e.g. "
                        "Cybil:EndingCybil)\n", arg);
                return 1;
            }
            if (anmRebindCount >= (int)(sizeof(anmRebindRows) /
                                        sizeof(anmRebindRows[0]))) {
                LOG_ERR("too many --anm-rebind rows (max %d)\n",
                        (int)(sizeof(anmRebindRows) /
                              sizeof(anmRebindRows[0])));
                return 1;
            }
            snprintf(anmRebindRows[anmRebindCount++],
                     sizeof(anmRebindRows[0]), "%s", arg);
        }
        else if (!strcmp(a, "--chara-vert-dump") && i + 1 < argc) {
            /* W97: the post-skin WORLD vertex audit CSV - one row per
             * (tick x chara x vertex), the skin write's own output */
            charaVertDumpPath = argv[++i];
        }
        else if (!strcmp(a, "--track") && i + 1 < argc) {
            if (!cli_int(argv[++i], &trackSel)) {       /* V41 (E-8) */
                LOG_ERR("bad --track (not a number: '%s')\n", argv[i]);
                return 1;
            }
            /* v40 audit (E-F3): -1 is the internal "absent" sentinel,
            * so `--track -1` silently fell back to track 0 (identical
            * render, no warning) while 999999 errors out. Reject
            * negatives like the out-of-range case does. */
            if (trackSel < 0) {
                LOG_ERR("bad --track (must be >= 0)\n"); return 1;
            }
        }
        else if (!strcmp(a, "--dbg-item") && i + 1 < argc) {
            if (!cli_int(argv[++i], &dbgItem)) {        /* V41 (E-8) */
                LOG_ERR("bad --dbg-item (not a number: '%s')\n", argv[i]);
                return 1;
            }
        }
        else if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            LOG_INFO("fog_poc — Silent Hill fog+snow PoC (GLTF-native software renderer)\n\n"
                   "usage: fog_poc [--glb FILE] [--camdat FILE] [options]\n\n"
                   "v13: camdat.json from the camtrack_v2 editor (the World & Weather\n"
                   "panel's per-model env object: pair, weatherTarget, bootWeather,\n"
                   "lensFlare, flashlightOn, psxWobble, dither, particles, engine) is\n"
                   "parsed and drives the boot environment — CLI flags still override.\n"
                   "Legacy camdat.json without env parses exactly as before.\n\n"
                   "Loads the room DIRECTLY from the GLB (embedded PNG textures decoded\n"
                   "in-app — no pre-extracted assets) and plays the camdat camera track\n"
                   "against the engine-exact SH1 fog + snow. The snow flake sprite/CLUTs\n"
                   "from the original BG_ETC.TIM are embedded in the binary.\n\n"
                   "  --glb FILE       input GLB (default: THRF9FD.glb, then input/)\n"
                   "  --input DIR      asset search dir (camdat.json, THRF9FD.glb,\n"
                   "                   the models' files resolve from here too)\n"
                   "  --camdat FILE    camdat.json camera track (default: camdat.json)\n"
                   "  --track N        play/dump track index N (0-based; default: first enabled)\n"
                   "  --res WxH        render resolution (default 320x224 — the\n"
                   "                   ENGINE-NATIVE NTSC progressive video mode:\n"
                   "                   SCREEN_WIDTH=320 / FRAMEBUFFER_HEIGHT_\n"
                   "                   PROGRESSIVE=224, screen/data.h; Screen_Init(\n"
                   "                   SCREEN_WIDTH,false) at game_main.c:81 and\n"
                   "                   SetGeomScreen(gsScreenHeight=224)). The old\n"
                   "                   640x360 16:9 presentation remains available as\n"
                   "                   a NON-ENGINE mode: --res 640x360. NOTE (W78): a\n"
                   "                   --res frame is NOT the authentic 4:3 display —\n"
                   "                   the 320x224 raster has NON-SQUARE pixels on the\n"
                   "                   PS1's 4:3 TV; use --aspect43 to present it right\n"
                   "  --aspect43 [W]   W78: THE AUTHENTIC PS1 4:3 PRESENTATION. The PS1\n"
                   "                   shows its 320x224 NTSC progressive framebuffer\n"
                   "                   (SCREEN_WIDTH=320 / FRAMEBUFFER_HEIGHT_\n"
                   "                   PROGRESSIVE=224, screen/data.h) on a 4:3 TV with a\n"
                   "                   square-pixel GTE projection -> pixel aspect\n"
                   "                   (4/3)/(320/224) = 0.9333 (pixels 7.14%% taller\n"
                   "                   than wide). The 3D render stays 320x224 (the\n"
                   "                   engine-native raster, --res is refused); ONLY\n"
                   "                   the presentation is scaled, nearest-neighbor,\n"
                   "                   onto a 4:3 canvas: default 640x480 (x 640/320 =\n"
                   "                   2.0, y 480/224 = 2.1428), or W x W*3/4 (W a\n"
                   "                   multiple of 4). Applies to --shot/--r2shot/\n"
                   "                   --save-final/the S key AND the realtime window\n"
                   "                   (default client 960x720). W89: COMBINES with\n"
                   "                   --interlace — every interlace PNG presented\n"
                   "                   onto the 4:3 canvas (the fields at the 240p\n"
                   "                   pixel aspect, the 448-row weave at the 480i\n"
                   "                   pixel aspect (4/3)/(320/448) = 1.8667)\n"
                   "  --interlace       W80: THE AUTHENTIC 480i INTERLACED PRESENTATION\n"
                   "                   (OPT-IN — the rooms are progressive 240p,\n"
                   "                   game_main.c:81). SH1's interlaced screens (the\n"
                   "                   Konami logo 640x448, the credits 512x448, the\n"
                   "                   item inspection 320x448) run the 448-row\n"
                   "                   interlaced framebuffer at VRAM y=32; every\n"
                   "                   written frame is one VSync drawing pass onto\n"
                   "                   the HIDDEN field's lines (the game's DR_MODEs\n"
                   "                   never allow drawing to the displayed field,\n"
                   "                   dfe=0 — the 480i GPU skips it; the displayed\n"
                   "                   parity toggles per frame, swanstation\n"
                   "                   gpu.cpp:933-937): scanned out as\n"
                   "                   <base>_even.png / <base>_odd.png (every other\n"
                   "                   VRAM row, named by the drawn field's parity),\n"
                   "                   and each even-field pass completes the\n"
                   "                   448-row interlaced frame, also written as\n"
                   "                   <base>_480i.png. Two shots at consecutive\n"
                   "                   ticks render the ODD/EVEN pair; W89:\n"
                   "                   COMBINES with --aspect43 — the fields\n"
                   "                   present at the 240p pixel aspect (the same\n"
                   "                   mapping as --aspect43 alone), the weave at\n"
                   "                   the 480i pixel aspect (4/3)/(320/448) =\n"
                   "                   1.8667 (x 2.0 / y 1.0714 at 640x480 — the\n"
                   "                   emulator's double-height interlaced display\n"
                   "                   texture stretched to the 4:3 window)\n"
                   "  --ps1            PSX look (ON by default): the GTE fixed-point\n"
                   "                   vertex transform (the console's own\n"
                   "                   arithmetic: UNR reciprocal + s16 1.3.12\n"
                   "                   matrices + >>12/>>16 truncations,\n"
                   "                   src/sh1_gte.c) + affine UV + 15-bit;\n"
                   "                   keybind P toggles it; --modern disables\n"
                   "  --modern         no wobble: float transform, perspective-\n"
                   "                   correct, 24-bit (the full opt-out)\n"
                   "  --dither         ordered dither in ps1 mode (v15: DEFAULT ON\n"
                   "                   — the PSX hardware DTE behavior; --no-dither\n"
                   "                   disables)\n"
                   "  --nofog          disable engine fog (raw unlit textures)\n"
                   "  --night          start in the NIGHT sequence env (default\n"
                   "                   pair {6,3}: Gfx_MapEnvSet(6,3) — the night\n"
                   "                   street where the flashlight is picked up,\n"
                   "                   map0_s01_events.c:979; 14m black fog,\n"
                   "                   spot 1.3 flashlight)\n"
                   "  --nightpair A,B  the pair the N key cycles to first, by\n"
                   "                   decomp index: 6,3 (default — 14m fog,\n"
                   "                   spot 1.3) or 7,4 (the later/nightmare\n"
                   "                   street: 9.3m THICK black fog, spot 0.7 —\n"
                   "                   map0_s02_events.c:118, map6_s01_2.c:557).\n"
                   "                   v8: ANY of the 21 presets is accepted.\n"
                   "                   N cycles day -> night -> nightmare -> day\n"
                   "  --envpair A,B    v8: Gfx_MapEnvSet(A,B) with ANY presets\n"
                   "                   0..20 (e.g. 2,2 interior-day enum-2 light;\n"
                   "                   6,5 interior dynamic fog; 13,13 dusk;\n"
                   "                   16,16 6.5m THICK fog; 9,9 nowheres...)\n"
                   "  --worldstage N   v8: WorldEnv_MapPresetSet world stage:\n"
                   "                   1 day {1,1}  2 night {6,3}  3 {9,9}\n"
                   "  --lensflare N    v8: enum-2 directional light source\n"
                   "                   (0 Default=ambient-only, 1 Custom,\n"
                   "                   2..5 Preset1..4; engine reads road data)\n"
                   "  --weather N      v8: boot weather (the map-load recipe):\n"
                   "                   0 none 1 snow 2 snow+ 5 rain 6 rain+\n"
                   "  --weather-target N  v12: boot RUNTIME weather transition\n"
                   "                   (sharedFunc_800D0B18 — the event recipe\n"
                   "                   with the 512-tick sine cross-fade):\n"
                   "                   0 none · 1-4 snow wind0-3 · 5-8 rain\n"
                   "                   wind0-3 (6 = the game's own event arg;\n"
                   "                   wind>=2 activates the wind machinery)\n"
                   "  --lightning      v8: arm the one-frame lightning flash\n"
                   "                   (func_8003EDA8; preset-8 env swap / +0.3)\n"
                   "  --listmodes      v8: print the 21-preset + pair inventory\n"
                   "  --preset N       v9: boot at preset N (Gfx_MapEnvSet(N,N)) —\n"
                   "                   any of the 21 (same as --envpair N,N)\n"
                   "  --menu           v9: start with the Tab mode browser OPEN\n"
                   "  --no-hud         v9: hide the on-screen env status HUD\n"
                   "  --r2view         v23: Extra View Mode Self_View ON (default —\n"
                   "                   the R2 camera view feature)\n"
                   "  --no-r2view      v23: Extra View Mode Normal (the view off)\n"
                   "  --r2ctrl M       v23: extraViewCtrl normal (view while held)\n"
                   "                   or reverse (view unless held)\n"
                   "  --r2-key K       v23: the view-button key (default V)\n"
                   "  --r2shot t=S,pan=Y,P,file=F.png\n"
                   "                   v23: deterministic R2-view still (the view\n"
                   "                   held from t=0, pan to (Y,P) deg at the engine\n"
                   "                   rate; prints the restriction proof)\n"
                   "  --day            start in the day fog env (pair {1,1}, default)\n"
                   "  --chunk-stream 0/1  FLEET-5 (W108-a, default 1): the engine's own\n"
                   "                   per-frame neighbour streaming — the mapLink\n"
                   "                   neighbours (still merged at boot) draw ONLY when\n"
                   "                   WorldMap_ChunkLoad's admission passes at the live\n"
                   "                   camera (PaddedDistanceToChunkEdgeGet <= 0,\n"
                   "                   map.c:780-781; exterior pad 4096 Q8, map.c:711;\n"
                   "                   the 4-closest active-chunk cap, terrain.h:8) —\n"
                   "                   the authentic PS1 pop-in. 0 = the v27 static\n"
                   "                   always-drawn merge (regression A/B)\n"
                   "  --flashlight     flashlight ON at start (engine auto-off\n"
                   "                   applies on identical pairs — the day street\n"
                   "                   {1,1} turns it off at the first tick)\n"
                   "  --no-flashlight  flashlight OFF at start (default)\n"
                   "  --env-dump FILE  per-tick env/light state audit dump\n"
                   "  --nosnow         disable the engine snow particles\n"
                   "  --snow-seed N    snow RNG seed (engine boot seed is unknown; default 1)\n"
                   "  --fire           W77: force-enable the fire particle family for the\n"
                   "                   room's overlay (default: on iff SH1X.envEffects.effectTexFlag\n"
                   "                   contains Fire); --no-fire disables it\n"
                   "  --fire-seed N    fire RNG seed (engine boot seed is unknown; default 1)\n"
                   "  --glass          W82: force-enable the glass particle family for the\n"
                   "                   room's overlay (default: on iff SH1X.envEffects.effectTexFlag\n"
                   "                   is Glass) and fire its cutscene break(s) at the --glass-break\n"
                   "                   tick; --no-glass disables it\n"
                   "  --glass-seed N   glass RNG seed (engine boot seed is unknown; default 1)\n"
                   "  --glass-break T  the break event's tick time in track seconds (default 0;\n"
                   "                   the MAP0_S01 second break follows 53 ticks later)\n"
                   "  --glass-at X,Y,Z debug: stage the break at the glTF point X,Y,Z (metres)\n"
                   "                   instead of the overlay's verbatim pane origin\n"
                   "  --t SECONDS      start time on the camera track\n"
                   "  --cam x y z tx ty tz [fov]   fixed debug camera override\n"
                   "                   (also ONE word, the same 6-7 values separated\n"
                   "                    by spaces and/or commas — --cam 53.0,4.3,\n"
                   "                    53.2,50.0,0.7,50.6,53.1301 — the copy-paste-\n"
                   "                    safe camera_roads.py output form)\n"
                   "  --fixcam N         boot the game's own Nth room camera (SH1X.cameras).\n"
                   "                     N indexes the CONCATENATION [fixedAngles...,\n"
                   "                     zoneCameras...] (the W79 index-stability contract)\n"
                   "                     — past the room's true fixed angles, N reaches\n"
                   "                     the chase/rail zone cameras, which are MOVING-\n"
                   "                     camera PREVIEWS at a representative spot, NOT\n"
                   "                     fixed angles (a note prints when the booted entry\n"
                   "                     is one; e.g. DR01FE/APU00FF have 0 true fixed\n"
                   "                     angles, so --fixcam 0 there boots a preview)\n"
                   "  --vcam             W82: run the game's PER-TICK camera system (the\n"
                   "                     vcExecCamera port, src/sh1_vcam.c) on the GLB's\n"
                   "                     SH1X.cameras.zones road table; Harry walks the\n"
                   "                     camdat track path (or --vcam-harry X Y Z [GLB feet]\n"
                   "                     facing --vcam-face X Z). One line per --shot:\n"
                   "                     'vcam: ticks=.. smooth=.. road=.. cam_mv=.. flare=..'\n"
                   "  --far-watch N [T]  W84: the look button (Pad_ButtonHeldBind(view)): N is\n"
                   "                     the held state 0..1 (>= 0.5 = held), T the game\n"
                   "                     time it goes down (default 0; also --far-watch-t\n"
                   "                     T). CHASE/SETTLE -> the far watch target (2.8/5.5/10\n"
                   "                     m ahead per area size, 0.8 m up), the camera target\n"
                   "                     warped every held tick, the character-in-screen\n"
                   "                     bias off; THROUGH_DOOR -> 1 held, else the 0.9->0\n"
                   "                     fall-off with the distance from the rail start\n"
                   "  --far-chara X,Y,Z  W103: force ONE far chara (GLB metres; also the\n"
                   "                     three-arg form --far-chara X Y Z) into the nearest-\n"
                   "                     enemy scan (vcSetNearestEnemyDataInVC_WORK): with\n"
                   "                     --far-watch the ENEMY branch of the far-watch target\n"
                   "                     runs (use_dist pulls toward it within the 15 m\n"
                   "                     window, the watch y anchors to its cameraOffsetY)\n"
                   "                     — the debug proof; --chara instances feed the same\n"
                   "                     scan when staged\n"
                   "  --door-rail [N]    W84: arm the THROUGH-DOOR rail at the boot (the room\n"
                   "                     event's setCameraRail -> SysFlag_SetCameraRail ->\n"
                   "                     vcSetFirstCamWork). N = the Nth setCameraRail map\n"
                   "                     event of SH1X.mapData (default 0); Harry boots at its\n"
                   "                     destination map point (the heading, the +0.4 m step,\n"
                   "                     the floor), else the --vcam-harry / track pose. The\n"
                   "                     first tick's camera target = 1.3 m behind the rail\n"
                   "                     start at feet - 1.95, then the per-map-type slide\n"
                   "  --door-rail-walk V W84: walk Harry on from the door at V m/s (the rail\n"
                   "                     ends 2.3 m from its start)                    \n"
                   "  --vcam-walk V      W130: the SCRIPTED WALK — Harry walks straight on\n"
                   "                     from the boot pose at V m/s along the boot facing\n"
                   "                     (the --vcam-face bearing or the -Z default),\n"
                   "                     WITHOUT arming the through-door rail: the\n"
                   "                     engine's own per-tick position integration — the\n"
                   "                     per-tick gate's driver\n"
                   "                     (tools/tests/camera_pertick_gate.py)      \n"
                   "  --vcam-trace FILE W130: the per-tick trajectory dump — one line per\n"
                   "                     vcExecCamera tick (the raw q19.12 eye / watch /\n"
                   "                     target, the decomp frame), asserted by the gate\n"
                   "                     against its decomp-integrated reference     \n"
                   "  --map-data-debug   W80: the SH1X.mapData overlay — the collision\n"
                   "                     trigger rects, the speed zones (the run-cap\n"
                   "                     hints), the map points + event trigger shapes,\n"
                   "                     and the chara spawn instances at the decomp\n"
                   "                     world positions (tools/gen_map_data.py data)\n"
                   "  --shot t=S,file=F.png  deterministic still at track time S\n"
                   "                        (simulates the 30 Hz tick-lockstep playback\n"
                   "                        session from t=0 — identical to what a 60 fps\n"
                   "                        display-duplicate session shows, the v20 law;\n"
                   "                        including the camdat turn filter)\n"
                   "  --tim-file F --tim N[,PAL]  view a TIM file (palette PAL;\n"
                   "                   N is the V45 E-5 dead flag — parsed, never applied)\n"
                   "  --window         force the realtime window (default anyway)\n"
                   "  --window-size WxH  window client size (default 960x672; 960x720\n"
                   "                   under --aspect43 — the 4:3 client that presents the\n"
                   "                   320x224 frame at the PS1 pixel aspect)\n"
                   "  --fps N          realtime present cap (v22 default 30 - the engine's\n"
                   "                   g_IntervalVBlanks=2 in-game cadence, one present per\n"
                   "                   tick; 60 = the 60 Hz display-duplicate presentation;\n"
                   "                   0 = unlimited)\n"
                   "  --duration S     auto-quit realtime/benchmark at track time S\n"
                   "  --save-final F.png  write final frame when realtime/benchmark ends\n"
                   "  --benchmark [N]  headless: simulate N frames at --fps steps/s\n"
                   "  --cam-dump F[,N]  audit: dump evalTrack over one cycle (N+1 rows)\n"
                   "                   to CSV (t,pos,look/yaw/pitch,fov) for the active\n"
                   "                   track, then exit\n"
                   "  --cutscene F.DMS  W80: play a game cutscene's DMS camera track\n"
                   "                   (the rip's ANIM folder .DMS files; src/sh1_dms.c = the\n"
                   "                   dms.c port — segments, hold-range compression, the\n"
                   "                   Q12 sample pipeline). The camera flies the authored\n"
                   "                   posTarget/lookAtTarget/projDist (fov = 2*atan(112/\n"
                   "                   projDist), SetGeomScreen semantics); --shot t=S /\n"
                   "                   --t scrub it. Overrides --cam/--fixcam\n"
                   "  --cutscene-mode NAME  W95-P4b: boot the CUTSCENE MODE — the same\n"
                   "                   arm as --cutscene with the NAME resolved from the\n"
                   "                   search paths (the raw path, input/anim/, input/,\n"
                   "                   the GLB dir). A missing name is a graceful no-op\n"
                   "                   (a warning, exit 0). At runtime: Z toggles,\n"
                   "                   SPACE pause, L/R scrub 1s, Up/Dn rate 0.5/1/2x,\n"
                   "                   the Tab browser's CUTSCENES rows arm too\n"
                   "  --chara F.glb    W94-F2: render a chara GLB (glbs_chara/{HERO,AR,SRL,\n"
                   "                   COC}.glb) as a SKINNED ANM-animated actor (the verbatim\n"
                   "                   anim.c playback: src/sh1_anm.c). The ANM defaults to the\n"
                   "                   chara's own file (input/HB_BASE.ANM for Harry, COC.ANM\n"
                   "                   for the Creeper); the TRS: the --cutscene DMS record\n"
                   "                   (name-paired), else the room's charaSpawns, else\n"
                   "                   --chara-pos. Repeat for up to 6 charas (the\n"
                   "                   engine's own NPC_COUNT_MAX cap).\n"
                   "  --chara-anm F    the explicit ANM (empty string = the bind pose)\n"
                   "  --chara-count N  the instance count (default: the room's spawn census)\n"
                   "  --anm-status N   the player's lower-body packed anim status (the\n"
                   "                   HARRY_BASE_ANIM_INFOS index; 4 = the WalkForward blend,\n"
                   "                   5 = the loop; default 4; W135-A3: 57..75 = the WEAPON\n"
                   "                   rows — pair with --anm-weapon, 76+ = the armed map\n"
                   "                   rows)\n"
                   "  --anm-status-upper N  the upper-body status (the two-pass bone mask,\n"
                   "                   player_control.c:1250-1260; default = --anm-status)\n"
                   "  --anm-weapon NAME\n"
                   "                   W135-A3: the GameFs_WeaponInfoUpdate twin (player_control.\n"
                   "                   c:8306-8468) — arm NAME's 20 HARRY_WEAPON_ANIM_INFOS rows\n"
                   "                   at the table's slots 56..75 (:8409-8412) + read its HB_WEP\n"
                   "                   file's raw keyframes into the FS_BUFFER_12 mirror at\n"
                   "                   kf 568 (:8427-8464), from the player chara GLB's own\n"
                   "                   extras.chara.mapAnims (no disk). NAME = the AttackType\n"
                   "                   (Handgun), the file (HB_WEP4.ANM) or the stem (HB_WEP4);\n"
                   "                   up to 4 rows (the last arm wins — the engine's own\n"
                   "                   one-equipped-weapon law)\n"
                   "  --anm-kf S:E:R   the synthetic NPC keyframe range START:END:RATE\n"
                   "                   (PlayLoop; default 94:<last>:30 - the Creeper spawn\n"
                   "                   seed Chara_AnimSet(creeper, Idle, 94), creeper.c:69)\n"
                   "  --chara-pos X,Y,Z  the actor position override (engine frame, y-Down)\n"
                   "  --chara-rot RX,RY,RZ  the actor rotation override (deg)\n"
                   "  --anm-dump F     the bone-matrix audit CSV (one row per tick x chara x\n"
                   "                   bone: the LOCAL Anim_BonesUpdate products, Q8 t Q12 m)\n"
                   "  --anm-swap C:S   W134-A3: the finale's runtime animFileIdx swap (the\n"
                   "                   func_800E94C0 debug twin, map7_s03_3.c:8106-8117) —\n"
                   "                   rewrite the CHARA row's resolved anim set to the\n"
                   "                   named alias set STEM (EndingCybil:SBL_LAST,\n"
                   "                   BloodyIncubator:BAR_LAST, EndingKaufmann:KAU_LAST,\n"
                   "                   Incubator:MAR_LAST; up to 4 rows)\n"
                   "  --anm-restore    the func_800E94F4 twin (:8122-8140) — every swapped\n"
                   "                   row returns to its static animFileIdx file\n"
                   "  --anm-rebind F:T W134-A3: the Chara_Load twin (spawn.c:13-20 — the\n"
                   "                   Fs_CharaAnimDataAlloc read through the row's CURRENT cell,\n"
                   "                   the finale's Chara_Load(Chara_EndingCybil) form) — re-point\n"
                   "                   a live instance's identity row FROM:TO (Cybil:EndingCybil)\n"
                   "  --anm-setstate C:S\n"
                   "                   W134-A3: the SetState twin (events_util.c:97-113 NPC branch)\n"
                   "                   — CHARA:PACKEDSTATUS writes through the row's own\n"
                   "                   anim-info table + the fc48 time seed (model.h:129-136)\n"
                   "  --cutscene-rate R  the event-step rate (playback frames / s; the\n"
                   "                   real drivers' 10x/8x/5x/4x on their steps —\n"
                   "                   map0_s00_2.c:142+; default 10.0 — the corpus's\n"
                   "                   dominant engine rate, the W101/A1-F2 law)\n"
                   "  --cutscene-dump F  audit: one CSV row per (playback frame x\n"
                   "                   actor) — camera pos/look/projDist/fov + every\n"
                   "                   chara entry's TRS (the design doc §6 --dump), then\n"
                   "                   exit; needs --cutscene\n"
                   "  --cutscene-dynamics  W90b: the camera rides the engine's scripted-\n"
                   "                   camera velocity system (vcUserCamTarget/WatchTarget\n"
                   "                   -> vcExecCamera; cam_mv_prm_user {accel 10/3,\n"
                   "                   max 6/2} + deflt_watch_mv_prm {1.2/2.2/0.22/0.7}),\n"
                   "                   warp on the FIRST tick only; the default stays the\n"
                   "                   drivers' hard-glued warp-every-tick form\n"
                   "  --cutscene-light-dump F  W90b: the cutscene LIGHT audit — one CSV\n"
                   "                   row per playback frame of the DMS LIGH/L_IN entries\n"
                   "                   (which lights exist, where they stand + the verbatim\n"
                   "                   -ratan2/ratan2 aim, map7_s01_2.c:450-454), then\n"
                   "                   exit; needs --cutscene\n"
                   "\nrealtime window keys:\n"
                   "  ESC quit | SPACE pause | R restart | +/- speed x0.125..x8\n"
                   "  Left/Right scrub 1s | N night/nightmare cycle | F flashlight\n"
                   "  M fog | B snow | P PSX-wobble | D dither | W weather | L lightning | S screenshot\n"
                   "W95-P4b CUTSCENE MODE: Z toggle on the current room (OPEN.DMS\n"
                   "  is the boot cutscene — the THRFF03 opening; the Tab browser's\n"
                   "  CUTSCENES rows pick another) | SPACE pause | Left/Right scrub\n"
                   "  1s | Up/Down rate 0.5/1/2x | Z again disarms\n"
                   "v49 USER PROGRAMMABLE LIGHT (task 3 — Harry's flashlight):\n"
                   "  The default anchor is the ENGINE TRAILING CAMERA geometry\n"
                   "  (the light = the player ~2.5 m ahead of the camera, the\n"
                   "  verbatim -15 deg beam pitch) — the reflection fires.\n"
                   "  I/K move fwd/back, J/O left/right, U/C up/down (camera\n"
                   "  frame — moves in all the ways the camera can; the first\n"
                   "  nudge freezes it into a free-world light) | T/G aim the\n"
                   "  pitch, A/E the yaw (the ANGLE DISTINCTION) | F toggles\n"
                   "  the flashlight (day modes stay inert — the Spot gates)\n"
                   "v23 R2 (self) view — the engine SELF_VIEW system:\n"
                   "  V (configurable --r2-key) hold = the view button; Y = Extra View\n"
                   "  Mode toggle; arrows = the restricted pan while engaged (head\n"
                   "  bounds +/-82deg yaw, +/-7.7deg pitch from HB_BASE.ANM; the\n"
                   "  Idle-branch correction limits the VIEW pan to ~+/-14deg)\n"
                   "\nv9 world-mode selection (all 21 presets + authentic pairs):\n"
                   "  Tab mode-browser (Up/Down select, Enter apply, 0-9 jump,\n"
                   "      Tab/Esc close) | [ ] cycle presets 0..20 | , . cycle pairs\n"
                   "  | H HUD toggle (live pair/fog/flashlight readout)\n");
            return 0;
        }
#ifdef LIVELY_PLAYER
        /* S17: the --wallpaper-* family is consumed by the LIVELY block
         * below — the strict parser must not fatal on them (this was the
         * v1.0.0 on-Windows instant-death: "unknown arg: --wallpaper-path").
         * The VALUE argument after each flag must be skipped too, else the
         * next iteration treats the bare path itself as an unknown arg.  */
        else if (!strncmp(a, "--wallpaper-", 12)) {
            /* flags that carry a value (the boolean ones take none) */
            if (!strcmp(a, "--wallpaper-path") ||
                !strcmp(a, "--wallpaper-scene") ||
                !strcmp(a, "--wallpaper-property") ||
                !strcmp(a, "--wallpaper-display") ||
                !strcmp(a, "--wallpaper-geometry") ||
                !strcmp(a, "--wallpaper-type") ||
                !strcmp(a, "--wallpaper-debug-port") ||
                !strcmp(a, "--wallpaper-user-data") ||
                !strcmp(a, "--wallpaper-audio-id") ||
                !strcmp(a, "--wallpaper-color-scheme") ||
                !strcmp(a, "--wallpaper-pause-media") ||
                !strcmp(a, "--wallpaper-volume")) {
                if (i + 1 < argc) i++;   /* skip the value */
            }
            continue;
        }
#endif
        else { LOG_ERR("unknown arg: %s (try --help)\n", a); return 1; }
    }
    /* W84: the look button and the through-door rail are --vcam inputs —
     * given without --vcam they switch it on (said once, here)              */
    if ((farWatchOn || doorRailOn) && !vcamOn) {
        vcamOn = 1;
        LOG_INFO("note: --far-watch/--door-rail run the per-tick camera (--vcam implied)\n");
    }

    /* ---- W78/W80/W89: resolve the presentation flags ----
     * Both --aspect43 and --interlace lock the render to the engine-native
     * 320x224 raster (the PS1 framebuffer); a conflicting explicit --res is
     * a clean error — checked ONCE here against the CLI value, BEFORE
     * either block forces w/h (with both flags given, the --aspect43
     * wording applies: it is the flag that presents). The two flags now
     * COMBINE (W89): the 4:3 resampler presents every interlace PNG.
     *
     * W78 --aspect43: the 4:3 canvas is width x width*3/4 (640x480 by
     * default). The window default becomes 4:3 too (960x720: the backends
     * stretch the frame to the client rect — x3.0 / y3.214, the same
     * pixel aspect as the PNG); an explicit non-4:3 --window-size is kept
     * and reported (the frame follows the client).
     *
     * W80 --interlace: the interlaced presentation renders the
     * engine-native 320x224 raster (the game's own interlaced screens
     * draw the 448-row framebuffer as 224-line fields — the projection
     * geometry stays the room's own). The 320x448 weave is the interlaced
     * frame geometry (VRAM rows 32..479); the field PNGs are the
     * per-VSync displays.                                          */
    if ((aspect43 || g_interlace) && resExplicit && (w != 320 || h != 224)) {
        if (aspect43) {
            LOG_ERR("bad --aspect43 with --res %dx%d: the 4:3 presentation "
                    "renders the engine-native 320x224 raster (the PS1 framebuffer) "
                    "and scales ONLY the presentation — drop --res (a --res render "
                    "is the NON-authentic presentation)\n", w, h);
        } else {
            LOG_ERR("bad --interlace with --res %dx%d: the 480i presentation "
                    "renders the engine-native 320x224 raster and presents the "
                    "interlaced field pair — drop --res\n", w, h);
        }
        return 1;
    }
    if (aspect43) {
        w = 320; h = 224;
        g_presentW = presentW;
        g_presentH = presentW * 3 / 4;
        if (!winSizeExplicit) {
            winW = 960; winH = 720;
        } else if (winW * 3 != winH * 4) {
            LOG_INFO("note: --window-size %dx%d is not 4:3 — the frame is stretched to "
                   "the client rect; a 4:3 window (e.g. %dx%d) is the authentic "
                   "presentation\n", winW, winH, winW, winW * 3 / 4);
        }
        LOG_INFO("[aspect43] the PS1 4:3 presentation: render 320x224 (engine-native), "
               "present %dx%d nearest (x%.4f / y%.4f; pixel aspect (4/3)/(320/224) = "
               "%.4f — pixels %.2f%% taller than wide), window %dx%d\n",
               g_presentW, g_presentH,
               (double)g_presentW / 320.0, (double)g_presentH / 224.0,
               (4.0 / 3.0) / (320.0 / 224.0), (240.0 / 224.0 - 1.0) * 100.0,
               winW, winH);
    }
    if (g_interlace) {
        w = 320; h = 224;
        frame_interlace_reset();
        LOG_INFO("[interlace] 480i presentation: render 320x224 engine-native, fields interleave to <base>_480i.png\n");
        if (g_verbose) {
        printf("[interlace] W80 detail: each written frame is one VSync drawing pass "
               "onto the HIDDEN field's lines (the dfe=0 displayed-field skip + "
               "every-other-row scanout, swanstation gpu.cpp:933-957 / gpu_sw."
               "cpp:344-360/:592-609); each even-field pass completes the "
               "448-row interlaced frame\n");
        }
        if (g_presentW > 0 && g_presentH > 0) {
            /* W89: the combined 480i + 4:3 presentation. The fields
             * present at the 240p pixel aspect (a 224-line scanout is a
             * full-raster image — the same mapping as --aspect43 alone);
             * the weave at the 480i pixel aspect (4/3)/(320/448) = 1.8667
             * — each VRAM row one scanline, exactly half the height of
             * the 240p pixel. The weave is what the emulator's 4:3
             * window shows (the double-height interlaced display
             * texture, gpu_sw.cpp:337-360 + gpu.cpp:714-715; the W89
             * block, sh1_raster.c, has the full derivation).            */
            if (g_verbose) {
            printf("[interlace+aspect43] W89: the combined 480i 4:3 presentation — "
                   "fields %dx%d <- 320x224 (x%.4f / y%.4f, pixel aspect 0.9333), "
                   "weave %dx%d <- 320x448 (pixel aspect "
                   "(4/3)/(320/448) = %.4f); a static field pair md5-matches the plain "
                   "--aspect43 presentation of the same frame\n",
                   g_presentW, g_presentH,
                   (double)g_presentW / 320.0, (double)g_presentH / 224.0,
                   g_presentW, g_presentH,
                   (4.0 / 3.0) / (320.0 / 448.0));
            }
        }
    }

    /* ---- v8: --listmodes — the complete world-mode inventory ---- */
    if (listModes) {
        static const char *modeNames[21] = {
            "fog-off ambient room (wLI 1.15, no fog, 100m)",
            "THR day street (fog 13.5m, {108,100,116})",
            "interior day, ENUM-2 directional light (fog 14m)",
            "night street + FLASHLIGHT (spot 1.3, fog off)",
            "nightmare flashlight (spot 0.7, fog off)",
            "interior flashlight, DYNAMIC fog (field_E=3) + overlap",
            "night street (fog 14m black, wLI 0.44)",
            "night THICK (fog 9.29987m black)",
            "LIGHTNING flash env (maxB 0x50, fog 40m)",
            "nowheres rust (map7_s03, tint 1.0/0.7/0.6)",
            "lighter-equipped env (UseLighter, maxB 0x92)",
            "red darkness (tint 1.3/0.4/0.2)",
            "interior flashlight (wLI 0.1)",
            "dusk street (fog 13.5m {92,84,100})",
            "rust/brown flashlight (maxB 0x38, tint 1.1/0.6/0.65)",
            "dark red flashlight (maxB 0xC4)",
            "dim flashlight (spot 1.4, tint 0.85/0.6/0.6)",
            "THICK fog room (fog 6.5m {108,100,100})",
            "bright spotlight (spot 2.5)",
            "blue night (fog 15m, tint 0.5/0.88/1.25)",
            "map4_s03 flashlight (spot 0.8)"
        };
        LOG_INFO("MAP_EFFECTS_INFOS — the COMPLETE 21-preset table (map_info.c, verbatim):\n");
        for (int k = 0; k < 21; k++) {
            const ShEffectsInfo *p = &SH_MAP_EFFECTS_INFOS[k];
            LOG_INFO("  [%2d] %-58s\n        spot %5d  wLI %5d  tint %d/%d/%d  fog %s %6d  "
                   "color {%d,%d,%d}  maxB 0x%02X  enum-%d\n",
                   k, modeNames[k],
                   p->spotLightIntensity, p->worldLightIntensity,
                   p->worldTintQ12[0], p->worldTintQ12[1], p->worldTintQ12[2],
                   p->field_E ? (p->field_E == 3 ? "DYN" : "ON ") : "OFF",
                   p->fogDistance,
                   p->fogColor[0], p->fogColor[1], p->fogColor[2],
                   p->flags[1], p->flags[2]);
        }
        LOG_INFO("\nAuthentic env PAIRS (world_effects.c + every map call site):\n");
        LOG_INFO("  map-defaults D_800A9F80..A4: {1,1} {2,2} {6,3} {7,4} {6,10} {6,5} {9,9} {6,6} {3,3} {5,5}\n");
        LOG_INFO("  WorldEnv_MapPresetSet stages: 1 day {1,1}/{2,2}  2 night {6,3}/{7,4}  3 {9,9}\n");
        LOG_INFO("  event pairs: {18,18} {9,9} {4,4} {16,16} {7,4} {2,2} {13,13} {1,1} {6,3}\n"
               "               {6,12} {15,15} {19,4} {6,20} {14,14}\n"
               "  load-blend targets (Gfx_MapEnvUpdate S32): {11,11} {17,17} {10,10}\n"
               "               {7,9} {7,7}\n");
        LOG_INFO("\nWeather modes (Particle_EnvironmentSet): 0 none  1 snow  2 snow+windflag\n"
               "                                          5 rain  6 rain+windflag\n");
        LOG_INFO("Runtime weather transitions (sharedFunc_800D0B18, --weather-target / W key):\n"
               "   0 none · 1 snow wind0 · 2 snow wind1 · 3 snow wind2 · 4 snow wind3\n"
               "   5 rain wind0 · 6 rain wind1 (the game's event arg) · 7 rain wind2 · 8 rain wind3\n"
               "   (512-tick sine cross-fade; field_234A transition lock; 800DD592\n"
               "    snow-spawn-type switch; wind>=2 = the live wind ramp)\n");
        LOG_INFO("Keys: N env cycle  F flashlight  W weather cycle (0..8, verbatim D0B18)  L lightning\n");
        LOG_INFO("v9: Tab mode-browser  [ ] preset cycle  , . pair cycle  H HUD  --preset N --menu --no-hud\n");
        return 0;
    }

#ifdef LIVELY_PLAYER
    /* S26 audit C2-1: snapshot the compiled-in DR_WAVE defaults NOW —
     * this block runs BEFORE the boot scene loads (scene_load_glb below),
     * the only seam point ahead of any waterRefract override.           */
    lp_drwave_snapshot();
    /* ---- the Lively Wallpaper player contract (the C# players' args) ---
     * S17 ROOT-CAUSE FIX: this block ran AFTER the strict arg loop, whose
     * `unknown arg` tail rejects --wallpaper-* and EXITS 1 — the player
     * died instantly on real launches ("unknown arg: --wallpaper-path").
     * The strict loop now skips the lively family when LIVELY_PLAYER is
     * defined; this block is where they are consumed.                       */
    {
        for (int i = 1; i < argc; i++) {
            const char *a = argv[i];
            if (!strcmp(a, "--wallpaper-path") && i + 1 < argc) {
                g_lp_input_dir = argv[++i];
            } else if (!strcmp(a, "--wallpaper-scene") && i + 1 < argc) {
                /* explicit boot scene: a room name, or "" (the default) */
                snprintf(g_lp_scene_new, LP_SCENE_MAX, "%s", argv[++i]);
            } else if (!strcmp(a, "--wallpaper-property") && i + 1 < argc) {
                g_lp_props_path = argv[++i];
            } else if (!strcmp(a, "--wallpaper-display") && i + 1 < argc) {
                ++i;   /* accepted, unused (lively re-sizes the window)   */
            } else if (!strcmp(a, "--wallpaper-geometry") && i + 1 < argc) {
                ++i;   /* accepted, unused (client rect driven)           */
            } else if (!strcmp(a, "--wallpaper-type") && i + 1 < argc) {
                ++i;   /* accepted, unused                               */
            } else if (!strcmp(a, "--wallpaper-verbose-log") ||
                       !strcmp(a, "--wallpaper-pause-event") ||
                       !strcmp(a, "--wallpaper-audio") ||
                       !strcmp(a, "--wallpaper-system-information")) {
                /* accepted boolean flags with no engine effect          */
            }
        }
        wantWindow = 1;     /* the player IS the realtime window          */
        hudOn = 0;          /* a wallpaper never shows the debug HUD       */
        /* the LivelyProperties.json copy: restore the persisted state at
         * boot (the C# players' RestoreLivelyProperties parity — but for
         * a native player we read the plain JSON ourselves).              */
        if (g_lp_props_path && g_lp_scene_new[0] == 0) {
            /* R4b-2: the regular-file guard — a FIFO path would hang the
             * boot BEFORE the Type:0 handshake (the wall never starts)   */
            struct stat st;
            FILE *pf = (stat(g_lp_props_path, &st) == 0 &&
                        S_ISREG(st.st_mode))
                           ? fopen(g_lp_props_path, "rb") : NULL;
            if (pf) {
                long jsz = 0;
                fseek(pf, 0, SEEK_END); jsz = ftell(pf); fseek(pf, 0, SEEK_SET);
                if (jsz > 0 && jsz < 1 << 20) {
                    char *txt = (char *)malloc((size_t)jsz + 1);
                    if (txt && fread(txt, 1, (size_t)jsz, pf) == (size_t)jsz) {
                        txt[jsz] = 0;
                        char scene[LP_SCENE_MAX] = {0};
                        /* S19: the panel schema nests the value one level
                         * down ("scene": {"type":"dropdown","value":42});
                         * flat shape (hand senders) first, nested second   */
                        lp_json_str(txt, "scene", scene, sizeof(scene));
                        int idx = lp_json_int(txt, "scene");
                        if (!scene[0] && idx < 0) {
                            lp_json_value_str(txt, "scene", scene, sizeof(scene));
                            idx = lp_json_value_int(txt, "scene");
                        }
                        char envp[32] = {0};
                        if (scene[0]) {
                            snprintf(g_lp_scene_new, LP_SCENE_MAX, "%s", scene);
                        } else if (idx >= 0 && idx < LP_SCENE_COUNT) {
                            snprintf(g_lp_scene_new, LP_SCENE_MAX, "%s",
                                     g_lp_scenes[idx]);
                        }
                        int envRead = lp_json_str(txt, "envpair", envp, sizeof(envp));
                        if (!envRead)
                            envRead = lp_json_value_str(txt, "envpair", envp, sizeof(envp));
                        /* S19 audit D5: the panel persists a dropdown as the
                         * INT item index (CommandHandler.cs: lp[name]["value"]
                         * = selectedIndex) — map it through the SAME pair
                         * table the live Type-14 IPC path uses, so a saved
                         * "6,3" (index 3) restores at boot like it does live */
                        if (!envRead) {
                            int eidx = lp_json_value_int(txt, "envpair");
                            /* -1 = miss; 0 = "camdat" (revert-to-authored, skip);
                             * 1..7 map to the authored pair strings (8 items, indices 0-7;
                             * the bound eidx > 0 && eidx < 8 takes 1..7) */
                            static const char *lp_env_items[] = {
                                "camdat", "1,1", "2,2", "6,3", "7,4",
                                "9,9", "13,13", "16,16"
                            };
                            if (eidx > 0 && eidx < (int)(sizeof(lp_env_items)/sizeof(lp_env_items[0]))) {
                                snprintf(envp, sizeof(envp), "%s", lp_env_items[eidx]);
                                envRead = 1;
                            }
                        }
                        if (envRead && strcmp(envp, "camdat")) {
                            int a2 = -1, b2 = -1;
                            if (sscanf(envp, "%d,%d", &a2, &b2) == 2 &&
                                a2 >= 0 && a2 <= 20 && b2 >= 0 && b2 <= 20) {
                                envPair0 = a2; envPair1 = b2;
                            }
                        }
                    }
                    free(txt);
                }
                fclose(pf);
            }
        }
        /* apply checkbox defaults from the properties copy (fog/snow/..) */
        if (g_lp_props_path) {
            struct stat st;   /* R4b-2: the regular-file guard, site 3    */
            long jsz = 0; char *txt = NULL;
            FILE *pf = (stat(g_lp_props_path, &st) == 0 &&
                        S_ISREG(st.st_mode))
                           ? fopen(g_lp_props_path, "rb") : NULL;
            if (pf) {
                fseek(pf, 0, SEEK_END); jsz = ftell(pf); fseek(pf, 0, SEEK_SET);
                if (jsz > 0 && jsz < 1 << 20) {
                    txt = (char *)malloc((size_t)jsz + 1);
                    if (txt && fread(txt, 1, (size_t)jsz, pf) == (size_t)jsz) {
                        txt[jsz] = 0;
                        int v;
                        /* S19: flat first (test senders), the panel's nested
                         * "value": fallback second (the app's real schema)  */
                        #define LP_BOOL(k, d) \
                            ((v = lp_json_bool(txt, k, d)) != (d) ? v : lp_json_value_bool(txt, k, d))
                        if ((v = LP_BOOL("fog", -1)) >= 0) fogForced = v;
                        if ((v = LP_BOOL("snow", -1)) >= 0) { snowEnabled = v; snowForced = v; }
                        if ((v = LP_BOOL("dither", -1)) >= 0) { dither = v; ditherForced = v; }
                        if ((v = LP_BOOL("wobble", -1)) >= 0) { opts.ps1 = v; opts.linear = !v; psxForced = v; }
                        if ((v = LP_BOOL("flashlight", -1)) >= 0) flashlightForced = v;
                        /* W82/W80 surfaces: the vcam checkbox boots the
                         * per-tick camera runtime (the boot site below runs
                         * the full --vcam recipe); the mapdata checkbox is
                         * the debug overlay's plain draw gate. */
                        if ((v = LP_BOOL("vcam", -1)) >= 0) vcamOn = v;
                        if ((v = LP_BOOL("mapdata", -1)) >= 0) g_mapdataDebug = v;
                        /* S19 latent: the "Present cap (fps)" slider is a
                         * NESTED "value" too — restore it at boot exactly
                         * like the live lp_slider Type-12 does (g_lp_fps_cap
                         * drives the present pacing at 16077). The bundled
                         * LivelyProperties.json declares min 15/max 60/step 5;
                         * accept the same 1..240 the live path does. Flat
                         * first (hand senders), nested second — the same
                         * flat-first order every sibling restore uses.      */
                        if ((v = lp_json_int(txt, "fps")) < 1 || v > 240)
                            v = lp_json_value_int(txt, "fps");
                        if (v >= 1 && v <= 240)
                            g_lp_fps_cap = v;
                    }
                    free(txt);
                }
                fclose(pf);
            }
        }
        #undef LP_BOOL   /* audit B-D7: the macro was never undef'd — it
                          * leaked past this block into the rest of the TU */
        /* the boot scene: <wallpaper-dir>\sh1\<SCENE>.glb (the bundle
         * layout), or <wallpaper-dir>\<SCENE>.glb (a plain import)      */
        if (g_lp_scene_new[0]) {
            char p[512];
            snprintf(p, sizeof(p), "%s" LP_SEP "sh1" LP_SEP "%s.glb",
                     g_lp_input_dir ? g_lp_input_dir : ".", g_lp_scene_new);
            if (!file_exists(p))
                snprintf(p, sizeof(p), "%s" LP_SEP "%s.glb",
                         g_lp_input_dir ? g_lp_input_dir : ".", g_lp_scene_new);
            if (file_exists(p)) glbPath = strdup(p);
        }
        /* the camdat: <wallpaper-dir>\sh1\camdat.json (bundle layout)   */
        if (g_lp_input_dir) {
            char p[512];
            snprintf(p, sizeof(p), "%s" LP_SEP "sh1" LP_SEP "camdat.json", g_lp_input_dir);
            if (file_exists(p)) camdatPath = strdup(p);
            if (!inputDir) inputDir = g_lp_input_dir;
        }
        if (camdatPath) g_lp_camdat_path = camdatPath;  /* audit A-D4 */
    }
#endif /* LIVELY_PLAYER */
    /* ---- optional standalone TIM viewer ----
     * W55 audit (f6s, TIM/Live/CLI): moved ABOVE the scene-input discovery.
     * The viewer is a STANDALONE tool (its own doc block at the TimImage
     * section: "OPTIONAL TIM PAGE VIEWER ... NOT required by the scene
     * (GLTF only)"; --help: "--tim-file F --tim N[,PAL]  view page N
     * (palette PAL) of a TIM file") — it touches NO scene state, yet the
     * old position (after the discovery chain) made `--tim-file X` in a
     * clean directory exit 1 with "cannot find THRF9FD.glb" BEFORE the
     * viewer ever ran (verified: cwd without input/THRF9FD.glb). The
     * packaged release layout (input/THRF9FD.glb + camdat.json beside
     * the exe) masked it. --listmodes already exits pre-discovery for the
     * same standalone reason; a --tim-file run now does too. Behavior is
     * unchanged when the scene inputs exist (the viewer returns before
     * any scene loading either way). */
    if (timFile) {
        TimImage tim;
        if (!tim_load(&tim, timFile)) {
            LOG_ERR("cannot load TIM %s\n", timFile);
            return 1;
        }
        LOG_INFO("TIM %s: %dx%d, %d palettes\n", timFile, tim.w, tim.h, tim.clutCount);
        Frame fb; frame_alloc(&fb, w, h);
        blit_tim(&fb, &tim, timPalette);
        char out[1024];
        ensure_dir_simple(outdir);
        snprintf(out, sizeof(out), "%s/tim_p%02d_%dx%d.png", outdir, timPalette, tim.w, tim.h);
        if (!write_png_rgb(out, fb.rgb, fb.w, fb.h)) {
            /* v6 (W63): the write used to fail SILENTLY (exit 1, no
             * message) — same class as f2's --shot lead B; the file's
             * own convention (the --shot/--r2shot writers): loud error */
            LOG_ERR("failed to write %s\n", out);
            return 1;
        }
        LOG_INFO("wrote %s\n", out);
        if (timView >= 0) { /* V45 E-5: DEAD — N parsed but never applied; NOT a palette selector (blit_tim used only timPalette) */ }
        tim_free(&tim);
        free(fb.rgb); free(fb.z);
        return 0;
    }

    /* ---- locate inputs: explicit path > cwd > input/ ----
     * v33.8: the CAMDAT resolves FIRST and its FIRST MODEL's GLB is the
     * default scene. The old order always booted THRF9FD.glb (the town
     * street — no propAnims), so the drop-in flow (a folder holding
     * camdat.json + the user's GLBs, no --glb) either errored out ("cannot
     * find THRF9FD.glb") or played an UNANIMATED street while the camdat
     * pointed at an animated room — the user-reported "PoC not animated
     * AT ALL" (v33.3). Order now: --glb > camdat models[0].file (cwd /
     * input/) > THRF9FD.glb (the wallpaper street fallback). */
    char glbBuf[512], cdBuf[512];
    if (!camdatPath) {
        const char *cands[4] = { "camdat.json", "input/camdat.json", "./camdat.json", "./input/camdat.json" };
        if (inputDir) {
            snprintf(cdBuf, sizeof(cdBuf), "%s/camdat.json", inputDir);
            cands[0] = cdBuf;
        }
        for (int i = 0; i < 4; i++) {
            if (file_exists(cands[i])) { camdatPath = cands[i]; break; }
        }
        if (!camdatPath) {
            LOG_ERR("cannot find camdat.json (use --camdat FILE or --input DIR)\n");
            return 1;
        }
        camdatAuto = 1;   /* auto-discovered: camera track only, not an
                           * authored env for this room (v33) */
    }
    if (!glbPath) {
        /* v33.8: peek the camdat's models[0].file — the USER'S authored
         * scene is the default (json_parse + the same accessors the camdat
         * loader uses; a malformed file falls through to THRF9FD, the
         * loader below reports the JSON error itself). */
        char first[512] = {0};
        int haveFirst = 0;
        {
            FILE *fj = fopen(camdatPath, "rb");
            if (fj) {
                fseek(fj, 0, SEEK_END);
                long jsz = ftell(fj);
                fseek(fj, 0, SEEK_SET);
                if (jsz > 0 && jsz < 16L * 1024 * 1024) {
                    char *jtext = (char *)malloc((size_t)jsz + 1);
                    if (jtext && fread(jtext, 1, (size_t)jsz, fj) == (size_t)jsz) {
                        jtext[jsz] = 0;
                        JValue *root = json_parse(jtext, (size_t)jsz);
                        if (root) {
                            const JValue *models = jarr(root, "models");
                            const JValue *m0 = models ? jat(models, 0) : NULL;
                            const char *mf = m0 ? jstr(m0, "file", "") : "";
                            if (mf && *mf) {
                                snprintf(first, sizeof(first), "%s", mf);
                                haveFirst = 1;
                            }
                            jfree(root);
                        }
                        free(jtext);
                    } else if (jtext) free(jtext);
                }
                fclose(fj);
            }
        }
        if (haveFirst) {
            /* strip any directory part — candidates resolve against the
             * cwd and the --input dir, mirroring the THR fallback below */
            const char *base = strrchr(first, '/');
            #ifdef _WIN32
            { const char *bs = strrchr(first, '\\'); if (bs && (!base || bs > base)) base = bs; }
            #endif
            base = base ? base + 1 : first;
            static const char *pfx[2] = { "", "input/" };
            for (int k = 0; k < 2 && !glbPath; k++) {
                char try[600];
                snprintf(try, sizeof(try), "%s%s", pfx[k], base);
                if (file_exists(try)) {
                    char *dup = strdup(try);
                    if (dup) { glbPath = glbPathOwned = dup; }
                }
            }
            if (inputDir && !glbPath) {
                char try[600];
                snprintf(try, sizeof(try), "%s/%s", inputDir, base);
                if (file_exists(try)) {
                    char *dup = strdup(try);
                    if (dup) { glbPath = glbPathOwned = dup; }
                }
            }
            if (glbPath)
                LOG_INFO("[boot] camdat default scene: %s (models[0].file)\n",
                       glbPath);
        }
        if (!glbPath) {
            const char *cands[4] = { "THRF9FD.glb", "input/THRF9FD.glb", "./THRF9FD.glb", "./input/THRF9FD.glb" };
            if (inputDir) {
                snprintf(glbBuf, sizeof(glbBuf), "%s/THRF9FD.glb", inputDir);
                cands[0] = glbBuf;
            }
            for (int i = 0; i < 4; i++) {
                if (file_exists(cands[i])) { glbPath = cands[i]; break; }
            }
            if (!glbPath) {
                LOG_ERR("cannot find THRF9FD.glb (use --glb FILE or --input DIR)\n");
                return 1;
            }
        }
    }

    /* ---- load the scene DIRECTLY from the GLB ---- */
    Scene sc;
    if (!scene_load_glb(&sc, glbPath)) { free(glbPathOwned); return 1; }
    /* W106: the room-audio source (the cutscene arm/disarm re-reads the
     * SH1X.audio block from this file — see g_audioRoomGlb) */
    snprintf(g_audioRoomGlb, sizeof g_audioRoomGlb, "%s", glbPath);
    /* W80 (MapDataRun): the --map-data-debug plane anchor — the MAIN
     * room's own floor, captured BEFORE the mapLink neighbor merge
     * extends sc.bounds (a merged neighbor at another level would sink
     * the overlay plane under the room; src/sh1_mapdata.c). */
    g_mapdataPlaneY = sc.bounds.bmin.y;
    sh1x_floor_probe_scene_set(&sc);   /* W188: the spawn-floor probe */
    {   /* v27 mapLink: merge the present neighbor GLBs (silent no-op when
         * the files are absent; the per-frame chunk-stream gate decides
         * which merged cells actually draw — W181-S5: interiors too) */
        int nb = sh1x_load_neighbors(&sc, glbPath);
        if (nb)
            LOG_INFO("mapLink: %d neighbor room(s) merged (cliff continuation)\n",
                   nb);
    }
    /* FLEET-5 (W108-a) + W181-S5: the boot line — the streaming law is
     * ACTIVE for BOTH classes. Per frame, WorldMap_ChunkLoad's own
     * admission (WorldMap_PaddedDistanceToChunkEdgeGet <= 0, world/
     * map.c:780-781) at the admission point (the HERO-keyed `pos` of
     * WorldGfx_CloseRangeChunksInit while a player chara is staged —
     * the cutscene HERO; the render camera otherwise) decides which
     * merged neighbour cells draw — the authentic PS1 pop-in (the
     * engine's own 4096-Q8 exterior pad, map.c:711; the authentic
     * behavior the owner demanded: the real game's pop-in IS this
     * late). INTERIORS (W181-S5): the engine's interior ring admits
     * ONLY the position's own cell (map.c:774 — the boot path runs the
     * same law, game_boot.c:152-165) and the draw match requires the
     * projPos cell (map.c:1128-1145), so merged interior neighbours
     * stay masked unless HERO stands in them. --chunk-stream 0 restores
     * the v27 static always-drawn merge (the A/B). */
    if (g_chunkStream)
        LOG_INFO("chunk-stream: ACTIVE — WorldMap_ChunkLoad law (map.c:740-807):"
               " %d merged neighbour cell(s)%s gated per-frame at the admission"
               " point (exterior pad 4096 Q8, keep %d closest; interior:"
               " own cell only + projPos draw match);"
               " --chunk-stream 0 = static merge\n",
               sc.nbChunkCount,
               sc.sh1x.mapLink.isExterior ? "" : " [interior law: map.c:774/:1136-1145]",
               sc.sh1x.hasMapLink ? sc.sh1x.mapLink.activeChunks : 4);
    /* v41 (audit A-3): the map-load WorldObjectsInit stand-in — the
     * engine's Map_WorldObjectsInit (map5_s00.c:1247-1250) calls
     * func_800CB0D8 (the water-ripple spawn: 49 shared-RNG draws)
     * UNCONDITIONALLY at map load, BEFORE the first frame's per-frame
     * consumers. Placed after the neighbor merge so the assembled
     * scene is complete; the helper takes the first driver-21 entry
     * (one spawn set per room GLB, like the engine's one call per
     * map). GLBs without a waterRipple anim consume NOTHING (the loop
     * finds no driver-21 entry) — shipped rooms are unaffected. */
    sh1x_water_ripple_spawn(&sc.sh1x);
    /* W231: THE MAP-BOOT LIGHTNING RESET — the engine's own call site
     * chain, verbatim: GameBoot_InGameInit (game_boot.c:297) calls
     * func_8005E650 (env_effects.c:283-308), which invokes the loaded
     * overlay's g_MapOverlayHdr.initWorldObjects (env_effects.c:305-
     * 307) — for map7_s03 that is Map_WorldObjectsInit
     * (map7_s03_3.c:8142, registered at header.c:61), whose body
     * resets the whole finale FX family at every map load:
     * D_800F4820 = 0 (:8172 — the epilogue-static gate) +
     * func_800D5D24 (:8174) + func_800E16FC (:8175 — the port's
     * sh1_lightning_reset, the verbatim map7_s03 boot init) +
     * D_800F4838/D_800F4830 = 0 (:8177-8178). This is the ONE
     * production reset site (NOT sem_end — the W220 law: the family
     * deliberately SURVIVES the walk END into the ending screens; NOT
     * the per-driver arm — the endings chain runs several drivers on
     * ONE map load, LAST5 -> LAST4 -> ENDAB/ENDBB as separate map
     * events): a fresh scene load boots the family dead, exactly as
     * the engine's every-map-load init does. */
    sh1_lightning_reset();
    /* W80 (MapDataRun): the chara spawn exec — Game_NpcRoomInitSpawn's
     * slot derivation (npc_main.c:58-161) placing the ACTOR INSTANCES
     * engine-fresh (charaId/group resolve, stateStep = the spawn flags,
     * the slot bit, position + heading), minus the gameplay-only gates
     * (the 22 m player proximity, the difficulty) — src/sh1_mapdata.c.
     * A render engine has no player; the instances feed the
     * --map-data-debug overlay markers. */
    sh1x_mapdata_spawn_exec(&sc.sh1x);
    if (sc.sh1x.mapData.hasMapData) {
        const Sh1xMapData *md = &sc.sh1x.mapData;
        LOG_INFO("mapData: %s [%s] %d pts, %d ct, %d ev, %d spawns"
               " (%d inst), %d zones\n",
               md->overlay, md->mapType, md->nPoints, md->nCollTriggers,
               md->nEvents, md->nSpawns, md->nSpawnInst, md->nSpeedZones);
    }
    /* v50 (W70): --fixcam N — the game's own fixed camera from the GLB's
     * SH1X.cameras.fixedAngles (the decomp g_MapOverlayHdr.cameraPaths
     * tables). The same override path --cam fills (useFixed); the camera
     * data is the ripper's derived settled camera (the verbatim
     * vc_main.c port — docs/CAMERA_SYSTEM.md). */
    if (fixCamIdx >= 0) {
        const Sh1x *sx = &sc.sh1x;
        if (!sx->hasCameras) {
            LOG_ERR("--fixcam %d: this GLB has no SH1X.cameras "
                    "block (pre-v50 GLB? re-rip or refresh with tools/"
                    "glbs_extras_refresh.py --w70-cams)\n", fixCamIdx);
            scene_free(&sc);            /* W70: the error exits free the
                                          * loaded scene (the audit-fleet
                                          * leak class the pre-existing
                                          * --track path still carries) */
            free(glbPathOwned);         /* W72: + the owned GLB path */
            return 1;
        }
        if (sx->camFixCount <= 0) {
            /* W72: the block exists but parsed 0 usable cameras — a
             * different failure than the absent block (a room whose
             * zone table has no camera for its chunk; the camtrack
             * tooltip's case). Same clean error exit. */
            LOG_ERR("--fixcam %d: the SH1X.cameras block has no "
                    "usable fixed camera (0 parsed — a room whose "
                    "zone table has no camera for its chunk)\n", fixCamIdx);
            scene_free(&sc);
            free(glbPathOwned);         /* W72: + the owned GLB path */
            return 1;
        }
        if (fixCamIdx >= sx->camFixCount) {
            /* W86-d: "room camera(s)" (was "fixed camera(s)") — the W79
             * split carries the chase previews in the same list, so the
             * count is the room's whole [fixedAngles..., zoneCameras...]
             * concatenation, not just the true fixed angles. */
            LOG_ERR("--fixcam %d: only %d room camera(s) in this "
                    "GLB (0..%d) — the [fixedAngles..., zoneCameras...] "
                    "concatenation; past the true fixed angles, N reaches "
                    "the MOVING-camera previews\n", fixCamIdx, sx->camFixCount,
                    sx->camFixCount - 1);
            scene_free(&sc);
            free(glbPathOwned);         /* W72: + the owned GLB path */
            return 1;
        }
        const Sh1xCam *fc = &sx->camFixed[fixCamIdx];
        if (ovr.useFixed)
            LOG_INFO("note: --fixcam overrides --cam\n");
        ovr.useFixed = 1;
        ovr.eye.x = fc->eye[0];   ovr.eye.y = fc->eye[1];   ovr.eye.z = fc->eye[2];
        ovr.target.x = fc->watch[0]; ovr.target.y = fc->watch[1];
        ovr.target.z = fc->watch[2];
        ovr.fovDeg = fc->fovDeg;
        fixcamLensFlare = fc->lensFlareIdx;   /* W76: the zone's own flare */
        LOG_INFO("fixcam %d: game camera zone %d (eye %.3f,%.3f,%.3f watch "
               "%.3f,%.3f,%.3f fov %.4f)%s\n", fixCamIdx, fc->zone,
               fc->eye[0], fc->eye[1], fc->eye[2],
               fc->watch[0], fc->watch[1], fc->watch[2], fc->fovDeg,
               fc->isolated ? " [isolated zone]" : "");
        /* W86-d (the consumer audit): the preview-class note — the owner's
         * "some fixed cameras look wrong" class. N indexes the
         * concatenation [fixedAngles..., zoneCameras...] (the declared
         * index-stability contract, unchanged), so in a room whose zone
         * table has NO true VC_MV_FIX_ANG record for its chunk
         * (roomFixAngCount=0 — e.g. DR01FE, APU00FF) --fixcam 0 happily
         * boots — a CHASE-PREVIEW: the game's chase/rail camera settled
         * at a representative spot, a MOVING camera in-game, NOT a fixed
         * angle. Say so, loudly. Behavior is unchanged (the same camera
         * boots; the print is new). */
        if (!fc->isFixAng)
            LOG_WARN("note: --fixcam %d is NOT a VC_MV_FIX_ANG record — a "
                   "MOVING-camera PREVIEW (the game's chase/rail camera at "
                   "a representative spot); N indexes [fixedAngles..., "
                   "zoneCameras...] (this GLB: %d true fixed angle(s) of "
                   "%d camera(s))\n",
                   fixCamIdx, sx->camFixAngCount, sx->camFixCount);
    }
    /* ---- W95-P4b: the DMS NAME resolution + the CUTSCENES search dir ----
     * --cutscene-mode NAME resolves through the --cutscene search paths
     * into cutPath (the SAME boot block arms it — the runtime-toggle
     * surface's boot form); --cutscene itself rides the same resolver so
     * a bare NAME ("OPEN.DMS") finds the input/anim rip copy (a raw
     * path still opens directly — every pre-W95-P4b invocation is
     * unchanged; an unresolvable --cutscene path keeps the W80 failure).
     * The GLB dir is captured here for the runtime list (before the W72
     * owned-path free below). */
    sh1_cutscene_dir_of(g_cutGlbDir, sizeof(g_cutGlbDir), glbPath);
    if (cutModeName && cutModeName[0]) {
        if (cutPath) {
            LOG_INFO("note: --cutscene overrides --cutscene-mode (the explicit "
                   "path wins)\n");
            cutModeName = NULL;
        } else {
            static char cutModeBuf[600];   /* persists into the boot block
                                           * below (main is one-shot)     */
            if (sh1_cutscene_name_resolve(cutModeBuf, sizeof(cutModeBuf),
                                         cutModeName, g_cutGlbDir)) {
                cutPath = cutModeBuf;   /* the SAME boot block arms it    */
            } else if (sh1_dms_glb_has(cutModeName)) {
                /* W114 primary (the W114-R2 REMAINS item): the disk probe
                 * missed but a staged ROOM GLB carries the embed — hand
                 * the bare NAME to the boot block; sh1_dms_load's GLB-first
                 * route (the room half of the GLB-only law) serves the
                 * payload with NO loose DMS on disk. */
                snprintf(cutModeBuf, sizeof(cutModeBuf), "%s", cutModeName);
                cutPath = cutModeBuf;
                LOG_WARN("cutscene-mode: %s not on disk — serving from the "
                       "ROOM GLB embed (scenes[0].extras.SH1X.cutscenes)\n",
                       cutModeName);
            } else {
                /* the graceful no-op: the room renders without a cutscene
                 * (the Z key's own not-found contract) — exit 0          */
                LOG_WARN("cutscene-mode: %s not found (searched the raw path, "
                       "input/anim, input, the GLB dir) — running without "
                       "a cutscene\n", cutModeName);
                cutModeName = NULL;
            }
        }
    } else if (cutPath) {
        static char cutResolveBuf[600];  /* ditto — the resolved path feeds
                                          * the boot block below           */
        if (sh1_cutscene_name_resolve(cutResolveBuf, sizeof(cutResolveBuf),
                                     cutPath, g_cutGlbDir))
            cutPath = cutResolveBuf;
    }
    /* ---- W80: the DMS cutscene boot (--cutscene FILE.DMS) ----
     * The rip's camera/actor track (the sh1_assets/ANIM .DMS files) loaded by the
     * verbatim dms.c port (src/sh1_dms.c). Takes the camera precedence over
     * --cam/--fixcam (the same override path: playback_step refreshes the
     * override targets from Dms_CameraTargetsGet every tick); the engine's
     * own per-event-step rates are exposed as --cutscene-rate. The dump
     * mode writes the design doc §6 audit CSV and exits (the --cam-dump
     * practice — no render needed). */
    if ((cutDumpPath || cutLightDumpPath) && !cutPath) {
        LOG_ERR("--cutscene-dump/--cutscene-light-dump needs --cutscene "
                "FILE.DMS (the file IS the dump's subject)\n");
        scene_free(&sc);
        free(glbPathOwned);
        return 1;
    }
    if (cutPath) {
        if (!sh1_dms_load(&g_cutPlayer.dms, cutPath)) {
            scene_free(&sc);
            free(glbPathOwned);
            return 1;
        }
        if (cutDumpPath) {
            int ok = sh1_dms_dump_csv(&g_cutPlayer.dms, cutDumpPath);
            sh1_dms_free(&g_cutPlayer.dms);
            scene_free(&sc);
            free(glbPathOwned);
            return ok ? 0 : 1;
        }
        if (cutLightDumpPath) {
            /* W90b: the cutscene light-state audit (the --cutscene-dump
             * practice — write + exit, no render) */
            int ok = sh1_dms_light_dump_csv(&g_cutPlayer.dms, cutLightDumpPath);
            sh1_dms_free(&g_cutPlayer.dms);
            scene_free(&sc);
            free(glbPathOwned);
            return ok ? 0 : 1;
        }
        /* W95-P4b: the arm itself is factored into cutscene_arm_loaded()
         * (above, before live_action) — the boot block, --cutscene-mode,
         * the Z key and the browser Enter all arm through that ONE
         * sequence (the player init at --cutscene-rate, the letterbox +
         * fade-in of the map driver's case-0 form, the camera override).
         * The byte-identity vs --cutscene is the standing gate
         * tools/tests/cutscene_mode_test.py. */
        cutscene_arm_loaded(&ovr, cutRate, cutDynamics, cutPath);
    }
    /* W97: the cutscene's own ACTOR auto-load — a PoC-side HEURISTIC,
     * not the engine's own law (V46-V, per A2 M-3): the drivers'
     * Chara_Load casts are HARD-CODED per-map e_CharaIds — the opening's
     * Chara_Load(0, Chara_Cheryl, ...) at map0_s00_2.c:129 loads a chara
     * the DMS does not even name (OPEN.DMS's roster is just HERO, the
     * already-live player the driver never loads), and every other
     * driver is the same hard-coded form (map5_s02_2.c:535 Kaufmann,
     * map7_s02_2.c:523 Lisa, map3_s06_2.c:165 Dahlia). With no per-map
     * overlay port, the PoC loads the DMS's OWN named actors from the
     * staged chara corpus: glbs_chara/<NAME>.glb by the DIRECT name (the
     * DMS name IS the ILM stem for HERO), then through the ANM_DMS_NAMES
     * map (ALES -> GhostChildAlessa -> glbs_chara/TAR.glb, the HALLWAY
     * ghost child's own trio, W189; the corpus rosters spell Alessa
     * ARSI/ARIS and never use the AR stem itself).
     * DOCUMENTED LIMITATION: the opening's own Cheryl — hard-coded in the
     * driver, named by no corpus roster (CHRY/SRL appear in none of the
     * 44 staged files) — is not covered by this DMS-name heuristic; her
     * staged glbs_chara/SRL.glb stays reachable through explicit
     * --chara only. A name with no staged GLB (LIGH/L_IN/MSB... the
     * light/helper entries and the unripped charas) is a graceful no-op
     * with a note (the game's own unshipped chara class). Explicit
     * --chara wins: the user's cast is authoritative. */
    if (cutPath && anmCharaCount == 0 && g_cutPlayer.dms.buf) {
        char roster[16][5];
        int n = sh1_dms_chara_roster(&g_cutPlayer, roster, 16);
        /* B4-F16: dedupe the roster names FIRST — the engine's own
         * Dms_CharacterGetIdxByName resolves the FIRST match (dms.c:265-
         * 281) and the drivers load charas by ID; a hostile file with two
         * "HERO" rows must not double-load the actor. */
        for (int a = 0; a < n; a++)
            for (int b = a + 1; b < n; b++)
                if (!strcmp(roster[a], roster[b])) {
                    for (int m = b; m < n - 1; m++)
                        strcpy(roster[m], roster[m + 1]);
                    n--;
                    b--;
                }
        for (int a = 0; a < n && anmCharaCount < 6; a++) {
            /* B4-F18: probe the booted GLB's own dir too (every other
             * W97 search surface does — a user-staged HERO.glb beside
             * the room GLB must resolve) */
            const char *dirs[4] = { "glbs_chara", "input",
                                   g_cutGlbDir[0] ? g_cutGlbDir : NULL, NULL };
            char cand[600];
            int found = 0;
            /* V46-V (A1 F4): the DIRECT name first, then the
             * ANM_DMS_NAMES-mapped stem — the direct probe alone
             * silently skipped HALLWAY.DMS's "ALES" (the ghost child's
             * staged GLB is TAR.glb, W189 — and the corpus rosters
             * never use the TAR/AR/SRL/COC stems themselves) */
            const char *stem = sh1_anm_dms_glb_stem(roster[a]);
            const char *probe[3] = { roster[a], NULL, NULL };
            const char *via = roster[a];
            if (stem && strcmp(stem, roster[a]))
                probe[1] = stem;
            for (int t = 0; probe[t] && !found; t++)
                for (int d = 0; dirs[d] && !found; d++) {
                    snprintf(cand, sizeof(cand), "%s/%s.glb",
                             dirs[d], probe[t]);
                    FILE *f = fopen(cand, "rb");
                    if (f) { fclose(f); found = 1; via = probe[t]; }
                }
            if (found) {
                snprintf(anmCharaGlbs[anmCharaCount],
                         sizeof(anmCharaGlbs[0]), "%.511s", cand);
                /* B4-F9: never clobber an explicit --chara-count — the
                 * roster's own instance count applies only when the CLI
                 * did not set one (the -1 sentinel meant a boot with both
                 * --chara-count 4 and a DMS silently dropped to 1). */
                if (!anmCharaCountSet)
                    anmCharaCounts[anmCharaCount] = -1;
                anmCharaCount++;
                LOG_DBG("[cutscene] auto-actor %s -> %s (the DMS roster's "
                       "own chara load%s)%s\n", roster[a], cand,
                       strcmp(via, roster[a]) ? ", via the ANM_DMS_NAMES map"
                                             : "",
                       anmCharaCountSet ? " [--chara-count kept]" : "");
            } else if (strcmp(roster[a], "L_IN") && strcmp(roster[a], "LIGH")) {
                /* the light entries are EXPECTED (every lit cutscene has
                 * them); anything else is worth a note */
                if (stem)
                    LOG_WARN("[cutscene] actor %s: no staged chara GLB "
                           "(glbs_chara/%s.glb or the mapped stem %s.glb)"
                           " — skipped\n", roster[a], roster[a], stem);
                else
                    LOG_WARN("[cutscene] actor %s: no staged chara GLB "
                           "(glbs_chara/%s.glb) — skipped\n",
                           roster[a], roster[a]);
            }
        }
        /* ---- W130: THE LOAD-ROW STAGING (the "roster ∪ spawns" law) ----
         * The engine's Chara_Load/Chara_Spawn rows name charas the DMS
         * roster never names (NURSE1's Chara_Load(1, Chara_BloodyLisa) at
         * map7_s01_2.c:344 — the roster is HERO+LISA only; CAFE's
         * Chara_Load(0, Chara_AirScreamer) at map0_s01_events.c:427); the
         * engine registers those models for their LATER spawns (spawn.c:
         * 13-19 + draw.c:1124-1196), and the PoC stages the same GLBs so
         * the driver's own spawns render and sh1_anm_npc_rebind has its
         * TO chara (the W127/F10 re-bind was print-only in practice: the
         * TO chara was never staged). The staged-chara set: the roster's
         * resolved names (above) + this loop's additions. */
        {
            char staged[24][24];
            int nStaged = 0;
            for (int a = 0; a < n && nStaged < 24; a++) {
                const char *cn = sh1_anm_dms_chara_name(roster[a]);
                if (!cn) continue;
                int dup = 0;
                for (int k = 0; k < nStaged && !dup; k++)
                    if (!strcmp(staged[k], cn)) dup = 1;
                if (!dup) snprintf(staged[nStaged++], 24, "%s", cn);
            }
            char spawnCharas[24][24];
            int nSpawnCharas = sh1_dms_sem_spawn_charas(
                &g_cutPlayer, spawnCharas, 24);
            for (int s = 0; s < nSpawnCharas && anmCharaCount < 6; s++) {
                const char *cn = spawnCharas[s];
                int dup = 0;
                for (int k = 0; k < nStaged && !dup; k++)
                    if (!strcmp(staged[k], cn)) dup = 1;
                /* W135-A5: the STEM dedupe — a spawns2 charaId may be a
                 * SHARED-ILM alias row (Incubator on MAR.ILM,
                 * chara_file_infos.c:44; the roster staged the host
                 * primary "MonsterIncubator" already, the ANM_DMS_NAMES
                 * "MAR" row).  A name-only dup check double-staged the
                 * SAME host GLB (two registry entries, two render
                 * instances); the engine's model registry is PER-CHARAID
                 * with the sharers resolving the ONE registered model
                 * (draw.c:1124-1196 registeredCharaModels[]) — the stem
                 * compare is the port's own of that one-model law. */
                const char *cstem = sh1_anm_chara_glb_stem(cn);
                if (!dup && cstem)
                    for (int k = 0; k < nStaged && !dup; k++) {
                        const char *sk =
                            sh1_anm_chara_glb_stem(staged[k]);
                        if (sk && !strcmp(sk, cstem)) dup = 1;
                    }
                if (dup) continue;
                if (!cstem) {
                    LOG_WARN("[cutscene] load-row chara %s: no staged stem "
                           "(the ANM_CHARA_STEMS map) — skipped\n", cn);
                    continue;
                }
                const char *dirs2[4] = { "glbs_chara", "input",
                                        g_cutGlbDir[0] ? g_cutGlbDir : NULL,
                                        NULL };
                char cand2[600];
                int found2 = 0;
                for (int d = 0; dirs2[d] && !found2; d++) {
                    snprintf(cand2, sizeof(cand2), "%s/%s.glb",
                             dirs2[d], cstem);
                    FILE *f = fopen(cand2, "rb");
                    if (f) { fclose(f); found2 = 1; }
                }
                if (found2) {
                    snprintf(anmCharaGlbs[anmCharaCount],
                             sizeof(anmCharaGlbs[0]), "%.511s", cand2);
                    if (!anmCharaCountSet)
                        anmCharaCounts[anmCharaCount] = -1;
                    anmCharaCount++;
                    snprintf(staged[nStaged < 24 ? nStaged : 23], 24,
                             "%s", cn);
                    if (nStaged < 24) nStaged++;
                    LOG_DBG("[cutscene] load-row chara %s -> %s (the "
                           "driver's own Chara_Load/Chara_Spawn row — "
                           "spawn.c:13-19; the engine registers the model "
                           "for the later spawn, the PoC stages the GLB)\n",
                           cn, cand2);
                } else {
                    LOG_WARN("[cutscene] load-row chara %s: no staged GLB "
                           "(glbs_chara/%s.glb) — skipped\n", cn, cstem);
                }
            }
        }
    }
    /* ---- W94-F2: the ANM chara boot (--chara F.GLB ...) ----
     * The LAST scene merges of the boot: the per-instance skin slices
     * record sc.verts AFTER this (a later scene_merge would realloc it).
     * The actor TRS precedence, the engine's own: the DMS cutscene record
     * (name-paired, the drivers' Dms_CharacterTransformGet), else the
     * room's exec'd charaSpawns (npc_main.c:145-152), else --chara-pos
     * (an explicit --chara-pos/--chara-rot overrides both — the port's
     * standalone TRS clears dmsIdx/hasSpawn first);
     * the instance count defaults to the room's spawn census when the
     * cutscene has no record for the chara (the multi-Creeper proof). */
    if (anmCharaCount > 0) {
        for (int k = 0; k < anmCharaCount; k++) {
            /* the instance count: --chara-count, else the room's spawn
             * census for this charaId when the cutscene does not name it
             * (Game_NpcRoomInitSpawn's one-actor-per-live-slot placement,
             * npc_main.c:58-161), else 1 */
            int instances = anmCharaCountSet ? anmCharaCounts[0] : 1;
            if (!anmCharaCountSet && (!cutPath ||
                !sh1_chara_dms_pairs(&g_cutPlayer.dms, anmCharaGlbs[k]))) {
                int n = sh1_chara_spawn_census(
                    &sc, sh1_chara_probe_id(anmCharaGlbs[k]));
                if (n > 1) instances = n > 16 ? 16 : n;
            }
            /* the ANM: --chara-anm ("" = the bind pose), else the chara's
             * own file resolved inside sh1_chara_add (input/, the GLB dir) */
            const char *anmArg = anmCharaAnmSet ? anmCharaAnms[0] : NULL;
            int ci = sh1_chara_add(anmCharaGlbs[k], anmArg, &sc, instances);
            if (ci < 0) {
                scene_free(&sc);
                return 1;
            }
            if (anmKfSet)
                sh1_chara_set_kf_range(anmKfStart, anmKfEnd, anmKfRate);
            if (anmStatus >= 0)
                sh1_chara_set_statuses(anmStatus,
                                       anmStatusUpper >= 0 ? anmStatusUpper
                                                           : anmStatus);
        }
        /* the TRS sources, the engine's own precedence */
        if (cutPath)
            sh1_chara_bind_dms(&g_cutPlayer.dms);
        sh1_chara_bind_spawns(&sc);
        if (anmPosSet)
            sh1_chara_set_standalone_trs(anmPosX, anmPosY, anmPosZ,
                                         anmRotX, anmRotY, anmRotZ);
        if (anmDumpPath)
            sh1_anm_dump_open(anmDumpPath);
        if (charaVertDumpPath)
            sh1_anm_vert_dump_open(charaVertDumpPath);
        /* W134-A3: the finale's runtime animFileIdx swap/restore — the
         * func_800E94C0/94F4 debug twins, applied HERE (the instances are
         * live, before the first tick) through the public src/sh1_anm.h
         * API — the same surface the sh1_dms.c driver wires at the
         * finale's Chara_Load steps (map7_s03_3.c:8052-8067's
         * swap -> Fs_CharaAnimDataAlloc -> restore window; the engine's
         * four rows: EndingCybil->SBL_LAST, BloodyIncubator->BAR_LAST,
         * EndingKaufmann->KAU_LAST, Incubator->MAR_LAST). A reject is
         * the runtime's own loud print (the driver's row not staged / the
         * alias set not embedded in the GLB) — never fatal. */
        for (int k = 0; k < anmSwapCount; k++) {
            char row[72];
            memcpy(row, anmSwapRows[k], sizeof(row));   /* the parse-time
                                                         * validation guarantees the ':' */
            char *colon = strchr(row, ':');
            if (!colon) continue;
            *colon = 0;
            (void)sh1_anm_chara_anim_file_swap(row, colon + 1);
        }
        if (anmRestore)
            sh1_anm_chara_anim_file_restore();
        /* W179 (chara-transparency audit): the 2 MAP7_S02 chara-Init
         * sites — Dahlia_Init/Kaufmann_Init's `#ifdef MAP7_S02
         * WorldGfx_CharaModelTransparentSet(Chara_Dahlia/Kaufmann,
         * true)` (dahlia.c:458-460 / kaufmann.c:438-440), fired at the
         * chara spawn (the engine's first post-spawn update tick —
         * controlState None, dahlia.c:37-40 / kaufmann.c:25-35 +
         * spawn.c:107). Applied AFTER the chara adds so every staged
         * instance takes the flag; the driver-fn rows (LAST3/LAST4/
         * ENDAB/ENDBA) fire from the walk's own semantics. */
        if (cutPath)
            sh1_dms_chara_init_transparents(&g_cutPlayer);
        /* W134-A3: the Chara_Load debug twins (spawn.c:13-20's
         * Fs_CharaAnimDataAlloc read through the row's CURRENT cell) —
         * applied AFTER the swaps so a load inside the 94C0 window
         * bakes the swapped set exactly like the engine's
         * func_800E9260 case-4/5 flow (map7_s03_3.c:8052-8067), and
         * AFTER the restore so the port's synchronous restore (which
         * re-points the live instances) does not undo the load. The
         * same public API the sh1_dms.c driver wires at its
         * Chara_Load steps; the engine's own form re-binds the DMS
         * slot's spawned chara (sh1_dms.c:2496's twin). */
        for (int k = 0; k < anmRebindCount; k++) {
            char row[72];
            memcpy(row, anmRebindRows[k], sizeof(row));
            char *colon = strchr(row, ':');
            if (!colon) continue;
            *colon = 0;
            (void)sh1_anm_npc_rebind(row, colon + 1);
        }
        /* W134-A3: the SetState debug twins (the NPC branch of
         * Event_CharaAnimCmdExecute, events_util.c:97-113) — the
         * driver's own command, applied AFTER the loads so the write
         * resolves the row's own anim-info table and seeds
         * anim.time = Q12(row kfStart) on the CURRENT set (the fc48
         * law, model.h:129-136 — the RC-5 proof). The sh1_dms.c
         * driver's k_dmsNpcSetStateRows fire the same write at the
         * cutscene timer. */
        for (int k = 0; k < anmSetStateCount; k++) {
            char row[72];
            memcpy(row, anmSetStateRows[k], sizeof(row));
            char *colon = strchr(row, ':');
            if (!colon) continue;
            *colon = 0;
            sh1_anm_npc_set_status(row, atoi(colon + 1));
        }
        /* W135-A3: the WEAPON twin (GameFs_WeaponInfoUpdate,
         * player_control.c:8306-8468) — applied AFTER the chara adds
         * and the SetState twins so the --anm-status 57..75 write is
         * already on the instance when the arm lands (the engine's own
         * order: the gameplay equip arms the rows, the attack states
         * then resolve through them; the port's boot-time write is the
         * Model_AnimStatusSet status-only form either way). Each row
         * arms the weapon's 20 rows at slots 56..75 + reads its HB_WEP
         * file's raw keyframes into the FS_BUFFER_12 mirror (kf 568)
         * from the player chara GLB's own extras.chara.mapAnims (the
         * owner's GLB-alone law — no disk probe). A reject is the
         * runtime's own loud print, never fatal. */
        for (int k = 0; k < anmWeaponCount; k++) {
            char row[72];
            memcpy(row, anmWeaponRows[k], sizeof(row));
            (void)sh1_anm_player_weapon_load_glb(row);
        }
        /* W110 (the owner's embed law): every staged chara GLB's XA
         * VOICELINES register with the audio program — the WAV payload
         * rides in the chara's own GLB extras (the owner: "embed them
         * in the EXTRAs field of the character's GLB"), and the cutscene
         * events rows (the room GLB's audio.cutscenes[NAME].events[] —
         * the decomp-traced SD_Call sites) fire them at the engine's own
         * cutscene time.  The registration is payload-only here: the
         * timeline matching happens at the resolve (sfxId == sfxId). */
        for (int k = 0; k < anmCharaCount; k++)
            cutscene_xa_voices_register(anmCharaGlbs[k]);
        if (sh1_audio_cutscene_active())
            sh1_audio_cutscene_xa_resolve();
        /* W119: the BOOT-TIME player map-ANM load — GameFs_PlayerMapAnim
         * (player_control.c:8290-8304): the map's ANM is read into
         * FS_BUFFER_4 at EVERY map boot/overlay transition, BEFORE any
         * cutscene runs. The engine's cutscene ANM swap (NURSE1's
         * Fs_QueueStartRead(FILE_ANIM_HBM7_SLS_ANM, FS_BUFFER_4),
         * map7_s01_2.c:235) PARTIALLY overwrites that boot block — the
         * tail (kfs past the new file's end) is RETAINED, and NURSE1's
         * own states 51/72 (kfs 954-978) read the RETAINED HB_M7S01
         * bytes. Without this boot load the cutscene's 210-kf block
         * would be the ONLY block and those states would clamp at its
         * last kf (the wrong-pose class). The map's default ANM name
         * derives from the booted room's env.overlay ("MAP7_S01" ->
         * "HB_M7S01.ANM" — the FILE_ANIM_HB_M0S00_ANM + mapIdx law);
         * the bytes come from the PLAYER chara GLB's own
         * extras.chara.mapAnims[] embed (the owner's GLB-alone law). */
        if (sc.sh1x.envOverlay[0] &&
            strncmp(sc.sh1x.envOverlay, "MAP", 3) == 0 &&
            strlen(sc.sh1x.envOverlay) >= 8) {
            /* MAP7_S01 -> HB_M7S01.ANM: the overlay's map digit + the
             * sub-stage, the FILE_ANIM_HB_M0S00_ANM + mapIdx naming law
             * (the underscore between the digit and S## drops). */
            char sub[16];
            int j = 0;
            for (const char *p = sc.sh1x.envOverlay + 3;
                 *p && j < 15; p++)
                if (*p != '_') sub[j++] = *p;
            sub[j] = 0;
            char mapAnm[32];
            snprintf(mapAnm, sizeof(mapAnm), "HB_M%s.ANM", sub);
            sh1_anm_player_map_load_glb(mapAnm, 676);
        }
    }
    LOG_INFO("GLB %s: %d draw items, %d verts, %d indices, %d textures, bounds "
           "(%.1f..%.1f, %.1f..%.1f, %.1f..%.1f) diag %.2f m\n",
           glbPath, sc.itemCount, sc.vertCount, sc.idxCount, sc.texCount,
           sc.bounds.bmin.x, sc.bounds.bmax.x, sc.bounds.bmin.y, sc.bounds.bmax.y,
           sc.bounds.bmin.z, sc.bounds.bmax.z, sc.bounds.diag);

    /* ---- load the camdat camera track ---- */
    Camdat cd;
    if (!camdat_load(&cd, camdatPath, glbPath)) {
        LOG_ERR("camdat %s: no usable track\n", camdatPath);
        free(glbPathOwned);    /* W72: the owned GLB path */
        return 1;
    }
    /* v33.8 / W114-AU1 (demanded again): the auto-discovered camdat's MODEL
     * LAW. The MATCHED model (exactly the booted GLB) is AUTHORED for this
     * room — its env applies like a --camdat run (v33.8; the v33 camdatAuto
     * guard dates from the forced-THR-default boot, where the camdat's env
     * could not match the street) and its track flies. --no-camdat-env
     * keeps the env off, the track still flies (W59's track-only contract —
     * the launcher's plain-default; the user still selects other envs
     * live). A NON-matching model → the camdat is REFUSED ENTIRELY (never
     * fly a camera track authored for another world), then the W114-AU1 fix
     * order: (a) cutscene mode — the DMS camera track owns the view; (b)
     * the GLB's own SH1X.cameras — boot fixcam 0 (the room's own first
     * camera); (c) neither — a LOUD actionable message + the best-effort
     * static view (the room from its map center — NOT a black void, NOT
     * the wrong world).
     * The engine's own camera law (the decomp citations):
     *   - the camera data belongs to the BOOTED map overlay — vcInitCamera
     *     hands the camera system the room's OWN table (vcInitVCSystem(
     *     map_overlay_ptr->cameraPaths), decomp src/bodyprog/view/vc_util.c
     *     :25) and every map header embeds its own per-map table
     *     (`.cameraPaths = { #include "camera_paths.h" }`, decomp
     *     src/maps/map7_s01/header.c:189-190 — the 43-table census). No
     *     engine path flies ANOTHER room's camera data in this room.
     *   - the cutscene camera ownership: the drivers' form
     *     Dms_CameraTargetsGet(&g_Cutscene_CameraPositionTarget, ...) +
     *     vcUserCamTarget(&g_Cutscene_CameraPositionTarget, NULL, true)
     *     (decomp src/maps/map5_s03/map5_s03_2.c:594-595) —
     *     vcUserCamTarget sets VC_USER_CAM_F (decomp src/bodyprog/view/
     *     vc_main.c:200-203) and vcExecCamera then SKIPS the auto renewal
     *     (decomp vc_main.c:337-340 `if (!(vcWork.flags & VC_USER_CAM_F))
     *     vcAutoRenewalCamTgtPos(...)`) — the cutscene's user target owns
     *     the camera for the whole cutscene.                                */
    int camdatRefused = 0;    /* W114-AU1: the wrong-world refusal armed */
    if (camdatAuto) {
        const char *mb = strrchr(cd.modelFile, '/');
        #ifdef _WIN32
        { const char *bs = strrchr(cd.modelFile, '\\'); if (bs && (!mb || bs > mb)) mb = bs; }
        #endif
        mb = mb ? mb + 1 : cd.modelFile;
        const char *gb = strrchr(glbPath, '/');
        #ifdef _WIN32
        { const char *bs2 = strrchr(glbPath, '\\'); if (bs2 && (!gb || bs2 > gb)) gb = bs2; }
        #endif
        gb = gb ? gb + 1 : glbPath;
        const int camdatMatch = (mb[0] != '\0' && !strcmp(mb, gb));
        if (camdatMatch && !camdatEnvOff)
            camdatAuto = 0;      /* matched: the env applies (v33.8) */
        if (!camdatMatch) {
            /* W114-AU1 (the owner's own boot log trap, demanded again): the
             * auto camdat is authored for ANOTHER room — REFUSED entirely.
             * camdat_refuse replaces the loaded wrong-world model with ONE
             * synthetic FIXED track holding the best-effort fallback view,
             * so no authored per-track data (the v50 fixCam, the W89-f
             * lensFlare, the v31 weatherTarget, the --vcam Harry boot pose)
             * and no model-level block (the v2 env, the legacy flags, the
             * T7 light) from the other world reaches any consumer. */
            camdatRefused = 1;
            const Sh1x *sx = &sc.sh1x;
            /* the best-effort static view — the room FROM its map center:
             * the eye at the map center at the engine's own camera height
             * over the floor plane (HEIGHT Q12(1.7), the vcSetCameraUseWarp
             * camera-height constant, decomp vc_util.c:35-36), looking
             * along the room's LONG axis at the far wall's center, at the
             * PS1-exact game fov 53.1301 (2*atan(112/224)). A PoC-side
             * best-effort (the engine has no such path — a room with no
             * camera table entry has no camera to boot; the guarantee is
             * the PoC's own: the room visible, never the wrong world,
             * never a void). */
            v3 ctr = v3_scale(v3_add(sc.bounds.bmin, sc.bounds.bmax), 0.5f);
            float spanX = sc.bounds.bmax.x - sc.bounds.bmin.x;
            float spanZ = sc.bounds.bmax.z - sc.bounds.bmin.z;
            v3 eye = { ctr.x, sc.bounds.bmin.y + 1.7f, ctr.z };
            v3 tgt = (spanX >= spanZ)
                ? (v3){ sc.bounds.bmax.x, sc.bounds.bmin.y + 1.2f, ctr.z }
                : (v3){ ctr.x, sc.bounds.bmin.y + 1.2f, sc.bounds.bmax.z };
            camdat_refuse(&cd, eye, tgt, 53.1301f);
            if (ovr.cut) {
                /* (a) cutscene mode (--cutscene/--cutscene-mode): the DMS
                 * camera track owns the view. The armed override
                 * (cutscene_arm_loaded set ovr->useFixed=1 + ovr->cut)
                 * refreshes eye/target/fovDeg from Dms_CameraTargetsGet
                 * every tick (playback_step's W80 branch), so the refused
                 * placeholder can NEVER fight the cutscene camera — the
                 * same law as the engine's VC_USER_CAM_F. */
                LOG_WARN("note: camdat authored for %s, not %s — REFUSED (a track authored for another world is never flown); the CUTSCENE camera owns the view\n", mb, gb);
                if (g_verbose)
                LOG_DBG("  (the driver's Dms_CameraTargetsGet -> vcUserCamTarget form, map5_s03_2.c:594-595; "
                       "VC_USER_CAM_F: vcExecCamera skips the auto renewal, vc_main.c:337-340)\n");
            } else if (sx->camFixCount > 0 && fixCamIdx < 0 && !vcamOn &&
                       !ovr.useFixed) {
                /* (b) the GLB's own SH1X.cameras: boot fixcam 0 — the
                 * room's own first camera (the game boots a camera from the
                 * BOOTED room's own table, never another room's data). */
                const Sh1xCam *fc = &sx->camFixed[0];
                ovr.useFixed = 1;
                ovr.eye.x = fc->eye[0];   ovr.eye.y = fc->eye[1];
                ovr.eye.z = fc->eye[2];
                ovr.target.x = fc->watch[0]; ovr.target.y = fc->watch[1];
                ovr.target.z = fc->watch[2];
                ovr.fovDeg = fc->fovDeg;
                fixcamLensFlare = fc->lensFlareIdx; /* W76: the zone's flare */
                LOG_WARN("WARNING: camdat authored for %s, not %s — REFUSED: the camera track is NOT flown (the booted room's own camera table owns the view)\n", mb, gb);
                if (g_verbose)
                LOG_DBG("  (vcInitCamera -> vcInitVCSystem(map_overlay_ptr->cameraPaths), vc_util.c:25)\n");
                LOG_INFO("auto-fixcam: booting the room's own camera 0 "
                       "(eye %.3f,%.3f,%.3f watch %.3f,%.3f,%.3f fov %.4f)%s"
                       " — pass --camdat FILE to fly a proper track, or "
                       "--fixcam N to pick another room camera\n",
                       fc->eye[0], fc->eye[1], fc->eye[2],
                       fc->watch[0], fc->watch[1], fc->watch[2], fc->fovDeg,
                       fc->isolated ? " [isolated zone]" : "");
            } else if (!vcamOn && !ovr.useFixed) {
                /* (c) neither: a LOUD actionable message + the best-effort
                 * static view (the room from its map center). */
                ovr.useFixed = 1;
                ovr.eye = eye;
                ovr.target = tgt;
                ovr.fovDeg = 53.1301f;
                LOG_WARN("WARNING: camdat authored for %s, not %s — REFUSED: the camera track is NOT flown (the booted room's own camera table owns the view); this GLB has %d room camera(s)\n", mb, gb, sx->camFixCount);
                if (g_verbose)
                LOG_DBG("  (vcInitCamera -> vcInitVCSystem(map_overlay_ptr->cameraPaths), vc_util.c:25)\n");
                LOG_INFO("fallback view: the room's map center (eye %.3f,%.3f,%.3f watch %.3f,%.3f,%.3f fov 53.1301) — pass --camdat FILE, --fixcam N or --input DIR for a real camera\n",
                       eye.x, eye.y, eye.z, tgt.x, tgt.y, tgt.z);
            } else {
                /* the user's own camera intent stands (--vcam: the game
                 * road-camera runtime; --cam/--fixcam: the fixed override
                 * booted above) — the refusal is the whole story. */
                LOG_WARN("WARNING: camdat authored for %s, not %s — REFUSED: the camera track is NOT flown; your %s camera owns the view\n", mb, gb,
                       vcamOn ? "--vcam" : "--cam/--fixcam");
            }
        }
    }
    /* W73 (audit F1): mirror the boot-path camdat rules for the live
     * scene-switch / "camdat" property paths (run_window_lively). The
     * statics live inside the LIVELY_PLAYER seam — guard the writes so
     * the plain (non-Lively) build stays byte-identical to the PoC TU. */
#ifdef LIVELY_PLAYER
    g_lp_camdat_env_off = camdatEnvOff;
    g_lp_camdat_auto = camdatAuto;
#endif
    /* W72: glbPath's last use was the camdatAuto match above "
     * (glbPathOwned's single free point) */
    free(glbPathOwned);
    if (trackSel >= 0) {                 /* --track N (like the editor's
                                          * track selection / play button) */
        if (trackSel >= cd.trackCount) {
            LOG_ERR("--track %d: only %d track(s) in camdat\n",
                    trackSel, cd.trackCount);
            return 1;   /* W72: the owned path was already freed above */
        }
        cd.activeTrack = trackSel;
    }
    /* v50 (W70): resolve the per-track fixCam references against the
     * booted GLB's SH1X.cameras.fixedAngles (before any track is used;
     * invalid references are warned + left as authored). */
    camdat_resolve_fixcams(&cd, &sc.sh1x);
    const CamTrack *track = &cd.tracks[cd.activeTrack];
    /* ---- W82 (camsys): --vcam boot — the per-tick camera runtime ----
     * The road table is the booted GLB's SH1X.cameras.zones (the decomp
     * camera_paths records, sh1_scene.c -> VcRoadData); Harry boots at the
     * static --vcam-harry spot or at the camdat track's t=--t pose, and
     * the runtime applies the map-load warp (vcSetCameraUseWarp: 1.5 m
     * behind Harry, feet - 1.7). It takes the camera precedence over
     * --cam/--fixcam/--cutscene: the fixed override path would otherwise
     * pin every consumer to the static eye.                            */
    int lensFlareFollowRoad = 0;
    int lensFlareFollowZone = 0;        /* W94-E: the zone-driven default —
                                         * nothing authored a flare -> the
                                         * per-tick zone read owns it      */
    if (vcamOn) {
        Sh1Vcam *V = vcam_global();
        if (!sc.sh1x.hasCameras || !sc.sh1x.camZones || sc.sh1x.camZoneParsed <= 1) {
            LOG_ERR("--vcam: this GLB has no SH1X.cameras.zones table "
                    "(pre-v50 GLB? re-rip or refresh with tools/glbs_extras_refresh.py "
                    "--w70-cams)\n");
            scene_free(&sc);
            camdat_free(&cd);
            return 1;
        }
        v3 harry, fwd;
        int useRail = 0;
        if (doorRailOn) {
            /* W84: the room event's setCameraRail -> SysFlag_SetCameraRail ->
             * vcSetCameraUseWarp's third argument. Harry's door pose is the
             * event's DESTINATION map point (Game_PlayerMapPositionSet,
             * player_pos_update.c:11-40): mapPoints[eventParam].positionX/Z
             * (q19_12, the decomp frame -> glTF (x, -z)), the heading
             * Q12_ANGLE_FROM_Q8(triggerParam0), +0.4 m along it when
             * triggerParam1 >= 2, the feet on the floor (Game_PlayerHeightUpdate). */
            const Sh1xMapData *md = sc.sh1x.mapData.hasMapData ? &sc.sh1x.mapData : NULL;
            int nRail = 0, pick = -1, nInRoom = 0;
            /* the overlay tables span the whole district (MAP1_S02: 102 map
             * points), the GLB is one room (plus its mapLink neighbors): the
             * index counts the rail events whose DESTINATION point lies in
             * the booted scene first — the room's own doors — and falls back
             * to the whole table (said below) when none does.                 */
            int inRoom[SH1X_MAX_MAP_EVENTS];
            if (md) {
                for (int k = 0; k < md->nEvents; k++) {
                    inRoom[k] = 0;
                    if (!(md->events[k].w8 & (1u << 24))) continue;   /* setCameraRail:1 @8+24 */
                    unsigned pIdx = (md->events[k].w8 >> 5) & 0xFF;
                    if (pIdx < (unsigned)md->nPoints) {
                        float x = (float)md->points[pIdx].x / 4096.0f, z = -(float)md->points[pIdx].z / 4096.0f;
                        if (x >= sc.bounds.bmin.x - 1.0f && x <= sc.bounds.bmax.x + 1.0f &&
                            z >= sc.bounds.bmin.z - 1.0f && z <= sc.bounds.bmax.z + 1.0f) { inRoom[k] = 1; nInRoom++; }
                    }
                    nRail++;
                }
                for (int k = 0, n = 0; k < md->nEvents && pick < 0; k++) {
                    if (!(md->events[k].w8 & (1u << 24))) continue;
                    if (nInRoom > 0 ? inRoom[k] : 1) { if (n == doorRailIdx) pick = k; n++; }
                }
            }
            if (md && pick >= 0) {
                unsigned pointIdx = (md->events[pick].w8 >> 5) & 0xFF;   /* eventParam:8 @8+5 -> mapPoints[] */
                if (pointIdx < (unsigned)md->nPoints) {
                    const Sh1xMapPoint *mp = &md->points[pointIdx];
                    /* the packed @4 word: triggerParam0:8 @+16 (the q0_8 heading),
                     * triggerParam1:8 @+24 (>= 2: the +0.4 m step on)              */
                    int tp0 = (int)(signed char)((mp->packed4 >> 16) & 0xFF);
                    int tp1 = (int)((mp->packed4 >> 24) & 0xFF);
                    int angQ12 = VC_Q12_ANGLE_FROM_Q8(tp0);   /* the sh1_vcam.c macro: (s8) << 4 */
                    float dx = (float)sin(angQ12 * 6.283185307179586 / 4096.0);
                    float dz = (float)cos(angQ12 * 6.283185307179586 / 4096.0);
                    float x = (float)mp->x / 4096.0f, z = -(float)mp->z / 4096.0f;
                    if (tp1 >= 2) { x += 0.4f * dx; z -= 0.4f * dz; }
                    float y = sh1x_mapdata_floor_at(&sc, x, z);
                    vcamHarry = (v3){x, y, z};
                    vcamFace  = (v3){x + dx, y, z - dz};
                    vcamHarrySet = 1; vcamFaceSet = 1;
                    LOG_INFO("vcam door-rail: mapEvent[%d] (of %d setCameraRail) -> mapPoints[%u] "
                           "(%.3f,%.3f) heading %d (Q8 %.1f deg) triggerParam1=%d: Harry (%.3f,%.3f,%.3f)%s\n",
                           pick, nRail, pointIdx, (float)mp->x / 4096.0f, (float)mp->z / 4096.0f,
                           tp0, tp0 * 360.0f / 256.0f, tp1, vcamHarry.x, vcamHarry.y, vcamHarry.z,
                           tp1 >= 2 ? " +0.4 m on" : "");
                } else {
                    LOG_ERR("--door-rail %d: mapEvent[%d]'s eventParam %u is outside the %d mapPoints — "
                            "the --vcam-harry / track pose is used\n", doorRailIdx, pick, pointIdx, md->nPoints);
                }
            } else if (md) {
                LOG_ERR("--door-rail %d: this GLB's mapData has %d setCameraRail event(s) — "
                        "the --vcam-harry / track pose is the test pose\n", doorRailIdx, nRail);
            } else {
                LOG_ERR("--door-rail: this GLB has no SH1X.mapData — the --vcam-harry / track "
                        "pose is the (documented) test pose\n");
            }
            useRail = 1;
        }
        if (sc.sh1x.mapData.hasMapData)
            vcam_set_map_type(sc.sh1x.mapData.mapType, sc.sh1x.mapData.overlay);
        if (vcamHarrySet) {
            harry = vcamHarry;
            if (vcamFaceSet) {
                v3 d = v3_sub(vcamFace, vcamHarry); d.y = 0.0f;
                fwd = v3_len(d) > 1e-9f ? v3_norm(d) : (v3){0.0f, 0.0f, -1.0f};
            } else {
                fwd = (v3){0.0f, 0.0f, -1.0f};
            }
        } else {
            TrackEv ev = camtrack_eval(track, tStart);
            harry = ev.pos;
            if (ev.hasLookAt) {
                v3 d = v3_sub(ev.lookAt, ev.pos); d.y = 0.0f;
                fwd = v3_len(d) > 1e-9f ? v3_norm(d) : (v3){0.0f, 0.0f, -1.0f};
            } else {
                double y = ev.yaw * CAM_DEG;
                /* V45 F1 twin: camdat yawDeg forward = (-sin, 0, -cos)
                 * (three.js YXZ) — the +sin twin site was X-mirrored. */
                fwd = (v3){(float)-sin(y), 0.0f, (float)-cos(y)};
            }
        }
        vcam_boot(V, sc.sh1x.camZones, &harry, &fwd, useRail);
        V->hasStatic = vcamHarrySet;
        V->harryGlb = vcamHarry;
        V->faceGlb = vcamFace;
        V->hasFace = vcamFaceSet;
        V->roadCount = sc.sh1x.camZoneParsed - 1;
        /* W84: the look button schedule + the rail walk */
        V->viewHeld         = farWatchHeld;
        V->viewHeldFromTick = farWatchOn ? (int)(farWatchAt * 30.0 + 0.5) : 0;
        V->doorRailWalk     = doorRailWalkMps;
        /* W130: the scripted walk (--vcam-walk V) — Harry walks straight on
         * from the boot pose at V m/s along the boot facing (fwd above —
         * the --vcam-face bearing or the -Z default), the engine's own
         * per-tick position integration WITHOUT the through-door rail.  */
        V->walkMps = vcamWalkMps;
        V->walkFwd = fwd;
        /* W130: the per-tick trace (--vcam-trace FILE) */
        if (vcamTracePath[0])
            vcam_trace_open(V, vcamTracePath);
        /* W103-A: the forced far chara (the debug proof of the enemy branch).
         * With --chara staged instances the scan keys off those too — the
         * forced one is the no-chara-GLB proof path                          */
        if (farCharaSet)
            vcam_set_far_chara((float)farCharaX, (float)farCharaY, (float)farCharaZ);
        if (ovr.useFixed || ovr.cut)
            LOG_INFO("note: --vcam overrides --cam/--fixcam/--cutscene (the per-tick "
                   "game camera renders)\n");
        ovr.useFixed = 0;
        ovr.cut = NULL;
        LOG_INFO("vcam: %d camera zones (%s), Harry %s (%.3f,%.3f,%.3f) facing (%.3f,%.3f)%s%s%s%s\n",
               V->roadCount, sc.sh1x.hasCameras ? "SH1X.cameras.zones" : "-",
               vcamHarrySet ? "static" : "on the camdat track",
               harry.x, harry.y, harry.z, fwd.x, fwd.z,
               useRail ? ", the through-door rail ARMED" : "",
               farWatchOn ? (farWatchHeld ? (farWatchAt > 0.0 ? ", the look button held from the press time" : ", the look button HELD") :
                                         ", the look button released") : "",
               farCharaSet ? ", a forced far chara in the enemy scan" : "",
               doorRailWalkMps ? ", walking on from the door" : "");
    }
    /* v13: report the v2 env object when present.
     * W114-AU1: a REFUSED camdat reports the refusal instead — the wrong
     * world's model/flags/env never print as if they were live (the refusal
     * note above already said what was refused and why; the track report
     * below then names the placeholder honestly). */
    if (camdatRefused) {
        LOG_WARN("camdat %s: REFUSED (model %s is not this GLB) — the refusal "
               "placeholder track holds the fallback view\n",
               camdatPath, cd.modelFile);
    } else if (cd.hasEnv) {
        LOG_INFO("camdat %s: model %s (fogon=%d nighton=%d flashlighton=%d)\n"
               "  v2 env: pair {%d,%d} weatherTarget %d bootWeather %d lensFlare %d "
               "flashlight %d psx %d dither %d particles %d engine %d animsDemo %d\n",
               camdatPath, cd.modelFile, cd.fogon, cd.nighton, cd.flashlighton,
               cd.envPair0, cd.envPair1,
               cd.envWeatherTarget, cd.envBootWeather, cd.envLensFlare,
               cd.envFlashlightOn, cd.envPsxWobble, cd.envDither,
               cd.envParticles, cd.envEngine, cd.envAnimsDemo);
    } else {
        LOG_INFO("camdat %s: model %s (fogon=%d nighton=%d flashlighton=%d), ",
               camdatPath, cd.modelFile, cd.fogon, cd.nighton, cd.flashlighton);
    }
    LOG_INFO("track %d '%s' (%s, look %s, %s, fov %.0f",
           cd.activeTrack, track->name, camtrack_type_name(track->type),
           camtrack_look_name(track->lookMode),
           track->loopMode == LOOP_PINGPONG ? "pingPong" : track->loopMode == LOOP_LOOP ? "loop" : "once",
           track->fovDeg);
    if (track->type == TRK_LINE || track->type == TRK_CURVE ||
        track->type == TRK_POLYLINE || track->type == TRK_ZIGZAG)
        LOG_INFO(", speed %.4f m/s)\n", track->speedMS);
    else if (track->type == TRK_CIRCLE || track->type == TRK_SPIRAL ||
             track->type == TRK_FIGURE8)
        LOG_INFO(", speed %.4f deg/s)\n", track->speedDegS);
    else
        LOG_INFO(")\n");
    /* W89-f: the track's own lens flare tier slot — the authored value
     * (0..5) or the inheritance marker, printed next to the RESOLVED
     * ladder verdict in the engine env print below (:4189's
     * `lensFlare=%d`, A.env.lensFlareType — the audit doc's "the engine
     * print reports the resolved flare"). */
    LOG_DBG("  track lensFlare: %d%s\n", track->lensFlare,
           track->lensFlare >= 0 ? " (authored per-track)" : " (inherit)");
    LOG_DBG("camera: camtrack.html reference — evalTrack + turn filter "
           "(160 deg/s slerp, snap on seek/jump/pause), t wraps at %.4f s\n",
           camtrack_cycle_duration(track));

    /* ---- v13: fold the camdat v2 env object into the boot knobs --------
     * Priority: CLI flags > camdat env (the v2 editor's authoritative saved
     * selection — the World & Weather panel) > camdat legacy flags
     * (fogon/nighton/flashlighton) > engine defaults — the precedence the
     * editor itself documents (URL/CLI params override the saved env).
     * Every fold applies ONLY where the corresponding CLI flag was silent.
     * NOTE: the env pair / env flashlight / env engine resolve later, at
     * their consumption points (the boot block below).                       */
    /* ---- v31 (audit D-2): the PER-TRACK weatherTarget of the ACTIVE track
     * — the editor writes tracks[].weatherTarget (trackToJSON
     * camtrack.html:5536-5540); the engine never parsed it. Priority: the
     * CLI --weather-target > the ACTIVE TRACK's weatherTarget (more
     * specific than the model env — the track is what becomes live) >
     * the model-level env.weatherTarget. The value boots the SAME
     * sharedFunc_800D0B18 512-tick sine cross-fade (resolved below).   */
    /* W74-a2 (F1): --no-camdat-env = the camera TRACK ONLY — the v31
     * per-track weatherTarget also boots a weather change (the D0B18
     * 512-tick cross-fade away from the room's own SH1X.env default),
     * so the same auto/envOff gates apply (a NON-matching auto camdat's
     * track is not authored for this room either). */
    if (bootWeatherTarget < 0 && track->weatherTarget >= 0 &&
        !camdatAuto && !camdatEnvOff)
        bootWeatherTarget = track->weatherTarget;
    /* W89-f (the §6.3 item 2 spec): the PER-TRACK LENS FLARE of the ACTIVE
     * track (tracks[].lensFlare, parsed sh1_camdat.c camdat_load_track —
     * the clamp mirrors the env-level parse :553-557). Before this, an
     * author could only get a per-track flare through the IMPLICIT fixCam
     * inheritance (PR#328, the tier below at :3513-3515); now an authored
     * 0..5 on the track wins over that inheritance. TIER LADDER, highest
     * first (every fold below keeps the `lensFlareType < 0` guard, so a
     * higher tier already resolved blocks every lower one):
     *   1. the CLI --lensflare N (parsed :1847; V41 E-10 — URL/CLI params
     *      override the saved env, the editor's own documented precedence)
     *   2. THIS fold: the ACTIVE track's authored lensFlare (more
     *      specific than the model env — the track is what becomes live;
     *      the same slot/rule as the v31 weatherTarget above). Absent
     *      (-1) leaves the ladder open for the tiers below.
     *   3. the model env lensFlare (:3520 — cd.envLensFlare, folded only
     *      when this fold left lensFlareType < 0)
     *   4. the PR#328 fixCam inheritance tier (:3553-3561 — the ACTIVE
     *      track's resolved fixCam carrying its room camera's own flare,
     *      or the --fixcam boot flare :3163) — deliberately BELOW every
     *      authored tier (its own comment at :3556-3560: "below the CLI
     *      and the camdat's authored env flare"), and OUTSIDE the
     *      camdat-env gates so --no-camdat-env keeps the game camera's
     *      own flare
     *   5. the --vcam per-frame road read (:3566-3568, Vc_LensFlareTypeGet)
     *   6. W94-E: the ZONE-DRIVEN DEFAULT — the per-tick zone read for the
     *      DEFAULT playback (the armed follow below: no --vcam, nothing
     *      authored, the booted GLB has a SH1X.cameras.zones table —
     *      vcam_zone_flare_follow at the playback subject, the same
     *      Vc_LensFlareTypeGet chain the game runs at the character every
     *      frame, WorldEnv_Update effects.c:477; zones with Default
     *      resolve 0 == the old default, no-zone -> the null road Custom)
     *   7. the engine default 0 (Default = ambient-only, :3573)
     * The per-track fold rides the SAME auto/envOff gates as the v31
     * weatherTarget above (W74-a2 F1): the flare is authored env content
     * — a NON-matching auto camdat's track is not authored for this room,
     * and --no-camdat-env (the room-original boot) suppresses it while
     * the UNGATED game-truth tier 4 still carries the camera's flare. */
    if (lensFlareType < 0 && track->lensFlare >= 0 &&
        !camdatAuto && !camdatEnvOff)
        lensFlareType = track->lensFlare;
    if (cd.hasEnv && !camdatAuto && !camdatEnvOff) {
        if (psxForced < 0 && cd.envPsxWobble >= 0) {
            opts.ps1 = cd.envPsxWobble ? 1 : 0;          /* 0 = --modern    */
            opts.linear = cd.envPsxWobble ? 0 : 1;
            /* W80-c: the env psxWobble bit carries the same full-pipeline
             * meaning as --ps1/--modern — the GTE fixed-point transform
             * rides opts.ps1 with the raster, so nothing else to steer. */
        }
        if (ditherForced < 0 && cd.envDither >= 0)
            dither = cd.envDither;
        if (snowForced < 0 && cd.envParticles >= 0)
            snowEnabled = cd.envParticles;               /* 0 = --nosnow    */
        /* V41 audit (E-10): the old `lensFlareType == 0` guard made an
         * explicit `--lensflare 0` indistinguishable from CLI-silent, so
         * an authored camdat env always won — contradicting the documented
         * precedence above. -1 is the CLI-silent sentinel now (the
         * psxForced/ditherForced/... house style); 0 is a legal explicit
         * value that must override the camdat.                          */
        if (lensFlareType < 0 && cd.envLensFlare >= 0)
            lensFlareType = cd.envLensFlare;

        if (bootWeatherTarget < 0 && cd.envWeatherTarget >= 0)
            bootWeatherTarget = cd.envWeatherTarget;     /* resolved below  */
        /* v34: the camdat env animsDemo boolean NO LONGER gates playback.
         * The user's rule (S21): the GLB EXTRAs field is the AUTHORITY —
         * "the Whole point of adding to the EXTRAs field is so compatible
         * players can recognise it and playback animations". The editor
         * serializes animsDemo:false as a checkbox default, which silently
         * killed every animation in the PoC/wallpaper while the camtrack
         * editor's own preview kept playing (the v33 regression the user
         * tested). NEW rule: the default is ON (v33); ONLY the explicit CLI
         * flags --anims-demo/--no-anims (g_animsForced) opt out/in; a camdat
         * envAnimsDemo value is IGNORED (parsed for compatibility, never
         * folded). The schema doc + editor stop emitting the field. */
    }
    /* W87-V2 (the camtrack audit's REAL-BUT-UNFIXED-2): the camdat ACTIVE
     * track's RESOLVED fixCam boots the SAME GLB room camera --fixcam
     * boots, so it must carry that camera's own flare into the SAME W76
     * tier — the game reads the flare from the active road camera
     * (Vc_LensFlareTypeGet: `return vcWork.cur_near_road.road_p->
     * lens_flare;` vc_main.c:107-110; the 4-bit e_LensFlareType field,
     * structs.h:61). Pre-fix the resolve path (camdat_resolve_fixcams)
     * wrote only position/aim/fovDeg, so the camdat consumer of camera N
     * booted the Default flare (ambient-only) while --fixcam N booted the
     * camera's own preset — HP0101 zone 13 (Preset2): --fixcam 0 ->
     * spotInt 2457 vs camdat fixCam:0 -> spotInt 0. Only when the camera
     * actually boots FROM the track: no --fixcam (the CLI's chosen camera
     * already set its flare above) and no --vcam (the per-frame road read
     * owns the flare there, the tier below). Authored tiers keep their
     * precedence: the CLI --lensflare, the W89-f per-track lensFlare fold
     * (:3499-3501) and the camdat env lensFlare all land ABOVE this
     * (lensFlareType >= 0 blocks it).                      */
    if (fixcamLensFlare < 0 && !vcamOn && track->fixCam >= 0 &&
        track->fixCam < sc.sh1x.camFixCount)
        fixcamLensFlare = sc.sh1x.camFixed[track->fixCam].lensFlareIdx;
    /* W76: the --fixcam camera's own per-zone flare (the game reads it
     * from the active road, vc_main.c:108-111) — below the CLI, the W89-f
     * per-track lensFlare and the camdat's authored env flare, above the
     * engine default 0. Outside the camdat-env block so --no-camdat-env
     * (the room-original boot) still carries the game camera's flare. */
    if (lensFlareType < 0 && fixcamLensFlare >= 0)
        lensFlareType = fixcamLensFlare;
    /* W82 (camsys): with --vcam the game's own per-frame road read
     * (Vc_LensFlareTypeGet) owns the flare when nothing authored one —
     * the same tier as the --fixcam boot flare, re-read every tick.     */
    if (lensFlareType < 0 && vcamOn) {
        lensFlareFollowRoad = 1;
        lensFlareType = 0;             /* the boot value until the first tick */
    }
    /* W94-E (the W93 queue item 3 / W93-I — the unconsumed per-zone lens
     * flare): the ZONE-DRIVEN DEFAULT. Neither the CLI nor the camdat nor
     * a booted game camera authored a flare, and --vcam's own road read
     * is off: the engine follows the zone under the playback subject (the
     * authored camera) every tick — the verbatim zone resolve the game
     * runs at the character position (Vc_LensFlareTypeGet's
     * vcSetNearRoadAryByCharaPos + vcSetCurNearRoadInVC_WORK chain,
     * vc_main.c:965-1046 / 1066-1185), re-read per tick on a scratch
     * workspace (vcam_zone_flare_follow, sh1_vcam.c). The tier sits in
     * the SAME slot as the --vcam road read (below every authored tier
     * and below the fixcam boot flare, above the engine default 0): the
     * game re-reads the zone every frame (WorldEnv_Update effects.c:477),
     * so the derived default CHANGES WITH THE ZONE, exactly the retail
     * behavior the static boot tiers can't express. Zones with
     * LensFlareType_Default resolve 0 == the old default, so rooms whose
     * zones carry no flare render byte-identical.                       */
    if (lensFlareType < 0 && !vcamOn &&
        sc.sh1x.hasCameras && sc.sh1x.camZones && sc.sh1x.camZoneParsed > 1) {
        lensFlareFollowZone = 1;
        lensFlareType = 0;             /* the boot value until the first tick */
    }
    /* V41 audit (E-10): resolve the CLI-silent sentinel — neither the CLI
     * nor the camdat authored a lens flare -> the engine default 0
     * (Default = ambient-only), exactly the pre-V41 default behavior. */
    if (lensFlareType < 0) lensFlareType = 0;

    /* ---- v4 audit mode: dump the flashlight math primitives over a
     * deterministic input grid, then exit (compared against the
     * tools/env_audit.py decomp reference — see AUDIT.md) ------------- */
    if (envDumpPath && strstr(envDumpPath, ".grid")) {
        FILE *fp = fopen(envDumpPath, "w");
        if (!fp) { LOG_ERR("cannot write %s\n", envDumpPath); return 1; }
        fprintf(fp, "# type,r0x,r0y,r0z,nx5,ny5,nz5,dx,dy,dz,dqa,wli,maxb,light\n");
        /* beam directions: unit +Z, unit +Z scaled 1.3, diagonal, zero */
        const int beams[4][3] = {
            {0, 0, 4096}, {0, 1061, 3957}, {2048, 1024, 3072}, {0, 0, 0}
        };
        /* normals (into-surface): down(-Y glTF), forward(+Z), diag, up */
        const int norms[4][3] = {
            {0, -4064, 0}, {0, 0, 4064}, {2048, -2048, 2048}, {0, 4064, 0}
        };
        /* deltas: 1m/2m/5m/10m ahead, below, behind, sideways */
        const int deltas[8][3] = {
            {0, 0, 256}, {0, 0, 512}, {0, 0, 1280}, {0, 0, 2560},
            {0, 256, 512}, {0, 0, -512}, {512, 0, 0}, {256, -256, 1024}
        };
        const int dqas[3] = {0, 20, 52};
        for (int b = 0; b < 4; b++)
        for (int n = 0; n < 4; n++)
        for (int d = 0; d < 8; d++)
        for (int q = 0; q < 3; q++) {
            ShMeshLight ml;
            ml.r0[0] = (int16_t)beams[b][0];
            ml.r0[1] = (int16_t)beams[b][1];
            ml.r0[2] = (int16_t)beams[b][2];
            ml.lp[0] = ml.lp[1] = ml.lp[2] = 0;
            ml.dqa = (int16_t)dqas[q];
            ml.wliAmb = 56;      /* preset 6 wLI 0.44 >> 5 */
            ml.maxB = 255;
            int light = sh_mesh_light_vertex(&ml,
                norms[n][0], norms[n][1], norms[n][2],
                deltas[d][0], deltas[d][1], deltas[d][2]);
            fprintf(fp, "mesh,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                    beams[b][0], beams[b][1], beams[b][2],
                    norms[n][0], norms[n][1], norms[n][2],
                    deltas[d][0], deltas[d][1], deltas[d][2],
                    dqas[q], ml.wliAmb, ml.maxB, light);
        }
        /* DPCL/DPCS color grid */
        fprintf(fp, "# type,tint,ir,fogIR0,out\n");
        const int tints[4] = {121, 128, 138, 255};
        const int lights[5] = {0, 56, 128, 215, 255};
        const int fogs[5] = {0, 64, 128, 200, 255};
        for (int t = 0; t < 4; t++)
        for (int l = 0; l < 5; l++)
        for (int f = 0; f < 5; f++)
            fprintf(fp, "dpcl,%d,%d,%d,%d\n", tints[t], lights[l] << 5,
                    fogs[f] << 4, gte_dpcl_fc0(tints[t], lights[l] << 5, fogs[f] << 4));
        for (int t = 0; t < 4; t++)
        for (int f = 0; f < 5; f++)
            fprintf(fp, "dpcs,%d,%d,%d,%d\n", tints[t], 0,
                    fogs[f] << 4, gte_dpcs_fc0(tints[t], fogs[f] << 4));
        /* veil uses the (1 - fog*16 - intensity) factor like the engine:
         * dump the ACTUAL k passed to DPCS (var_t3 = 4096 - fq)           */
        for (int t = 0; t < 4; t++)
        for (int f = 0; f < 5; f++) {
            int fi = 48;
            int fq = fogs[f] * 16 + fi;
            if (fq > 4096) fq = 4096;
            fprintf(fp, "dpcsveil,%d,%d,%d,%d\n", tints[t], 0, 4096 - fq,
                    gte_dpcs_fc0(tints[t], 4096 - fq));
        }
        /* UNR divide grid */
        fprintf(fp, "# type,lhs,rhs,unr\n");
        const uint32_t rhs[] = {0, 1, 3, 7, 16, 63, 100, 400, 512, 1000,
                                2048, 4000, 16384, 65535, 30000};
        for (unsigned r = 0; r < sizeof(rhs)/sizeof(rhs[0]); r++)
            fprintf(fp, "unr,16,%u,%u\n", rhs[r], gte_unr_divide(16, rhs[r]));
        fclose(fp);
        LOG_INFO("light-grid: %d mesh + %d dpcl + %d dpcs + %d unr samples -> %s\n",
               4*4*8*3, 4*5*5, 4*5 + 4*5, (int)(sizeof(rhs)/sizeof(rhs[0])), envDumpPath);
        camdat_free(&cd);
        scene_free(&sc);
        return 0;
    }

    /* ---- audit mode: dump evalTrack over one cycle, then exit ----------
     * (compared against the camtrack.html JS ground truth by the audit
     * harness — see AUDIT.md)                                          */
    if (camDumpPath) {
        FILE *fp = fopen(camDumpPath, "w");
        if (!fp) { LOG_ERR("cannot write %s\n", camDumpPath); return 1; }
        double T = camtrack_cycle_duration(track);
        if (!isfinite(T) || T <= 0) T = 8.0;      /* static: 8 s window */
        /* FLEET-6 parity aid (not a gate): FOGPOC_QUATDBG=1 appends the
         * exact look-at target quat (cam_ev_target_quat — the engine
         * ratan2/LUT chain, sh1_camera.c) as 4 extra columns; the plain
         * 12-column format every other consumer reads is unchanged.       */
        int quatDbg = getenv("FOGPOC_QUATDBG") != NULL;
        fprintf(fp, "idx,t,px,py,pz,hasLook,lx,ly,lz,yaw,pitch,fov%s\n",
                quatDbg ? ",qx,qy,qz,qw" : "");
        for (int k = 0; k <= camDumpSteps; k++) {
            double t = (double)k / (double)camDumpSteps * T;
            TrackEv ev = camtrack_eval(track, t);
            fprintf(fp, "%d,%.17g,%.17g,%.17g,%.17g,%d,%.17g,%.17g,%.17g,"
                        "%.17g,%.17g,%.17g",
                    k, t, (double)ev.pos.x, (double)ev.pos.y, (double)ev.pos.z,
                    ev.hasLookAt,
                    (double)ev.lookAt.x, (double)ev.lookAt.y, (double)ev.lookAt.z,
                    ev.yaw, ev.pitch, (double)ev.fovDeg);
            if (quatDbg) {
                Quat q = cam_ev_target_quat(&ev, ev.pos);
                fprintf(fp, ",%.9g,%.9g,%.9g,%.9g",
                        (double)q.x, (double)q.y, (double)q.z, (double)q.w);
            }
            fputc('\n', fp);
        }
        fclose(fp);
        LOG_INFO("cam-dump: %d evalTrack samples over [0,%.6f]s -> %s\n",
               camDumpSteps + 1, T, camDumpPath);
        camdat_free(&cd);
        scene_free(&sc);
        return 0;
    }

    /* ---- v5: SH1 env system — day fog / NIGHT sequence + flashlight ----
     * Defaults: camdat.json model flags (fogon/nighton/flashlighton), CLI
     * flags override. The engine boots with the map-default pair {1,1}
     * (WorldEnv_MapPresetSet case 1, exterior -> D_800A9F80) and switches
     * to {6,3} for the night street (map0_s01_events.c:979 — where the
     * flashlight is picked up) or {7,4} for the later/nightmare street
     * (map0_s02_events.c:118, map6_s01_2.c:557). The N key cycles
     * day -> night --nightpair -> the other pair -> day.                */
    LiveApp A; memset(&A, 0, sizeof(A));
    /* v26: lens flare work state — the engine's LensFlareInit-equivalent
     * (lens_flare.c:22-24 resets the flags/rate; the PoC starts enabled —
     * the inhibitors are the map-script Disable calls, unavailable here) */
    memset(&g_flaresys, 0, sizeof(g_flaresys));
    A.env.nightP0 = nightPair0;
    A.env.nightP1 = nightPair1;
    /* the nightmare pair = the other authentic night pair of {6,3}/{7,4} */
    if (nightPair0 == SH_PRESET_6_IDX) {
        A.env.nightM0 = SH_PRESET_7_IDX; A.env.nightM1 = SH_PRESET_4_IDX;
    } else {
        A.env.nightM0 = SH_PRESET_6_IDX; A.env.nightM1 = SH_PRESET_3_IDX;
    }
    int bootPair0 = 1, bootPair1 = 1;   /* v8: the ACTUAL boot pair (print) */
    /* W73: --no-camdat-env means the camdat supplies the CAMERA TRACK
     * ONLY — for an EXPLICIT --camdat too, not just the auto-discovered
     * one. The old gates checked !camdatAuto (the auto flag) but never
     * camdatEnvOff, so an explicit camdat's env pair/flashlight still
     * folded over the room's own SH1X.env (the HP0100 elevator booted
     * the camdat's {6,3} night instead of the room's {2,2} day). */
    const int camdatEnvOn = cd.hasEnv && !camdatAuto && !camdatEnvOff;
    {
        int night = nightForced >= 0 ? nightForced : (cd.nighton && !camdatAuto && !camdatEnvOff ? 1 : 0);
        /* v10: `night` selects the boot PAIR + flashlight default only
         * (the renderer fog flag is preset-field_E-driven — see below)  */
        int flOn = flashlightForced >= 0 ? flashlightForced
                                         : (cd.flashlighton && !camdatAuto && !camdatEnvOff ? 1 : 0);
        /* v13: the camdat v2 env object sits BETWEEN the CLI and the legacy
         * flags — a present env field overrides its legacy counterpart; the
         * CLI flags still win (the editor's own precedence: URL/CLI params
         * override the saved env). The env pair supersedes the nighton-
         * derived boot pair exactly like an explicit --envpair would (the
         * night flag then reads 0, like --envpair without --night).       */
        if (nightForced < 0 && camdatEnvOn &&
            cd.envPair0 >= 0) night = 0;
        if (flashlightForced < 0 && camdatEnvOn &&
            cd.envFlashlightOn >= 0)
            flOn = cd.envFlashlightOn;
        bootPair0 = night ? A.env.nightP0 : SH_PRESET_DAY_IDX;
        bootPair1 = night ? A.env.nightP1 : SH_PRESET_DAY_IDX;
        if (camdatEnvOn && cd.envPair0 >= 0 &&
            nightForced < 0 && worldStage < 0 && envPair0 < 0) {
            bootPair0 = cd.envPair0;                 /* the saved v2 selection */
            bootPair1 = cd.envPair1;
        }
        /* v33 (S20): the GLB's ROOM-ORIGINAL env — the new default BELOW
         * the camdat env (the camdat is an authored override; the GLB
         * carries the room's own WorldEnv pair resolved at rip time from
         * the decomp map overlay headers). Applies only when the camdat
         * provided no pair and no worldstage/CLI pair was given. */
        if (!(camdatEnvOn && cd.envPair0 >= 0) &&
            worldStage < 0 && envPair0 < 0 && nightForced < 0 &&
            sc.sh1x.hasEnv) {
            bootPair0 = sc.sh1x.envIdx0;
            bootPair1 = sc.sh1x.envIdx1;
            night = 0;
            sc.sh1x.envIsDark = (sc.sh1x.envIdx0 != sc.sh1x.envIdx1) &&
                (SH_MAP_EFFECTS_INFOS[sc.sh1x.envIdx1].flags[2] == SHENUM_1);
            /* the dark-room signature: the ON-state preset is a Spot and
             * the pair differs -> the game's dark-interior state has the
             * FLASHLIGHT ON (the school/sewer/nightmare interiors where
             * Harry finds/uses it). No camdat/CLI flashlight opinion. */
            if (flashlightForced < 0 &&
                !(camdatEnvOn && cd.envFlashlightOn >= 0) &&
                sc.sh1x.envIsDark)
                flOn = 1;
        }
        if (worldStage == 1) { bootPair0 = 1; bootPair1 = 1; }   /* D_800A9F80 */
        if (worldStage == 2) { bootPair0 = 6; bootPair1 = 3; }   /* D_800A9F88 */
        if (worldStage == 3) { bootPair0 = 9; bootPair1 = 9; }   /* D_800A9F98 */
        if (envPair0 >= 0) { bootPair0 = envPair0; bootPair1 = envPair1; }
        /* T7 (v35): the USER PROGRAMMABLE LIGHT — the camdat models[].light
         * block resolves into the user-light globals (the CLI
         * --userlight/--userlightrot parsed earlier WINS — g_userLightCLI).
         * follow "world" = the free 6-DOF pose (the mode-1 free-world light:
         * pos + the world-fixed aim); follow "camera" = the Harry anchor
         * with the authored offset/rot in the camera frame; ahead extends
         * the forward offset. light.on rides the flashlight boot toggle
         * (Game_TurnFlashlightOn) under the SAME precedence chain: CLI
         * --flashlight/--no-flashlight > light.on > env flashlightOn >
         * the legacy flashlighton flag. DAY-MODE SUPPRESSION stays verbatim:
         * an ON light in an identical-pair (day) scene is the engine's own
         * auto-off/unavailable state — the blend, the mesh light and the FX
         * pass all refuse per the preset gates, never the user block.   */
        if (cd.hasLight && !camdatAuto && !camdatEnvOff) {
            if (!g_userLightCLI) {
                g_userLightMode = cd.lightFollow ? 1 : 0;
                if (cd.lightFollow == 1) {
                    g_userLightWorld[0] = cd.lightPos[0];
                    g_userLightWorld[1] = cd.lightPos[1];
                    g_userLightWorld[2] = cd.lightPos[2];
                }
                /* v40 (A-F3 follow-up): the camdat's light.ahead was DEAD
                 * — the value loaded into g_userLightAheadM but mode stayed
                 * 0/1, and only mode 2 consumes it (fx_water_scroll_sync /
                 * fx_pass's extraAhead). The engine-true consequence: the
                 * verbatim Gate-2 (vz > 112 Q8 — the light must be >0.4375m
                 * ahead of the camera) freezes the water scroll for the
                 * default 0.32m camera anchor (an engine-impossible
                 * geometry — the engine's Harry light sits 2-5m ahead of
                 * the trailing camera). "follow":"camera" + ahead>0 now
                 * selects mode 2 (the CLI --userlight ahead:D geometry).
                 * "follow":"world" keeps mode 1 (ahead is a camera-relative
                 * extension; a world light ignores it).                    */
                /* v49-audit (A1-1): an AUTHORED follow:'camera' light
                 * takes the AUTHORED ahead (0 default = AT the camera +
                 * the offset) — the gizmo twin and the camtrack SHCore
                 * carrier both resolve authored-no-ahead to 0, and the
                 * v40 A-F3 surface above documents "the default 0.32 m
                 * camera anchor". The 2.5 m engine TRAIL is the NO-light
                 * default only (V49's headline stays intact). */
                if (!cd.lightFollow)
                    g_userLightMode = 2;
                g_userLightAheadM = cd.lightAhead;
                /* v49 (task 3): the LINE light — the camtrack twin's
                 * travel (mode "line": start->end at speedMS, loopMode).
                 * The authored world-light surface (follow world +
                 * mode line) — the runtime pos comes from the shared
                 * anchor's g_userLightLine branch (lightWorldPos twin).
                 * The PoC previously DROPPED the line fields entirely. */
                if (cd.lightLine && !g_userLightCLI) {
                    g_userLightMode = 1;      /* the free-world carrier    */
                    g_userLightLine = 1;
                    g_userLightLineT = 0.0;   /* the travel clock restarts */
                    memcpy(g_userLightLineStart, cd.lightLineStart,
                           sizeof(float) * 3);
                    memcpy(g_userLightLineEnd, cd.lightLineEnd,
                           sizeof(float) * 3);
                    g_userLightLineSpeedMS = cd.lightLineSpeedMS;
                    g_userLightLineLoop = cd.lightLineLoop;
                    /* v49-audit (A2-5): do NOT overwrite g_userLightWorld
                     * with the line START — the twin's static/degenerate
                     * base is the authored pos (lightWorldPos returns
                     * A = vec3(l.pos); camtrack-authored files carry
                     * pos == start, hand-authored ones may not). The
                     * generic world fold above already carried lightPos. */
                }
                if (cd.hasLightRot) {
                    g_userLightHasRot = 1;
                    g_userLightRot[0] = cd.lightRot[0];
                    g_userLightRot[1] = cd.lightRot[1];
                    g_userLightRot[2] = cd.lightRot[2];
                }
                if (cd.hasLightOffset) {
                    g_userLightHasOffset = 1;
                    g_userLightOffset[0] = cd.lightOffset[0];
                    g_userLightOffset[1] = cd.lightOffset[1];
                    g_userLightOffset[2] = cd.lightOffset[2];
                }
            }
            if (cd.lightOn >= 0 && !camdatAuto && !camdatEnvOff && flashlightForced < 0 &&
                !(camdatEnvOn && cd.envFlashlightOn >= 0))
                flOn = cd.lightOn;
        }
        /* the Sh1x userLightRot EXTRAs — the unbiased default aim when
         * neither the CLI nor the camdat authored one (the verbatim
         * lightRotation rides the GLB; the angle-distinction surface) */
        if (!g_userLightHasRot && sc.sh1x.hasUserLight) {
            g_userLightHasRot = 1;
            g_userLightRotGlbDefault = 1;   /* W54: the unbiased default, overridable */
            g_userLightRot[0] = sc.sh1x.userLightRot[0];

            g_userLightRot[1] = sc.sh1x.userLightRot[1];
            g_userLightRot[2] = sc.sh1x.userLightRot[2];
        }
        /* v49: the Sh1x userLightOffset EXTRAs — the same fallback for the
         * anchor's local offset (fx_light_anchor read sx directly pre-
         * v49 and the mesh light ignored it; the unified ONE-light anchor
         * resolves it ONCE here, engine->glTF flip (x,-y,-z) as the old
         * anchor did). The EXTRAs stay the UNBIASED verbatim attribs on
         * the GLB side; this is the consumer-side resolution.
         * W89-f (fx audit): the ENGINE quantizes the local offset onto the
         * s16 Q8 lattice BEFORE the bone-frame rotation — Gfx_Flashlight
         * PositionUpdate's bone branch (bodyprog_80055028.c:265-274):
         * tempSvec = Q12_TO_Q8(posX/Y/Z) (the Q12 literal >>4), then the
         * rotated result stores Q8_TO_Q12 (<<4). Game_FlashlightAttribsSet's
         * Q12(-0.08f/-0.28f/0.12f) = (-327,-1146,491) therefore lands on the
         * exact (-21,-72,30) Q8 lattice the SH_HARRY_OFF_GLTF default
         * constants carry (sh1_env.c:729-733) — the GLB emits the verbatim
         * float attribs in EVERY room (ipd2gltf.py:7293), so resolving them
         * through the SAME chain (TO_FIXED trunc -> >>4 floor -> the
         * (x,-y,-z) axis flip) keeps the anchor on the engine lattice; the
         * pre-W89 raw-float form left it 0.5-1 Q8 count (2-3 mm) off for
         * every rendered room. */
        if (!g_userLightHasOffset && sc.sh1x.hasUserLight) {
            g_userLightHasOffset = 1;
            g_userLightOffset[0] =
                (float)(((int)(sc.sh1x.userLightOffset[0] * 4096.0f)) >> 4)
                * (1.0f / 256.0f);
            g_userLightOffset[1] =
                -(float)(((int)(sc.sh1x.userLightOffset[1] * 4096.0f)) >> 4)
                * (1.0f / 256.0f);
            g_userLightOffset[2] =
                -(float)(((int)(sc.sh1x.userLightOffset[2] * 4096.0f)) >> 4)
                * (1.0f / 256.0f);
        }
        sh_env_set_pair(&A.env, bootPair0, bootPair1);
        /* v9: mode-selection state — cursor at the boot pair; HUD default on */
        A.modeCursor = clampi(bootPair0, 0, SH_PRESET_COUNT - 1);
        A.pairCursor = live_pair_entry_of(bootPair0, bootPair1);
        if (A.pairCursor < 0) A.pairCursor = 0;   /* mixed/boot pair: start at list top */
        A.hudOn = hudOn;
        A.menuOpen = bootMenu;
        A.menuSel = 0;
        A.env.night = night ? 1 : 0;
        /* v23: the R2 (self) view boot state (the options-screen values) */
        r2view_reset(&A.r2);
        A.r2.featureOn = r2Boot;
        A.r2.viewCtrl = r2Ctrl;
        A.r2.viewKey = (char)r2Key;
        g_r2_viewkey = r2Key;
        /* v8: the enum-2 light source (--lensflare; road data absent)   */
        A.env.lensFlareType = lensFlareType;
        /* W82: the per-tick camera runtime rides the app (NULL = off)     */
        A.vcam = vcamOn ? vcam_global() : NULL;
        A.vcamFlareFollow = lensFlareFollowRoad;
        /* W94-E: the zone-driven default (no vcam, nothing authored) —
         * the live loop resolves the zone under the camera each tick   */
        A.zoneFlareFollow = lensFlareFollowZone;
        /* W95-P4b: the CUTSCENES browser list — the .DMS inventory of the
         * --cutscene search paths (input/anim, input, the booted GLB's
         * dir), enumerated once here (deduped, sorted; the Z key + the
         * Tab browser's CUTSCENES rows arm from it). The default
         * selection is entry 0 — OPEN.DMS, the boot cutscene (the
         * THRFF03 opening). */
        live_cutscene_scan(&A);
        /* B4-F7: the documented default is OPEN.DMS (the boot cutscene),
         * NOT the alphabetically-first file — the sorted list puts
         * AMUSE1.DMS first; select OPEN explicitly when present. */
        A.cutDmsSel = 0;
        for (int i = 0; i < A.cutDmsCount; i++)
            if (!sh1_cut_cicmp(A.cutDmsNames[i], "OPEN.DMS")) {
                A.cutDmsSel = i;
                break;
            }
        /* W97: the boot log discoverability line — the cutscene corpus
         * scan result (the user's "no way of launching this in the PoC":
         * the surface existed but the boot log never said Z existed) */
        if (A.cutDmsCount > 0) {
            LOG_INFO("[cutscene] %d cutscene(s) staged (input/anim, input, the "
                   "GLB dir) — Z arms the browser selection, Tab's CUTSCENES "
                   "rows pick another, --cutscene-mode NAME boots one "
                   "directly (e.g. OPEN)\n", A.cutDmsCount);
        }
        /* v8: --lightning arms the func_8003EDA8 one-shot                */
        if (armLightning) A.env.flashEffect = 1;
        sh_flashlight_set(&A.env, flOn);
        if (envDumpPath) {
            A.env.envDump = fopen(envDumpPath, "w");
            if (A.env.envDump)
                fprintf(A.env.envDump,
                        "# SH1 env audit: tick,flashlightIntensity,isFlashlightOn,"
                        "night,isFogEnabled,fogDistanceQ12,fogColorRGB,worldLightIntensityQ12,"
                        "worldTintRGB,spotLightIntensityQ12,enum,maxBrightness,screenBrightness,"
                        "lightField28xyz,lightPosQ12xyz,DQA\n");
        }
    }
    EngineFog fog;
    engine_fog_init_from_preset(&fog, &FOG_PRESET_THR);
    /* v10 FIX — THE BROKEN NORMAL FOG (root cause, engine-cited):
     * The ENGINE has NO global fog flag. Fog presence is ALWAYS the current
     * preset's field_E — world_effects.c:881 (WorldEnv_FogLightingParams-
     * Update): WorldEnv_FogParamsSet(effectsInfo.field_E != 0, fogColor...),
     * recomputed by every Gfx_EffectsUpdate (ported verbatim in sh_env_tick:
     * env->isFogEnabled = cur->effectsInfo.field_E != 0). v5-v9 additionally
     * keyed this renderer flag on the camdat fogon hint (OR nightBoot):
     * with the shipped camdat (fogon=false) every DAY-stage boot (--day,
     * --worldstage 1, or a camdat with nighton=false) set fogEnabled=0,
     * which KILLED the entire per-vertex light+fog block (see
     * `if (R->fogEnabled)` in draw_items) and swapped the clear color to
     * (16,16,16) — the black, unlit, fogless "broken normal fog".
     * The renderer flag now defaults ON; --nofog and the M key remain the
     * ONLY debug overrides (the documented raw-unlit-textures look). The
     * camdat fogon flag (a CamTrack-Editor per-model hint) no longer gates
     * the engine fog pipeline — the env presets govern it exactly as the
     * engine does.                                                          */
    int fogEnabled;
    if (fogForced >= 0) fogEnabled = fogForced;            /* --nofog/--fog   */
    else if (camdatEnvOn && cd.envEngine >= 0)
        fogEnabled = cd.envEngine;   /* audit M-2: the auto-camdat is not an
                                      * authored env for this room */
    else fogEnabled = 1;                                   /* engine default  */

    /* ---- realtime live app (shared by window + benchmark modes) ---- */
    FILE *fpDump = fpDumpPath ? fopen(fpDumpPath, "w") : NULL;
    const char *snowDumpPath = getenv("FOGPOC_SNOWDUMP");
    FILE *snowDump = snowDumpPath ? fopen(snowDumpPath, "w") : NULL;
    {   /* v18 diagnostics — per-frame mesh light dump (forensics only) */
        const char *ldp = getenv("FOGPOC_LIGHTDUMP");
        if (ldp) { g_lightDump = fopen(ldp, "w"); g_dbgFrame = 0; }
    }
    A.sc = &sc; A.cd = &cd; A.track = track; A.fog = &A.env.fog;

    /* ---- engine snow/rain particles (map0_s00 / maps/particle.c 1:1) ---- */
    snow_init(&A.snow, &sc, track);
    /* W132-C1: the per-overlay SEWER rain compile (particle.c:384-390 —
     * E32D4 = 3 for the MAP5_S00/MAP6_S03 overlays, 30 for every other;
     * particle.c:705-709 — the SnowInit density 1 / 10 on the same pair).
     * The room's overlay is the GLB's SH1X.env.overlay (sc.sh1x.envOverlay);
     * the DR* sewer rooms (field17=5, the rain compile) are the pair. */
    const int sewerRain =
        !strcmp(sc.sh1x.envOverlay, "MAP5_S00") ||
        !strcmp(sc.sh1x.envOverlay, "MAP6_S03");
    /* v8: --weather N — the map-load recipe (Particle_EnvironmentSet(N,
     * field_16) + the SystemUpdate case-0 sync + SnowInitialize): the
     * INSTANT boot weather. (The W key runs the engine's full runtime
     * event recipe — map6_s00.c:184-186: EnvironmentSet(2,127) + the
     * case-0 re-sync + SnowInit + D0B18 — with the sine cross-fade.)
     * W89-e: the old `&& bootWeather != 2` skip was a v8 CLI-only quirk
     * ("recipe 2 stays the map0 default") that DROPPED the arg1 side
     * effect on a field16 != 1 room — the SAME class the W63 f1 fix
     * removed from the S20 arm below (load_screen.c:36 applies
     * particleEnviromentSet(field_17, field_16) UNCONDITIONALLY, and this
     * CLI arm already passes the room's own envField16 for every other
     * recipe). On ER03FD (f16=3 -> drawCase 3, the amber {64,32,16}
     * SnowColor flake path) `--weather 2` — asking for exactly the room's
     * own recipe — booted the map0 packing (2,1) -> drawCase 1 (the gray
     * fog-graded path) and RENDERED DIFFERENTLY from the plain no-flag
     * boot (A/B 506 pixel-bytes at t=3, --no-camdat-env); with the guard
     * dropped the two boots are byte-identical, and field16==1 rooms
     * (THRF9FD) are unchanged (snow_init's default IS (2,1)).   */
    if (bootWeather >= 0) {
        particle_environment_set(&A.snow, bootWeather,
                       sc.sh1x.hasEnv ? sc.sh1x.envField16 : 1);
        A.snow.weatherSettings = (uint16_t)(A.snow.weatherBits >> 12);
        A.snow.weatherCurrent = A.snow.weatherBits;
        A.snow.weatherTarget = A.snow.weatherBits;
        A.snow.sewerRain = sewerRain;   /* W132-C1 (particle.c:384-390/705-709) */
        A.snow.rainGravity = sewerRain ? 3 : 30;
        A.snow.snowTypeEnable = 1;
        A.snow.weatherTick = 0;
        snow_reset(&A.snow);
    } else if (bootWeather < 0 && camdatEnvOn &&
               cd.envBootWeather >= 0) {
        /* v13: the camdat v2 env boot recipe — Particle_EnvironmentSet at
         * load, applied UNCONDITIONALLY like the v2 editor's setBootWeather
         * (the editor offers recipe 2 "snow + wind flag" as a first-class
         * selection; the `!= 2` guard above is a v8 CLI-only quirk — there
         * recipe 2 stays the map0 default). Mirrors the editor exactly:
         * settings/current/target sync + rainGravity 30 + snowTypeEnable
         * + weatherTick 0 + the re-armed transition lock + SnowInitialize.
         * W88 (the weather compile gate, the engine side): the env row's
         * recipe is a DERIVED DEFAULT — when its family is not compiled
         * for the LOADED room's overlay (particle.c:64-73: the barebones
         * system spawns nothing), the in-game boot is recipe 0 (the same
         * rule as the v33 S20 GLB arm below). The explicit --weather N
         * CLI arm above stays raw — a deliberate user override wins. */
        {
            int recipe = cd.envBootWeather;
            if (sc.sh1x.envParticleCompile >= 0) {
                int fam = (recipe >= 1 && recipe <= 4) ? 1 :
                          ((recipe >= 5 && recipe <= 8) ? 2 : 0);
                if (fam == 0 || !(sc.sh1x.envParticleCompile & fam))
                    recipe = 0;
            }
            particle_environment_set(&A.snow, recipe,
                           sc.sh1x.hasEnv ? sc.sh1x.envField16 : 1);
        }
        A.snow.weatherSettings = (uint16_t)(A.snow.weatherBits >> 12);
        A.snow.weatherCurrent = A.snow.weatherBits;
        A.snow.weatherTarget = A.snow.weatherBits;
        A.snow.sewerRain = sewerRain;   /* W132-C1 (particle.c:384-390/705-709) */
        A.snow.rainGravity = sewerRain ? 3 : 30;
        A.snow.snowTypeEnable = 1;
        A.snow.weatherTick = 0;
        A.snow.transitionLock = 1;
        snow_reset(&A.snow);
    } else if (bootWeather < 0 &&
               !(camdatEnvOn && cd.envBootWeather >= 0) &&
               sc.sh1x.hasEnv && sc.sh1x.envField17 >= 0) {
        /* v33 (S20): the GLB's ROOM-ORIGINAL map-load weather — the map
         * overlay header's own field_17 (Particle_EnvironmentSet(field_17,
         * field_16), load_screen.c:36), e.g. 1/2 the street snow, 5 the
         * sewer rain. The same recipe numbering as --weather; CLI/camdat
         * boot weather keeps precedence.
         * W63 (f1, field17 truth): the decomp applies this call
         * UNCONDITIONALLY at every map load (game_boot.c:287 ->
         * load_screen.c:35-36: particleEnviromentSet(field_17, field_16)
         * with NO recipe gate). The old `envField17 != 2` skip ("recipe 2
         * stays the map0 default") was weatherBits-neutral (snow_init's
         * default IS recipe 2, see above) but dropped the arg1 DRAW-CASE
         * side effect: decomp particle.c:3740-3750 arg1 (field_16) ->
         * D_800C39A0 (2 maps to 3), packed into E0CB0 by
         * sharedFunc_800D0A60 (particle.c:3823). The 28 rooms with
         * field17==2 && field16!=1 (27 RSR* field16=2 + ER03FD field16=3
         * -> decomp drawCase 3) kept the map0 default drawCase 1 instead.
         * Verified no-op for every shipped demo: THRF9FD (field16=1,
         * field17=2) boots identical bits; all other demo rooms
         * (field17 0/1/5/6) never hit the old gate. */
        /* W76: the per-overlay particle compile gate (particle.c:64-73).
         * An overlay in neither MAP_PARTICLE_HAS_SNOW nor _HAS_RAIN
         * compiles the barebones system — NO particle spawns, whatever
         * field_17 says (the Nowhere MAP7_S00/S01/S02 overlays carry
         * field_17=6 but compile neither family; the old boot armed the
         * rain transient there). envParticleCompile < 0 = a pre-W76 GLB
         * (no gate, the old behavior). */
        {
            int recipe = sc.sh1x.envField17;
            if (sc.sh1x.envParticleCompile >= 0) {
                int fam = (recipe >= 1 && recipe <= 4) ? 1 :
                          ((recipe >= 5 && recipe <= 8) ? 2 : 0);
                if (fam == 0 || !(sc.sh1x.envParticleCompile & fam))
                    recipe = 0;
            }
            particle_environment_set(&A.snow, recipe,
                           sc.sh1x.envField16);   /* arg1 = field_16 verbatim (load_screen.c:36) */
            LOG_INFO("[weather] boot Particle_EnvironmentSet(%d) — the room's "
                   "map-load recipe (SH1X.env.field17=%d, compile=%d)\n",
                   recipe, sc.sh1x.envField17, sc.sh1x.envParticleCompile);
        }
        A.snow.weatherSettings = (uint16_t)(A.snow.weatherBits >> 12);
        A.snow.weatherCurrent = A.snow.weatherBits;
        A.snow.weatherTarget = A.snow.weatherBits;
        A.snow.sewerRain = sewerRain;   /* W132-C1 (particle.c:384-390/705-709) */
        A.snow.rainGravity = sewerRain ? 3 : 30;
        A.snow.snowTypeEnable = 1;
        A.snow.weatherTick = 0;
        A.snow.transitionLock = 1;
        snow_reset(&A.snow);
    }
    A.snow.nextWeather = 2;    /* the W-key cycle starts at snow          */
    /* v41-AUDFX: the SystemUpdate case-0/NO_VALUE arm's FIRST hunk
     * (particle.c:396-400) — field_2349/2348 = MapOverlayHdr.field_17 —
     * runs at EVERY map load (a fresh boot included), not just reloads:
     * the density selector syncs to the ROOM's own recipe. The PoC boot
     * had never set it (snow_reset's 0 persisted), so recipe-1 rooms
     * ran density 3 instead of the engine's light 1. The decomp reads
     * the map overlay header — the PoC's equivalent is the GLB's
     * SH1X.env.field17 (the boot's recipe conveniences do not replace
     * the arm's own header read, exactly like the engine). */
    if (sc.sh1x.hasEnv && sc.sh1x.envField17 >= 0) {
        A.snow.snowDensitySel = sc.sh1x.envField17;
    }
    /* v12: --weather-target N — the RUNTIME transition recipe at boot
     * (sharedFunc_800D0B18(N); the field_234A lock is armed at map load,
     * so the boot call is accepted exactly like the engine's map event).
     * The full 0..8 argument range is exposed (the shipped game only ever
     * calls D0B18(6) — its snow->rain street event). */
    g_bootWeatherTarget = bootWeatherTarget;   /* V42 D-1: for the K_R re-arm */
    g_bootSnowSeed = snowSeed;                 /* V45 audit W7: same for the seed */
    g_bootWeatherBits = A.snow.weatherBits;    /* V48 A23-F1: the boot recipe for K_R */
    #ifdef LIVELY_PLAYER
    g_lp_boot_weather_target = bootWeatherTarget;  /* S20 F5: kept for the switch re-arm */
#endif
    if (bootWeatherTarget >= 0) {
        if (sh_particle_weather_target_set(&A.snow, bootWeatherTarget)) {
            LOG_INFO("[weather] boot sharedFunc_800D0B18(%d) — sine cross-fade "
                   "armed (512 ticks)\n", bootWeatherTarget);
        }
    }
    A.snow.enabled = A.snow.enabled && snowEnabled;
    /* seed override (engine boot seed not in the decomp sources).
     * v41-ENGFX bug 2: pass the CLI seed INTO the reset — the old pre-reset
     * assignment was clobbered by SNOW_SEED_DEFAULT at snow_reset's head
     * (--snow-seed 999999 rendered identically to the default 1). The
     * warm-up draws consume the CLI seed from position 0, exactly like a
     * fresh process booted with that seed. */
    snow_reset_seed(&A.snow, snowSeed);
    /* ---- W95 (the audio stack): start the room's ambient bed. The
     * SH1X.audio parse already ran at the main scene load
     * (scene_load_glb_q's !quiet arm, sh1_sh1x_ot.c); this is the boot
     * START with the boot weather gate: the weatherDependent bed rows
     * (the rain loops) play only while the boot weather class includes
     * rain (particle.c:3740-3830: class = E0CB0>>14 — 0 none / 1 snow /
     * 2 rain; & 2 = the rain-involved classes). */
    {
        int bclass = (int)((g_bootWeatherBits >> 14) & 3u);
        sh1_audio_bed_start(bclass & 2 ? 1 : 0);
        sh1_bgm_start();    /* W99-G: the KDT BGM arms with the bed     */
        if (audioMute) sh1_audio_mute(1);
        char astat[192];
        sh1_audio_status(astat, (int)sizeof(astat));
        LOG_INFO("[audio] %s\n", astat);
        /* W105: --audio-test arms the bisection beep — it rides the SAME
         * device mix as the bed/BGM, so: beep audible + no room audio =
         * the GLB data path (old corpus / empty song); beep inaudible =
         * the device path (driver, volume, FOGPOC_AUDIO=0).            */
        if (audioTest) {
            sh1_audio_beep_start(2.0);
            /* W107: the beep rides the ARMED program — the cutscene's when
             * a --cutscene/--cutscene-mode boot armed one (the arm REPLACED
             * the room program at the same mix), the ROOM's otherwise (a
             * bare --audio-test run boots the default THRF9FD street demo
             * — the owner read that as "the street" instead of the tested
             * program; say which program is actually under test). */
            LOG_INFO("[audio] test beep armed: 440 Hz, 2 s, 0.25 FS — riding "
                   "the %s program (%d bed voices%s%s)\n",
                   sh1_audio_cutscene_active() ? "CUTSCENE" : "ROOM",
                   sh1_audio_voice_count(),
                   sh1_bgm_playing() ? " + the BGM song" : "",
                   sh1_audio_cutscene_active() ? ", swapped at the arm" : "");
        }
    }
    /* W95: --audio-dump FILE — the DETERMINISTIC bed render (the same
     * mixer the SDL device path uses; identical bytes on every platform
     * — the md5 gate material). --audio-status prints and exits. */
    if (audioStatus) {
        char astat[192];
        sh1_audio_status(astat, (int)sizeof(astat));
        LOG_INFO("%s\n", astat);
        return 0;
    }
    if (audioDumpPath) {
        /* W110: a --cutscene boot's program is TIMELINE-DRIVEN — arm the
         * dump's cutscene clock (the DMS player advances + the timeline
         * rows fire at the dump's own device cadence) so the dump
         * carries exactly what the engine plays at each cutscene time
         * (the bed SFX + the XA voicelines at their `at` seconds). */
        /* W123/E1-c: the tick keys on the CUTSCENE PLAYER, not the
         * audio arm — a cutscene WITHOUT an audio program (PARK: one
         * of the zero-message drivers whose room GLB carries no
         * audio.cutscenes block) still walks its driver (the W122
         * semantics walk: the charaStates/sfxCalls at their steps —
         * the old form never registered the tick and the walk never
         * ticked once for the whole dump). dump_cs_tick guards on
         * dms.buf itself; the audio rows' tick is the no-op when no
         * program armed (sh1_audio_cutscene_tick's own g_csArmed
         * gate). */
        int cutsceneTick = (g_cutPlayer.dms.buf != NULL);
        if (cutsceneTick)
            sh1_audio_dump_tick_set(dump_cs_tick, NULL);
        int n = sh1_audio_dump(audioDumpPath, (float)audioDumpSec);
        if (cutsceneTick)
            sh1_audio_dump_tick_set(NULL, NULL);
        if (n > 0)
            LOG_INFO("[audio] dumped %d frames (%.2f s) to %s%s\n", n,
                   (float)n / 44100.0f, audioDumpPath,
                   cutsceneTick ? " (the cutscene timeline drove the rows)"
                                : "");
        else
            LOG_INFO("[audio] nothing to dump (no playable bed AND no BGM "
                   "song AND no cutscene program)\n");
        return 0;
    }
    /* ---- W77: the FIRE particle family (src/maps/common/particles/fire.c,
     * the MAP1_S05 / MAP3_S05 / MAP4_S01 boiler fires). Gated on the GLB's
     * SH1X.envEffects.effectTexFlag containing "Fire" (the --env-fx refresh
     * block) AND a known overlay binding (SH1X.env.overlay -> the verbatim
     * s_MapOverlayHdr_5C config); --fire forces it on for the overlay even
     * without the block (the test-render switch), --no-fire forces it off.
     * The seed is set BEFORE the init (the emitter start draws from it).
     * W179 (AQRM fire audit): the armed cutscene's fire HOLD. The engine's
     * MAP4_S01 boiler room has NO fire outside the cutscene's own lit —
     * the room never sets D_800C4414 bit 0 (the family's ACTIVE flag, set
     * only by the emitter start, fire.c:75), and map4_s01's ONLY
     * sharedFunc_800CAAD0_1_s05() call is the AQRM driver's case 0
     * (map4_s01_2.c:847). While ANY cutscene is armed in this room
     * (AQRM/AQSH1/SQSU all share the overlay — none of the other two
     * drivers lights it either), the boot fire is held OFF: every slot
     * stays FREE (the engine's all-zero buffer) until the walk's
     * fireStart row fires the driver's own config + emitter start. The
     * plain no-cutscene room render keeps the sustained stand-in (the
     * documented approximation, sh1_fire.c's boot note). */
    if (ovr.cut && sc.sh1x.fireOverlay == 2)
        sh1_fire_cutscene_hold();
    /* W199: the UFO family's own armed-cutscene hold — ANY cutscene armed
     * in a Channeling-Stone room stands the room-level POST-event
     * cadence down (the engine NEVER spawns the family outside the five
     * drivers' spawn steps, ufo.c:10-11; the non-UFO cutscenes in these
     * rooms have no saucers either — the engine's own law). The five UFO
     * drivers' own arm (the emitter seeding) rides the walk's
     * sh1_dms_driver_attach; this is the room-level gate alone. */
    if (ovr.cut && sc.sh1x.ufoOverlay >= 0)
        sh1_ufo_cutscene_hold();
    g_fireSeed = fireSeed;
    fire_init(&A.fire, sc.sh1x.fireOverlay);
    A.fire.enabled = sc.sh1x.hasEnvEffects && sc.sh1x.envFlagIsFire &&
                     sc.sh1x.fireOverlay >= 0;
    if (fireForced >= 0) A.fire.enabled = fireForced && sc.sh1x.fireOverlay >= 0;
#ifdef LIVELY_PLAYER
    g_lp_fire_forced = fireForced;   /* W77: the live scene switch re-applies the CLI verdict */
#endif
    if (A.fire.enabled || g_verbose)
    LOG_INFO("[fire] %s (SH1X.envEffects.effectTexFlag=%s, overlay=%s, buffer=%d, "
           "boot field_1=%d, seed=%u, sheet=%s)\n",
           A.fire.enabled ? "enabled" : "disabled",
           sc.sh1x.hasEnvEffects ? (sc.sh1x.envFlagIsFire ? "Fire" : "non-Fire") : "absent",
           sc.sh1x.fireOverlay == 0 ? "MAP1_S05" : sc.sh1x.fireOverlay == 1 ? "MAP3_S05" :
           sc.sh1x.fireOverlay == 2 ? "MAP4_S01" : "none",
           A.fire.count, g_fireBootMode, g_fireSeed,
           g_fireTexSrc ? "SH1X.fireTex" : "fire_tim_data.h");
    else
    LOG_INFO("[fire] disabled (effectTexFlag=%s, overlay=%s)\n",
           sc.sh1x.hasEnvEffects ? (sc.sh1x.envFlagIsFire ? "Fire" : "non-Fire") : "absent",
           sc.sh1x.fireOverlay < 0 ? "none" : "bound");
    /* ---- W82: the GLASS particle family (src/maps/common/particles/glass.c,
     * the MAP0_S01 cafe window / the MAP7_S01 Nowhere window). Gated on the
     * GLB's SH1X.envEffects.effectTexFlag == "Glass" AND a known overlay
     * binding (SH1X.env.overlay -> the verbatim break calls of the map's
     * cutscene); --glass forces it on (the test-render switch: the family
     * has no sustained emitter — the break is cutscene-gated, so an enabled
     * family fires the overlay's break(s) at the --glass-break tick), and
     * --no-glass forces it off. The seed is set BEFORE the init. */
    g_glassSeed = glassSeed;
    g_glassBreakT = glassBreakT;
    g_glassAtSet = glassAtSet;
    for (int c = 0; c < 3; c++) g_glassAt[c] = glassAt[c];
    /* W215 (glassvis): the armed cutscene's glass HOLD — the fire
     * family's W179 boot law. The engine fires the glass family ONLY
     * from the cutscene driver's own case body (sharedFunc_800CCB8C_
     * _0_s01 has exactly THREE call sites in the whole decomp:
     * map0_s01_events.c:688/:701 inside the CAFE2 driver + the
     * map7_s01 clock event — NO room-level path exists), so while ANY
     * cutscene is armed in a glass room the room-stand-in fixed-tick
     * heuristic (the W117 "no cutscene scripting" approximation) STANDS
     * DOWN: the walk's glassBreak rows own the break (CAFE2 steps
     * 15/17), and a glass-less driver of the same room (CAFE.DMS in
     * the cafe) fires NOTHING — the engine's own law. The plain
     * no-cutscene room render keeps the stand-in (the documented
     * preview approximation — and MAP7_S01's clock-event model, an
     * in-game interaction that cannot fire during a cutscene anyway). */
    if (ovr.cut && sc.sh1x.glassOverlay >= 0)
        sh1_glass_cutscene_hold(sc.sh1x.glassOverlay);
    glass_init(&A.glass, sc.sh1x.glassOverlay);
    /* W181 (S6): the BLOOD family (env_effects.c's func_8005F6B0/func_800625F4
     * + the drawers). The engine's particle buffer is GLOBAL — every map
     * carries the family; nothing fires until a cutscene row (the walk's
     * bloodSplash/bloodPool/bloodClear rows) or a combat hit (out of the
     * corpus scope) spawns one. */
    blood_init(&A.blood);
    /* W233 (family 2): func_8005E650 — the engine's own per-boot room
     * reset (GameBoot_InGameInit calls it right after the world/env
     * boot, game_boot.c:297, with the map overlay id): EVERY particle
     * slot freed (the UNFILTERED clear — stronger than the walk's
     * bloodClear rows, the type-filtered func_8005E70C), every
     * bloodSplat NO_VALUE, g_Particle_ActiveCount 0, D_800C4414 0, then
     * the overlay's initWorldObjects (the PoC's documented no-op — no
     * map-overlay world-object callbacks in the room-only rip). Runs
     * AFTER blood_init exactly like the engine's boot order. */
    sh1_blood_boot_reset(&A.blood);
    if (g_verbose)
    LOG_INFO("[blood] %s (buffer=%d, splats=%d, seed=%u)\n",
           A.blood.enabled ? "enabled" : "disabled",
           BLOOD_COUNT_MAX, A.blood.splatCount, g_bloodSeed);
    /* W93-E: the two glass bindings. The CAFE bind (MAP0_S01) rides the
     * env_effects.c:125-127 Glass row (EffectTextureFlag_Glass while
     * EventFlag_47 is unset -> the SH1X.envEffects block). The NOWHERE
     * bind (MAP7_S01) has NO env_effects row (Map_EffectTexturesLoad's
     * switch env_effects.c:120-169 carries no MapIdx_MAP7_S01) — the
     * family is compiled INTO the overlay itself (glass.c #included by
     * map7_s01_2.c:23; the Nowhere window break at map7_s01_2.c:962), so
     * the overlay binding alone arms it (the acid/smoke contract:
     * sh1_acid.c / sh1_smoke.c bind purely on SH1X.env.overlay). */
    A.glass.enabled = sc.sh1x.glassOverlay >= 0 &&
                      (sc.sh1x.glassOverlay == 1 ||
                       (sc.sh1x.hasEnvEffects && sc.sh1x.envFlagIsGlass));
    if (glassForced >= 0) A.glass.enabled = glassForced && sc.sh1x.glassOverlay >= 0;
    if (A.glass.enabled || g_verbose)
    LOG_INFO("[glass] %s (SH1X.envEffects.effectTexFlag=%s, overlay=%s, buffer=%d, "
           "seed=%u, breaks=%d @tick %d%s, sheet=%s)\n",
           A.glass.enabled ? "enabled" : "disabled",
           sc.sh1x.hasEnvEffects ? (sc.sh1x.envFlagIsGlass ? "Glass" : "non-Glass")
                                 : (sc.sh1x.glassOverlay == 1 ? "absent (MAP7_S01 overlay bind)" : "absent"),
           sc.sh1x.glassOverlay == 0 ? "MAP0_S01" : sc.sh1x.glassOverlay == 1 ? "MAP7_S01" : "none",
           A.glass.count, g_glassSeed, A.glass.nBreaks, A.glass.breakTick,
           g_glassAtSet ? " (debug --glass-at origin)" : "",
           g_glassTexSrc ? "SH1X.glassTex" : "glass_tim_data.h");
    else
    LOG_INFO("[glass] disabled (effectTexFlag=%s, overlay=%s)\n",
           sc.sh1x.hasEnvEffects ? (sc.sh1x.envFlagIsGlass ? "Glass" : "non-Glass") : "absent",
           sc.sh1x.glassOverlay == 0 ? "MAP0_S01" : sc.sh1x.glassOverlay == 1 ? "MAP7_S01" : "none");
#ifdef LIVELY_PLAYER
    g_lp_glass_forced = glassForced;   /* W82: the live scene switch re-applies the CLI verdict */
#endif
    /* ---- W83: the ACID particle family (acid.c — the MAP4_S03 Twinfeeler
     * / MAP4_S05 Floatstinger blood globs). Gated on the overlay binding
     * (SH1X.env.overlay -> the verbatim acid config); --acid forces it on
     * for the overlay (the test-render switch), --no-acid forces it off.
     * W87-k (F2): the debug staging globals (--acid-seed / -throw / -every
     * / -at / -to) are set BEFORE the init — the emitter start reads them
     * (the --glass seed discipline, v41-ENGFX bug 2). */
    g_acidSeed = acidSeed;
    g_acidThrowT = acidThrowT;
    g_acidEveryT = acidEveryT;
    g_acidAtSet = acidAtSet;
    for (int c = 0; c < 3; c++) g_acidAt[c] = acidAt[c];
    g_acidToSet = acidToSet;
    for (int c = 0; c < 3; c++) g_acidTo[c] = acidTo[c];
    acid_init(&A.acid, sc.sh1x.acidOverlay);
    A.acid.enabled = sc.sh1x.acidOverlay >= 0;
    if (acidForced >= 0) A.acid.enabled = acidForced && sc.sh1x.acidOverlay >= 0;
    /* the effective staged throw (acid_reset's own resolution, for the log) */
    {
        float fx = g_acidAtSet ? g_acidAt[0] : 0.0f;
        float fy = g_acidAtSet ? g_acidAt[1] : 1.5f;
        float fz = g_acidAtSet ? g_acidAt[2] : 0.0f;
        float tx = g_acidToSet ? g_acidTo[0] : fx;
        float ty = g_acidToSet ? g_acidTo[1] : fy - 1.0f;
        float tz = g_acidToSet ? g_acidTo[2] : fz - 3.0f;
        if (A.acid.enabled || g_verbose)
        LOG_INFO("[acid] %s (overlay=%s, buffer=%d, sheet=%s, seed=%u, throw t=%.3g s, "
               "every=%.3g s, at=(%.2f,%.2f,%.2f), to=(%.2f,%.2f,%.2f))\n",
               A.acid.enabled ? "enabled" : "disabled",
               sc.sh1x.acidOverlay == 0 ? "MAP4_S03" : sc.sh1x.acidOverlay == 1 ? "MAP4_S05" : "none",
               A.acid.count, g_acidTexSrc ? "SH1X.acidTex" : "acid_tim_data.h",
               g_acidSeed, g_acidThrowT, g_acidEveryT, fx, fy, fz, tx, ty, tz);
        else
        LOG_INFO("[acid] disabled (overlay=%s)\n",
               sc.sh1x.acidOverlay == 0 ? "MAP4_S03" : sc.sh1x.acidOverlay == 1 ? "MAP4_S05" : "none");
    }
#ifdef LIVELY_PLAYER
    g_lp_acid_forced = acidForced;     /* W83: same */
#endif
    /* ---- W83: the SMOKE particle family (smoke.c — the MAP1_S01 hand
     * statue / the MAP6_S04 parasite cutscene). --smoke/--no-smoke force.
     * W87-k (F2): --smoke-seed / --smoke-at wire the same way (the
     * emitter's verbatim origin stands unless --smoke-at overrides).
     * W197 (vfxwire): the armed cutscene's smoke HOLD. The engine's
     * MAP6_S04 room has NO smoke outside the AMUSE1 driver's own lit —
     * the room never sets D_800C4414 bit 1 (set only by
     * sharedFunc_800CB7F4_1_s01, smoke.c:43, whose one map6_s04 call is
     * func_800E7944's stage-0 block, map6_s04_2.c:4044). While ANY
     * cutscene is armed in this room (AMUSE1/AMUSE2/AMUSE2B/LOOKAR/PARK
     * share the overlay — only AMUSE1 lights it), the boot emitter is
     * held OFF (every slot FREE) until the walk's smokeStage rows fire
     * the driver's own stages. The plain no-cutscene room render keeps
     * the standing boot column (the documented approximation, the fire
     * family's own W179 law). */
    if (ovr.cut && sc.sh1x.smokeOverlay == 1)
        sh1_smoke_cutscene_hold();
    g_smokeSeed = smokeSeed;
    g_smokeAtSet = smokeAtSet;
    for (int c = 0; c < 3; c++) g_smokeAt[c] = smokeAt[c];
    smoke_init(&A.smoke, sc.sh1x.smokeOverlay);
    A.smoke.enabled = sc.sh1x.smokeOverlay >= 0;
    if (smokeForced >= 0) A.smoke.enabled = smokeForced && sc.sh1x.smokeOverlay >= 0;
    if (A.smoke.enabled || g_verbose)
    LOG_INFO("[smoke] %s (overlay=%s, buffer=%d, sheet=%s, seed=%u, at=(%.2f,%.2f,%.2f)%s)\n",
           A.smoke.enabled ? "enabled" : "disabled",
           sc.sh1x.smokeOverlay == 0 ? "MAP1_S01" : sc.sh1x.smokeOverlay == 1 ? "MAP6_S04" : "none",
           A.smoke.count, g_smokeTexSrc ? "SH1X.smokeTex" : "smoke_tim_data.h",
           g_smokeSeed,
           g_smokeAtSet ? smokeAt[0] : (float)(A.smoke.cfg.field_14 / 4096.0),
           g_smokeAtSet ? smokeAt[1] : (float)(-(double)A.smoke.cfg.field_8 / 4096.0),
           g_smokeAtSet ? smokeAt[2] : (float)(-(double)A.smoke.cfg.field_18 / 4096.0),
           g_smokeAtSet ? " (debug --smoke-at origin)" : " (the verbatim emitter origin)");
    else
    LOG_INFO("[smoke] disabled (overlay=%s)\n",
           sc.sh1x.smokeOverlay == 0 ? "MAP1_S01" : sc.sh1x.smokeOverlay == 1 ? "MAP6_S04" : "none");
#ifdef LIVELY_PLAYER
    g_lp_smoke_forced = smokeForced;    /* W83: same */
#endif
    /* ---- W102 A1-F2: the DROOL particle family (drool.c — MAP1_S05 the
     * Balkan classroom + MAP1_S06 the boiler basement, the Split Head's
     * drool; the W84 module's render wiring). Gated on the overlay binding
     * (SH1X.env.overlay -> sh1_scene.c's droolOverlay); --drool forces it
     * on for the overlay (the test-render switch), --no-drool forces it
     * off. The debug staging globals (the module's own defaults verbatim:
     * the strand window [0, 3) s, width class 0, the stationary speed /
     * heading 180 deg — the module header's documented stand-in) are set
     * BEFORE the init (the --glass seed discipline, v41-ENGFX bug 2). */
    g_droolSeed = droolSeed;
    g_droolAtSet = droolAtSet;
    for (int c = 0; c < 3; c++) g_droolAt[c] = droolAt[c];
    g_droolStrandT = droolStrandT;
    g_droolStrandCloseT = droolStrandCloseT;
    g_droolStrandWidth = droolStrandWidth;
    g_droolSpeed = (int32_t)droolSpeedL;
    g_droolHeading = (int32_t)droolHeadingL;
    drool_init(&A.drool, sc.sh1x.droolOverlay);
    A.drool.enabled = sc.sh1x.droolOverlay >= 0;
    if (droolForced >= 0) A.drool.enabled = droolForced && sc.sh1x.droolOverlay >= 0;
    if (A.drool.enabled || g_verbose)
    LOG_INFO("[drool] %s (overlay=%s, buffer=%d, sheet=%s, seed=%u, at=(%.2f,%.2f,%.2f), "
           "strand=[%.3g,%.3g) s width=%d, speed=%d heading=%d)\n",
           A.drool.enabled ? "enabled" : "disabled",
           sc.sh1x.droolOverlay == 0 ? "MAP1_S05" : sc.sh1x.droolOverlay == 1 ? "MAP1_S06" : "none",
           A.drool.count, "drool_tim_data.h (EF.TIM + BLD.TIM, verbatim)",
           g_droolSeed,
           g_droolAtSet ? droolAt[0] : 0.0f,
           g_droolAtSet ? droolAt[1] : 1.5f,
           g_droolAtSet ? droolAt[2] : 0.0f,
           g_droolStrandT, g_droolStrandCloseT, g_droolStrandWidth,
           g_droolSpeed, g_droolHeading);
    else
    LOG_INFO("[drool] disabled (overlay=%s)\n",
           sc.sh1x.droolOverlay == 0 ? "MAP1_S05" : sc.sh1x.droolOverlay == 1 ? "MAP1_S06" : "none");
    /* ---- W149: the UFO particle family (ufo.c — the ENBAN saucer sprite
     * of the five Channeling-Stone cutscenes: MAP1_S03, MAP4_S05, MAP5_S01,
     * MAP6_S01, MAP6_S02; the W148 census's C3 gap — the family was
     * catalog-only). Gated on the overlay binding (SH1X.env.overlay -> the
     * five map headers' func_B4 slot = sharedFunc_800CE688_1_s03); --ufo
     * forces it on for the overlay (the test-render switch), --no-ufo
     * forces it off. The staging globals are set BEFORE the init (the
     * --glass seed discipline, v41-ENGFX bug 2): --ufo-at pins the debug
     * emitter origin (the MAP1_S03/MAP5_S01/MAP6_S02 origins are the W199
     * disc-BIN recoveries — binary overlay .data, still outside the decomp
     * sources; MAP4_S05's (155,-16,28) and MAP6_S01's ring center
     * (-23,-1,18) are code-verbatim, the ring itself computed from the
     * recovered D_800D4114), --ufo-beam
     * arms the close-up variant (the step-8 call's arg3&1 — the full-
     * screen beam overlay + the bigger close-up sprite). */
    g_ufoSeed = ufoSeed;
    g_ufoAtSet = ufoAtSet;
    for (int c = 0; c < 3; c++) g_ufoAt[c] = ufoAt[c];
    ufo_init(&A.ufo, sc.sh1x.ufoOverlay);
    A.ufo.beam = ufoBeam;
    ufo_reset(&A.ufo);   /* rebind the emitter table to the --ufo-beam set */
    A.ufo.enabled = sc.sh1x.ufoOverlay >= 0;
    if (ufoForced >= 0) A.ufo.enabled = ufoForced && sc.sh1x.ufoOverlay >= 0;
    if (A.ufo.enabled || g_verbose)
    LOG_INFO("[ufo] %s (overlay=%s, buffer=%d, emitters=%d, sheet=%s, seed=%u, "
           "beam=%s, at=%s)\n",
           A.ufo.enabled ? "enabled" : "disabled",
           sc.sh1x.ufoOverlay == 0 ? "MAP1_S03" : sc.sh1x.ufoOverlay == 1 ? "MAP4_S05" :
           sc.sh1x.ufoOverlay == 2 ? "MAP5_S01" : sc.sh1x.ufoOverlay == 3 ? "MAP6_S01" :
           sc.sh1x.ufoOverlay == 4 ? "MAP6_S02" : "none",
           A.ufo.count, A.ufo.nEmitters,
           g_ufoTexSrc ? "SH1X.ufoTex" : "ufo_tim_data.h",
           g_ufoSeed,
           A.ufo.beam ? "on (the close-up arg3&1 variant)" : "off",
           A.ufo.atSet ? "(debug --ufo-at origin)" :
           A.ufo.nEmitters > 0 && A.ufo.em[0].binOnly ?
           "(.data origin recovered from the disc BIN — W199)" :
           "(the verbatim decomp emitter origin)");
    else
    LOG_INFO("[ufo] disabled (overlay=%s)\n",
           sc.sh1x.ufoOverlay == 0 ? "MAP1_S03" : sc.sh1x.ufoOverlay == 1 ? "MAP4_S05" :
           sc.sh1x.ufoOverlay == 2 ? "MAP5_S01" : sc.sh1x.ufoOverlay == 3 ? "MAP6_S01" :
           sc.sh1x.ufoOverlay == 4 ? "MAP6_S02" : "none");
    /* the env light anchors to the virtual camera (HERO, per the task
     * spec); establish the initial env state (the engine runs
     * Gfx_EffectsUpdate on the first frame; dt = 0 keeps the flashlight
     * ramp at its boot value)                                          */
    A.env.datumM = A.snow.datumM;
    {
        Quat q0 = quat_id();
        v3 p0 = {0, 0, 0};
        sh_env_tick(&A.env, 0, p0, q0);
        /* v43 (E-07-1): the engine's dt=0 frames are NOT 30Hz grid slots
         * (game_sys_states.c:118 forces g_DeltaTime=0 on the non-Gameplay
         * load/cutscene frames; every Gameplay frame pairs one dt=136
         * WorldEnv_Update with one particle update, game_sys_states.c:164,
         * 168). Keep the prime's dt=0 side effects but stop it consuming
         * slot 1: the first dt=136 env tick fires at t=1/30 exactly like
         * the snow grid and the shot paths. The t=0 light pose comes from
         * sh_env_sync_live's ticksDone==0 boot-frame call with the REAL
         * camera.                                                          */
        A.env.ticksDone = 0;
    }
    /* W143 (the owner's log prune): the boot env/weather banners are ONE
     * concise line each by default; the full decomp-cited engineering
     * dumps ride --verbose/-v (FOGPOC_VERBOSE).  The key facts that drive
     * a render (pair, fog distance, flashlight, lens flare, weather,
     * seed) stay in the default line — the prose does not. */
    LOG_INFO("engine env: pair {%d,%d}%s%s lensFlare=%d fog=%.1fm flash=%s(%d/4096) brightness=%d — --listmodes for the full table\n",
           SH_PRESET_DECOMP_IDX(bootPair0), SH_PRESET_DECOMP_IDX(bootPair1),
           A.env.night ? " (night boot)" : "",
           A.env.isFlashlightUnavailable ? " [flashlight unavailable — engine auto-off]" : "",
           A.env.lensFlareType,
           A.env.cur.effectsInfo.fogDistance / 4096.0,
           A.env.isFlashlightOn ? "ON" : "OFF",
           A.env.flashlightIntensity,
           A.env.screenBrightness);
    if (g_verbose)
    printf("engine env detail: fogColor=(%d,%d,%d) tintEff=(%d,%d,%d) wLI=%.2f\n"
           "  depthShift=%d nearQ8=%d farQ8=%d intensity=%d/4096%s\n"
           "  flashlight=%s (fade %d/4096)%s  lighting enum=%d\n"
           "  light anchor: HERO == the virtual camera (offsets verbatim)\n"
           "  N cycles: day {1,1} -> night {%d,%d} -> nightmare {%d,%d} -> day\n"
           "  user light (T7): %s%s rot (%.1f, %.1f) deg%s\n",
           A.env.fog.fogColor[0], A.env.fog.fogColor[1], A.env.fog.fogColor[2],
           A.env.fog.tintEff[0], A.env.fog.tintEff[1], A.env.fog.tintEff[2],
           A.env.field_20 / 4096.0,
           A.env.fog.depthShift, A.env.fog.nearQ8, A.env.fog.farQ8,
           A.env.fog.fogIntensity,
           fogForced == 0
               ? "  [DISABLED via --nofog (debug — engine fog is preset-field_E-driven)]"
               : "",
           A.env.isFlashlightOn ? "ON" : "OFF", A.env.flashlightIntensity,
           (A.env.night || !A.env.isFlashlightOn || !A.env.isFlashlightUnavailable)
               ? "" : "  [auto-off at first tick: identical pair -> engine "
                 "isFlashlightUnavailable (bodyprog_effects_8005E0DC.c:650)]",
           A.env.field_0,
           SH_PRESET_DECOMP_IDX(A.env.nightP0), SH_PRESET_DECOMP_IDX(A.env.nightP1),
           SH_PRESET_DECOMP_IDX(A.env.nightM0), SH_PRESET_DECOMP_IDX(A.env.nightM1),
           /* T7 (v35): the user-programmable light boot state */
           g_userLightMode == 1 ? "WORLD" :
           g_userLightMode == 2 ? "CAMERA+AHEAD" : "CAMERA anchor",
           g_userLightMode == 1
               ? "" : " (offsets/pos relative to the camera frame)",
           g_userLightRot[0], g_userLightRot[1],
           g_userLightHasRot ? "" : " (the verbatim -15deg default)");
    if (g_verbose) {
    printf("v13 mode selection: ALL 21 presets + %d authentic pairs interactive —\n"
           "  Tab on-screen browser (Up/Down + Enter, 0-9 jump) · [ ] cycle presets\n"
           "  · , . cycle authentic pairs · H HUD toggle · --preset N boot · --menu\n"
           "  · --no-hud  (every change = the verbatim Gfx_MapEnvSet path)\n",
           SH_PAIR_COUNT);
    }
    LOG_INFO("engine weather: %s seed=%u ground=%.3fm — W cycles snow(2)->rain(6)->none(0); --weather N boots the map-load recipe\n",
           A.snow.enabled ? "snow+rain stack armed (bank 450/300 per overlay: 450 on the MAP7_S03 endings room, 300 elsewhere — additive BG_ETC sprites)" : "off (--nosnow)",
           snowSeed, A.snow.datumM);
    if (g_verbose) {
    printf("weather detail: maps/particle.c (the per-overlay compile)\n"
           "  snow: bank %d flakes (WEATHER_PARTICLE_COUNT_MAX 450 on the\n"
           "  MAP7_S03 endings overlay, 300 on every other — particle.h:6-10),\n"
           "  SnowType_Heavy, density 3/tick, box +-5m L1 @ cam+3m fwd,\n"
           "  spawn y=-6m, 30Hz ticks, additive tpage-44 flakes from the EMBEDDED\n"
           "  BG_ETC CLUTs (768,96..103) + sprite (u0..7, v112..116)\n"
           "  v8 RAIN (Particle_RainDraw): streak/splash/drip prims from the\n"
           "  EMBEDDED BG_ETC rain sprite (u10..13, v112..128) + splash (u16..31)\n"
           "  + CLUTs (768,104..111); sharedFunc_800D0B18 + the 512-tick sine\n"
           "  cross-fade;\n"
           "  ground: Collision_SurfaceGet-equivalent probe (render mesh,\n"
           "  datum=%.3fm, 0.25m grid) -> flakes rest ON the surface (+2cm)\n",
           A.snow.countMax, A.snow.datumM);
    }

    A.R.sc = &sc; A.R.fog = &A.env.fog; A.R.env = &A.env; A.R.opts = opts;
    A.R.quantize = opts.ps1; A.R.dither = dither; A.R.fogEnabled = fogEnabled;
    A.R.fb_w = w; A.R.fb_h = h;
    A.R.enginePixScale = (float)w / 320.0f;   /* GTE SCREEN_WIDTH=320 grid */
    /* v21 FIX — the vertical lattice step is h/224: the engine's NTSC
     * PROGRESSIVE raster rows. game.h: SCREEN_WIDTH=320,
     * FRAMEBUFFER_HEIGHT_PROGRESSIVE=224; game_main.c:82 boots via
     * Screen_Init(SCREEN_WIDTH, false) -> gsScreenHeight=224, and BOTH
     * GsDISPENV.screen.h and GsDRAWENV.clip.h are set to 224
     * (screen_draw.c:42-43) — the drawing clip AND the display window
     * are 320x224. SetGeomScreen(gsScreenHeight)=224 (vc_util.c:22).
     * The v19 "h/240" reading assumed the reference capture stretched
     * the full 240-line field; a fresh alignment measurement shows the
     * reference 3D content fills the whole 640x360 frame with NO border
     * (cross-correlation flat within +/-2 px of dy=0) — i.e. the capture
     * stretched the 224-row DISPLAY AREA, whose lattice is h/224. A/B
     * render at 640x360 (h/240 vs h/224) is a statistical tie (MAD
     * 7.8163 vs 7.8253 — fence 15.387/15.407, ground 7.85/7.30, bush
     * 1.85/2.21), so the engine-truth grid wins. At native 320x224 this
     * yields exactly 1.0 (one output row per GTE screen row — the h/240
     * value 0.933 would have snapped vertices to a lattice COARSER than
     * the actual raster, which is wrong at the engine's own density).  */
    A.R.enginePixScaleY = (float)h / 224.0f;
    A.R.dbgItem = dbgItem; A.R.fpDump = fpDump;
    A.R.snowDump = snowDump;
    A.R.snow = A.snow.enabled ? &A.snow : NULL;
    A.R.fire = A.fire.enabled ? &A.fire : NULL;
    A.R.glass = A.glass.enabled ? &A.glass : NULL;
    A.R.drool = A.drool.enabled ? &A.drool : NULL;   /* W102 A1-F2 */
    A.R.ufo = A.ufo.enabled ? &A.ufo : NULL;           /* W149 */
    A.R.blood = A.blood.enabled ? &A.blood : NULL;   /* W181 (S6) */
    frame_alloc(&A.fb, w, h);
    A.argb = (uint32_t *)malloc((size_t)w * h * 4);
    A.play.t = tStart; A.play.speed = 1.0;
    A.play.sessionT = tStart;        /* v10: session clock starts at --t too */
    sc.sh1x.animsLastSessionT = tStart; /* v38-audit-A3: the --t boot prime
                                          * must be dt=0 (fresh pose), not a
                                          * clamped tStart jump */
    turn_init(&A.play.turn);
    A.duration = duration; A.maxFps = maxFps;
    snprintf(A.saveFinal, sizeof(A.saveFinal), "%s", saveFinal);
    A.ovr = ovr;

    if (benchmark) {
        int rc = run_benchmark(&A, benchFrames);
        if (fpDump) fclose(fpDump);
        if (snowDump) fclose(snowDump);
        if (g_lightDump) { fclose(g_lightDump); g_lightDump = NULL; }
        /* W186-G: the v27.2 ASAN exit-teardown parity — the deterministic-
         * shot exit (:8166-8177) frees the app-session buffers; this exit
         * (and --r2shot below) allocated the SAME A.fb/A.argb (:7632-7633)
         * and skipped them — LeakSanitizer reported all four (837490 bytes)
         * on every benchmark run. */
        free(A.argb);
        free(A.fb.rgb); free(A.fb.z);
        free(A.snow.gh); A.snow.gh = NULL;
        scene_free(&sc);
        camdat_free(&cd);
        return rc;
    }

    if (r2ShotSet) {
        /* ---- v23: the deterministic R2-view still (--r2shot). The engine
         * tick session from t=0 with the VIEW button HELD (extraViewMode
         * Self_View + extraViewCtrl Normal — the boot state above), the
         * pan input driven toward pan=YAW,PITCH at the engine's own rate
         * (22 q3_12/tick). Prints the achieved head offsets, the corrected
         * effective pan and the camera offset — the RESTRICTION PROOF. */
        Playback P;
        memset(&P, 0, sizeof(P));
        P.t = 0; P.speed = 1.0;
        turn_init(&P.turn);
        Snow Ss = A.snow;
        Ss.ticksDone = 0; Ss.lastTickT = 0;
        /* W77: the fire copy for the deterministic r2 shot */
        Fire Fs = A.fire;
        Fs.ticksDone = 0; Fs.lastTickT = 0;
        fire_reset(&Fs);
        /* W82: the glass copy for the deterministic r2 shot */
        Glass Gs = A.glass;
        Gs.ticksDone = 0; Gs.lastTickT = 0;
        glass_reset(&Gs);
        /* W83: the acid + smoke copies for the deterministic shot */
        Acid As = A.acid;
        As.ticksDone = 0; As.lastTickT = 0;
        acid_reset(&As);
        Smoke Sm = A.smoke;
        Sm.ticksDone = 0; Sm.lastTickT = 0;
        smoke_reset(&Sm);
        /* W102 A1-F2: the drool copy for the deterministic shot */
        Drool Dd = A.drool;
        Dd.ticksDone = 0; Dd.lastTickT = 0;
        drool_reset(&Dd);
        /* W149: the UFO copy for the deterministic shot */
        Ufo Us = A.ufo;
        Us.ticksDone = 0; Us.lastTickT = 0;
        ufo_reset(&Us);
        /* W181 (S6): the blood copy for the deterministic shot (the
         * family's pending-request queue is module-global — the walk's
         * rows still queue into the copy) */
        Blood Bd = A.blood;
        Bd.ticksDone = 0; Bd.lastTickT = 0;
        blood_reset(&Bd);
        /* v41-ENGFX bug 2: the CLI seed goes INTO the reset (the old
         * pre-reset assignment was clobbered by the default re-seed) */
        snow_reset_seed(&Ss, snowSeed);
        ShEnv Es = A.env;
        sh_env_reset(&Es, 0.0);
        /* W102 A3-F2 (the audit surface): the same --env-dump routing as the
         * --shot loop below — the r2shot path ticks THIS Es too. */
        Es.envDump = A.env.envDump;
        if (Es.envDump)
            fprintf(Es.envDump, "# r2shot t=%f\n", r2Shot.t);
        Renderer R = A.R;
        R.snow = Ss.enabled ? &Ss : NULL;
        R.fire = Fs.enabled ? &Fs : NULL;
        R.glass = Gs.enabled ? &Gs : NULL;
        R.acid = As.enabled ? &As : NULL;     /* W83 */
        R.smoke = Sm.enabled ? &Sm : NULL;    /* W83 */
        R.drool = Dd.enabled ? &Dd : NULL;    /* W102 A1-F2 */
        R.ufo = Us.enabled ? &Us : NULL;      /* W149 */
        R.blood = Bd.enabled ? &Bd : NULL;   /* W181 (S6) */
        R.env = &Es;
        R.fog = &Es.fog;
        R2View Vr = A.r2;
        Vr.held = 1;                    /* the view button held from t=0  */
        Vr.roads = sc.sh1x.camZones;    /* W194 (P2-1): the LIM_UP clamp's
         * road table — the booted GLB's SH1X.cameras.zones (NULL when the
         * GLB carries none: the clamp stays disarmed, the pre-W194 law) */
        CamPose cp, cpBody;
        memset(&cpBody, 0, sizeof(cpBody));
        int haveCp = 0;
        double tSim = 0;
        double lnDebt = 0.0;   /* W219: the family's per-tick advance debt (see the shots loop) */
        int32_t tgtYawQ = (int32_t)llround(r2Shot.panYawDeg / 360.0 * 4096.0);
        int32_t tgtPitchQ = (int32_t)llround(r2Shot.panPitchDeg / 360.0 * 4096.0);
sh1_worldobj_scene_bind(&sc);   /* W183-E1c: the gameplay-tick event machine's scene */
                while (tSim < r2Shot.t - 1e-12) {
            if (lnDebt > 0.0 && sh1_lightning_active())
                sh1_lightning_tick_sim((float)lnDebt);
            lnDebt = 0.0;
            /* W181: the domain-aware tick — a cutscene session (ovr.cut)
             * runs the PER-STEP cadence walk (the measured per-driver
             * grid through the engine's own ladder — the step the tick
             * starts in; W155's flat 68-Q12 nominal retired here); the
             * map session keeps the Gameplay 136-Q12 30 Hz grid
             * byte-identical (the grid advances at exactly 30.00 Hz
             * while the Q12-consuming laws take the engine's truncated
             * 136 per tick — 1/30 s = 136.53 Q12; the engine's own
             * 0.4% under-run is not modeled on the session clock, the
             * documented hybrid). */
            const double tickDt = sh1_dms_cutscene_domain(ovr.cut) ?
                                  sh1_dms_cutscene_step_dt(ovr.cut) : (1.0 / 30.0);
            if (tSim + tickDt > r2Shot.t + 1e-12) break;
            cp = playback_step(&P, track, tickDt, sc.bounds.diag,
                               ovr.useFixed ? &ovr : NULL);
            cpBody = cp;                /* the body (track) pose            */
            /* the scripted pan input: hold the direction toward the target
             * exactly like a held D-pad (the engine's per-tick read).
             * V45 K1-F1 companion: with the pan-mirror compensation in
             * r2view_tick (inL -> +dy, inR -> -dy), the synthetic driver
             * must press the key that ADDS toward the target — inL raises
             * headYaw now, so swap the two assignments. */
            Vr.inL = Vr.headYaw < tgtYawQ;
            Vr.inR = Vr.headYaw > tgtYawQ;
            Vr.inU = Vr.headPitch < tgtPitchQ;
            Vr.inD = Vr.headPitch > tgtPitchQ;
            r2view_tick(&Vr, &cp, R2_DT_Q12);
            if (Vr.active || Vr.returning) cp = r2view_pose(&Vr, &cp);
            /* W132-C3: the zone-driven lens flare — the --shot stills loop's
             * own per-tick resolve (the else-if (lensFlareFollowZone) arm
             * below, W94-E) on the r2shot walk too: the old loop painted
             * the boot flare type for the whole walk while --shot resolved
             * the zone. */
            if (!vcamOn && lensFlareFollowZone)
                Es.lensFlareType = vcam_zone_flare_follow(sc.sh1x.camZones, cp.pos);
            if (Ss.enabled) {
                if (ovr.useFixed)
                    snow_sync_live(&Ss, P.t, ovr.eye,
                                   v3_norm(v3_sub(ovr.target, ovr.eye)),
                                   track, &ovr);
                else
                    snow_sync_live(&Ss, P.t, cp.pos, cp.forward, track, NULL);
            }
            if (Fs.enabled) fire_sync_live(&Fs, P.t);
            if (Gs.enabled) glass_sync_live(&Gs, P.t);   /* W82 */
            if (As.enabled) acid_sync_live(&As, P.t);     /* W83 */
            if (Sm.enabled) smoke_sync_live(&Sm, P.t);    /* W83 */
            if (Dd.enabled) drool_sync_live(&Dd, P.t);    /* W102 A1-F2 */
            if (Us.enabled) ufo_sync_live(&Us, P.t);      /* W149 */
            if (Bd.enabled) blood_sync_live(&Bd, P.t);  /* W181 (S6) */
            sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
            sh_env_sync_live(&Es, P.t, cp.pos, cp.q, 0);
            fx_flare_walk_tick(&R, &cp); /* W60: the per-tick flare exec+ease */
            /* v43 (E-19/20-1): the four per-tick calls now run AFTER the
             * tSim advance — POST-advance, exactly like live_advance
             * (playback_step bumps sessionT FIRST, then the anims/water
             * read it; the frame drawn at the end of iteration k contains
             * the state after the k-th update, game_main.c:193-199). The
             * old PRE-increment pass left the shot anims one tick behind
             * the camera on every --r2shot render.
             * (GATE resolution: the V44 C-6 3rd arg &cp.pos KEPT — the
             * PR predated it.)                                            */
            tSim += tickDt;
            sh1x_anims_sync((Sh1x *)&R.sc->sh1x, tSim, &cp.pos);  /* v38: the session clock (the phase wraps) */
            fx_water_scroll_sync(&R.sc->sh1x, &Es, &cp); /* v34: scroll per tick */
            sh1x_water_ripple_tick((Sh1x *)&R.sc->sh1x, &Es, &cp); /* v37: ripple walk per tick */
            sh1x_waterfall_tick((Sh1x *)&R.sc->sh1x, &cp, tSim); /* v39 */
            lnDebt = tickDt;   /* W219: this tick's family advance — flushed at the next top */
            haveCp = 1;
        }
        if (!haveCp) {
            cp = playback_step(&P, track, 0.0, sc.bounds.diag,
                               ovr.useFixed ? &ovr : NULL);
            cpBody = cp;
        }
        if (Vr.active || Vr.returning) cp = r2view_pose(&Vr, &cp);
        sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
        sh_env_sync_live(&Es, P.t, cp.pos, cp.q, 0);
        sh1x_anims_sync((Sh1x *)&R.sc->sh1x, tSim, &cp.pos); /* v43: hold at the final session time (the in-loop call is post-advance, live parity; the V44 C-6 3rd arg kept) */
        Frame fb2; frame_alloc(&fb2, w, h);
        render_frame(&fb2, &R, &cp);
        lnDebt = 0.0;   /* W219: the bridge advanced the boundary tick — the debt is consumed */
        /* THE RESTRICTION PROOF (all values from the verbatim pipeline) */
        {
            int32_t hy = Vr.headYaw, hp = Vr.headPitch;
            int32_t corr = r2_idle_yaw_correct(hy);
            LOG_DBG("[r2shot] requested pan (%.2f, %.2f) deg\n",
                   r2Shot.panYawDeg, r2Shot.panPitchDeg);
            LOG_DBG("[r2shot] achieved head offsets: yaw %+.2f deg (bounds %+.2f/%+.2f), "
                   "pitch %+.2f deg (bound +-%.2f)\n",
                   (double)hy * 360.0 / 4096.0,
                   (double)R2_HEAD_YAW_MAX * 360.0 / 4096.0,
                   (double)R2_HEAD_YAW_MIN * 360.0 / 4096.0,
                   (double)hp * 360.0 / 4096.0, 7.7);
            LOG_DBG("[r2shot] Idle-branch corrected view pan: %+.2f deg "
                   "(dead zone 4 deg, 1/8 slope)\n",
                   (double)corr * 360.0 / 4096.0);
            LOG_DBG("[r2shot] view angles: yaw %+.2f pitch %+.2f deg; "
                   "cam offset (%.3f, %.3f, %.3f) m from the body head\n",
                   (double)Vr.viewYaw * 360.0 / 4096.0,
                   (double)Vr.viewPitch * 360.0 / 4096.0,
                   (double)Vr.camPos[0] / 4096.0 - (double)cpBody.pos.x,
                   (double)Vr.camPos[1] / 4096.0 - (double)cpBody.pos.y,
                   (double)Vr.camPos[2] / 4096.0 - (double)cpBody.pos.z);
            LOG_DBG("[r2shot] restricted-zone check: %s; effect rate %d/4096; "
                   "selfViewTimer %.3f s\n",
                   Vr.restricted ? "IN THR ZONE (view disabled)" : "clear",
                   Vr.effRate, (double)Vr.selfViewTimer / 4096.0);
        }
        char out[1024];
        if (cli_path_is_abs(r2Shot.file)) snprintf(out, sizeof(out), "%s", r2Shot.file);
        else snprintf(out, sizeof(out), "%s/%s", outdir, r2Shot.file);
        ensure_dir_simple(outdir);
        if (!write_frame_png(out, &fb2)) {   /* W78: the 4:3 presentation */
            LOG_ERR("failed to write %s\n", out); return 1;
        }
        LOG_INFO("wrote %s (t=%.3f, R2 view %s%s)\n", out, r2Shot.t,
               Vr.active ? "ACTIVE" : "inactive",
               g_presentW > 0 ? ", 4:3 presentation" : "");
        free(fb2.rgb); free(fb2.z);
        if (fpDump) fclose(fpDump);
        if (snowDump) fclose(snowDump);
        if (g_lightDump) { fclose(g_lightDump); g_lightDump = NULL; }
        /* W186-G: the v27.2 ASAN exit-teardown parity (the same law the
         * benchmark exit and the stills exit :8166-8177 now share) —
         * fb2 was freed above; A.argb/A.fb/A.snow.gh were leaked. */
        free(A.argb);
        free(A.fb.rgb); free(A.fb.z);
        free(A.snow.gh); A.snow.gh = NULL;
        scene_free(&sc);
        camdat_free(&cd);
        return 0;
    }

    if (wantWindow || nShots == 0) {
        /* default: REALTIME window; fall back to one deterministic shot
         * only when no window system is available (headless)            */
        if (run_realtime(&A, winW, winH)) {
            if (fpDump) fclose(fpDump);
            if (snowDump) fclose(snowDump);
            scene_free(&sc);
            camdat_free(&cd);
            return 0;
        }
        nShots = 1; shots[0].t = tStart; strcpy(shots[0].file, "shot_default.png");
    }

    /* ---- deterministic stills (v20: 30 Hz whole-tick lockstep): simulate
     * the engine's per-tick update session from t=0 (turn filter + snow +
     * env advancing TOGETHER in 1/30 tick steps), then render the tick
     * state the engine would still be displaying at the shot time —
     * bit-identical to the benchmark path and the live window           */
    Frame fb; frame_alloc(&fb, w, h);
    for (int i = 0; i < nShots; i++) {
        /* v38-audit-A4: per-shot engine-fresh state. The loop reuses sc
         * across shots; the anims (and the D_800AFDAC water counter)
         * previously carried shot i-1's state into shot i, so multi-shot
         * runs rendered ACCUMULATED anim time (shot 2 at t=6 showed ~8 s
         * of spin). Each shot now starts exactly as a fresh process
         * would. (Single-shot goldens: shot 0's state was already fresh —
         * byte-identical.) (R is declared below in this loop in THIS
         * engine's ordering; the scene lives in sc — what R.sc aliases.) */
        sh1x_anims_reset(&sc.sh1x);
        /* v40 audit (C-F2): multi-shot must ALSO invalidate the driver
         * bind — the R-restart path does (v38-audit-A1: driver 9
         * gravityScatter seeds its per-instance liveVy/liveVz/scatter
         * rolls inside sh1x_anims_bind, which ran once per scene via the
         * boundFor guard; restoring animsFresh without re-binding left
         * driver 9 reading ZERO live state — the beans teleport to the
         * room origin on shot 2+. V-c repro: a crafted gravityScatter
         * GLB, multi-shot (t=2,t=6) t=6 frame != solo t=6; equal with
         * this call. Shipped GLBs have no gravityScatter driver (the
         * defect is latent there) — goldens unchanged. */
        sh1x_anims_bind_invalidate();
        /* the per-shot GLOBALS the anim/water systems carry in-file: the
         * propAnim RNG stream (spinRng/waterfall/rattle draws), the
         * D_800AFDAC water counter, the lazy water-tile composite gate,
         * the belt-scroll accumulator, the TV-flicker pad and the eased
         * flare rate (v41-E2: shLensFlareDraw advances nowEffRate once
         * per render 10843-10845, so shot i>0 started from shot i-1's
         * smoothed rate) — so shot i is bit-identical to the same
         * `--shot t=T` run in a fresh process (single-shot runs: all
         * already at their boot values). */
        g_propRngSeed = 1u;
        g_flaresys.counter = 0;
        g_flaresys.nowEffRate = 0;
        g_flaresys.chaseKill = 0;   /* W102 V2: the carry joins the per-shot
                                       reset — defense-in-depth (every consuming
                                       paint already clears it; residue cannot
                                       reach a later paint — belt and braces) */
        g_waterTileEverUpdated = 0;
        g_sh1xBeltScroll = 0;
        g_tvpaint_pad = 0;
        g_userLightLineT = 0.0;   /* v49-audit (A2-4): the LINE travel clock
                                     — shot i must match a fresh --shot run */
        /* V47 (W10-E F-N2): the per-shot CUTSCENE fresh state. The loop
         * reuses g_cutPlayer + the cutscene UI statics + the mapmsg
         * singleton across shots (the driver ticks ride sh1x_anims_sync,
         * the UI advances in render_frame), so shot i>0 rendered shot
         * i-1's accumulated cutscene: a multi-shot t=16.5 showed the
         * ended state (msg 19 gone, the bars already retracted) — NOT
         * the solo t=16.5 frame. Each shot now re-enters the ARMED
         * state exactly like the boot arm (cutscene_arm_loaded's own
         * tail): the LIGH boot restore, the player init at the session
         * rate, the driver re-attach, the UI + anim-script resets, and
         * the map0_s00 case-0 boot chain (ForceShow + TimestepReset +
         * the one park tick + the Q12(3.0) black fade-in). Shot 0 is
         * already in this state — every call is idempotent at the armed
         * point, so the single-shot goldens stay byte-identical.       */
        if (ovr.cut) {
            sh1_cutscene_light_restore();
            cutscene_rewind();
            sh1_cutscene_ui_reset();
            sh1_cutscene_anim_script_reset();
            /* W134-A6/D2: the per-shot fresh state re-arms the cutscene's
             * OWN letterbox class (cutscene_arm_loaded's presentation boot —
             * the old form always re-ran the map0_s00 ForceShow+flag chain,
             * so a NONE/FADEIN/no-flag cutscene's shots re-armed the wrong
             * presentation) */
            sh1_cutscene_presentation_boot(g_cutPlayer.dms.path);
        }
        /* v41 (audit A-3): re-run the map-load ripple spawn AFTER the
         * seed reset — a fresh process consumed the 49 draws at scene
         * load (the Map_WorldObjectsInit stand-in above), so shot i's
         * engine-fresh state must land at the SAME stream position
         * (post-parse) before the first tick's other consumers. The
         * anims reset above restored seeded=0 (the animsFresh snapshot
         * predates the load-time spawn). */
        sh1x_water_ripple_spawn(&sc.sh1x);
        Playback P;
        memset(&P, 0, sizeof(P));
        P.t = 0; P.speed = 1.0;
        turn_init(&P.turn);
        Snow Ss = A.snow;                 /* copy the freshly-reset state  */
        Ss.ticksDone = 0; Ss.lastTickT = 0;
        /* W77: the fire copy for the deterministic shot */
        Fire Fs = A.fire;
        Fs.ticksDone = 0; Fs.lastTickT = 0;
        fire_reset(&Fs);
        /* W82: the glass copy for the deterministic shot */
        Glass Gs = A.glass;
        Gs.ticksDone = 0; Gs.lastTickT = 0;
        glass_reset(&Gs);
        /* W83: the acid + smoke copies for the deterministic shot */
        Acid As = A.acid;
        As.ticksDone = 0; As.lastTickT = 0;
        acid_reset(&As);
        Smoke Sm = A.smoke;
        Sm.ticksDone = 0; Sm.lastTickT = 0;
        smoke_reset(&Sm);
        /* W102 A1-F2: the drool copy for the deterministic shot */
        Drool Dd = A.drool;
        Dd.ticksDone = 0; Dd.lastTickT = 0;
        drool_reset(&Dd);
        /* W149: the UFO copy for the deterministic shot */
        Ufo Us = A.ufo;
        Us.ticksDone = 0; Us.lastTickT = 0;
        ufo_reset(&Us);
        /* W181 (S6): the blood copy for the deterministic shot (the
         * family's pending-request queue is module-global — the walk's
         * rows still queue into the copy) */
        Blood Bd = A.blood;
        Bd.ticksDone = 0; Bd.lastTickT = 0;
        blood_reset(&Bd);
        /* v41-ENGFX bug 2: the CLI seed goes INTO the reset (the old
         * pre-reset assignment was clobbered by the default re-seed) */
        snow_reset_seed(&Ss, snowSeed);
        ShEnv Es = A.env;                 /* fresh env simulation (v4)     */
        sh_env_reset(&Es, 0.0);
        /* W102 A3-F2 (the audit surface): the --env-dump CLI was
         * benchmark/live-only — the deterministic --shot path (the one the
         * A3 flashlight gates actually use) NULLed its dump copy, so
         * `--shot + --env-dump` wrote only the boot dt=0 prime line. The
         * shot's Es is the env that really ticks here (A.env never advances
         * past boot in a --shot-only run), so route the dump into it and
         * mark each shot's tick-grid restart (sh_env_reset zeroes
         * ticksDone per shot, the fresh-session sim). */
        Es.envDump = A.env.envDump;
        if (Es.envDump)
            fprintf(Es.envDump, "# shot %d t=%f\n", i, shots[i].t);
        Renderer R = A.R;
        R.snow = Ss.enabled ? &Ss : NULL;
        R.fire = Fs.enabled ? &Fs : NULL;
        R.glass = Gs.enabled ? &Gs : NULL;
        R.acid = As.enabled ? &As : NULL;     /* W83 */
        R.smoke = Sm.enabled ? &Sm : NULL;    /* W83 */
        R.drool = Dd.enabled ? &Dd : NULL;    /* W102 A1-F2 */
        R.ufo = Us.enabled ? &Us : NULL;      /* W149 */
        R.blood = Bd.enabled ? &Bd : NULL;   /* W181 (S6) */
        R.env = &Es;
        /* v8 FIX (latent v7 shot-path bug): R.fog must follow the SIMULATED
         * env (Es), not the boot-state A.env.fog. For every v7-reachable
         * pair the staleness was invisible (night pairs are black-fog with
         * fog off at full flashlight; day is fog-static), so all v7 goldens
         * stay byte-identical — but the v8 fog-relevant modes (preset 5's
         * dynamic fog, {13,13} dusk colors, {16,16} ...) need the LIVE
         * ramp/colors. The benchmark path (A.env ticked live + A.R.fog)
         * was already correct — this makes --shot match it exactly.       */
        R.fog = &Es.fog;
        /* W181: the domain-aware tick — a cutscene session (ovr.cut) runs
         * the PER-STEP CADENCE WALK: the measured per-driver, per-step
         * grid (the W180 S1 census, tools/driver_cadence.json) through
         * the engine's OWN dt ladder (68/136/204/273 Q12 at 1/2/3/4+
         * vblanks — the vCount law game_main.c:127-136/:287-295) — the
         * step the tick STARTS in (the walk advances the step inside
         * playback_step, exactly the engine's in-body
         * SysWork_StateStepIncrement; the next iteration consumes the
         * new step's dt). The flat 68-Q12 nominal (W155's 60.24 Hz
         * walk) is retired on this path; the map session keeps the
         * Gameplay 136-Q12 30 Hz grid — every map golden stays
         * byte-identical (30.00 Hz on the session clock; the Q12 laws
         * consume the engine's truncated 136 — see the hybrid note). The cutscene shot = the tick state the
         * engine displays at t — the frame drawn at tick k displays
         * for that step's vblanks ([k*dt, (k+1)*dt)), the same
         * whole-tick hold law. */
        CamPose cp;
        int haveCp = 0;
        /* v20 — fast-forward the playback session to the shot time on the
         * ENGINE'S WHOLE-TICK GRID. The camera (turn filter included), the
         * light pose and the snow advance together in whole ticks (the
         * engine tick, this session's own dt); a whole tick fires
         * only while it fits entirely inside the shot time — the engine
         * never renders a partial tick. The rendered shot = the tick
         * state the engine would still be displaying at the shot time
         * (the frame drawn at tick k displays for its own vblank
         * periods, i.e. the whole [k*dt, (k+1)*dt) interval) —
         * identical to the live window and the benchmark path under
         * the v20 lockstep.
         * v10 (retained): the terminator is the MONOTONIC session clock
         * (tSim), NOT the wrapping track phase — v9 keyed `tCur = P.t` on
         * the phase, so any shot time beyond one camtrack cycle (T =
         * 49.88 s here) looped FOREVER. The phase (P.t) still wraps
         * exactly like camtrack.html's tickPlayback — the camera is
         * authentic across the wrap, and the env/snow systems carry their
         * own wrap guards.                                                */
        double tSim = 0;                /* monotonic session seconds */
        /* W219 (render-freeze #2): the lightning family's per-tick advance
         * debt. The engine ticks the family's hook on EVERY game frame
         * (func_800E9874, map7_s03_3.c:8233-8252 — the walk's tick k
         * feeds the D_800ED8B0 rows, the hook advances the static family
         * for the SAME frame), but this fast-forward renders only the
         * shot boundary — the family advanced once per RUN at the old
         * render-bridge-only site, freezing every epilogue frame (the
         * world list never filled). The debt form: each whole tick's
         * advance is flushed at the NEXT iteration's top (the engine's
         * walk(k) -> family(k) -> walk(k+1) order preserved — the flush
         * lands after the previous tick's playback_step and before this
         * one); the loop's FINAL tick stays pending — the render bridge
         * (render_frame below) consumes it with the walk's stored clock
         * (sh1_lightning_set_dt), advancing+painting the boundary frame
         * exactly once, then the debt resets. */
        double lnDebt = 0.0;
sh1_worldobj_scene_bind(&sc);   /* W183-E1c: the gameplay-tick event machine's scene */
                while (tSim < shots[i].t - 1e-12) {
            if (lnDebt > 0.0 && sh1_lightning_active())
                sh1_lightning_tick_sim((float)lnDebt);
            lnDebt = 0.0;
            const double tickDt = sh1_dms_cutscene_domain(ovr.cut) ?
                                  sh1_dms_cutscene_step_dt(ovr.cut) : (1.0 / 30.0);
            if (tSim + tickDt > shots[i].t + 1e-12)
                break;                  /* partial tick: engine never renders it */
            cp = playback_step(&P, track, tickDt, sc.bounds.diag,
                               ovr.useFixed ? &ovr : NULL);
            /* W82: --vcam — the per-tick game camera on the same whole-tick
             * grid (vcExecCamera once per game tick, exactly live_advance) */
            if (vcamOn) {
                /* W103-C: tickDt is this tick's step (W181: the per-step
                 * cadence rung on a cutscene session, the nominal whole
                 * 1/30 tick on a map session — the deterministic paths
                 * identical) */
                cp = vcam_tick(vcam_global(), track, P.t, tickDt);
                if (lensFlareFollowRoad) Es.lensFlareType = vcam_lens_flare(vcam_global());
            } else if (lensFlareFollowZone) {
                /* W94-E: the zone-driven default — the verbatim zone resolve
                 * at the playback subject (this tick's authored camera —
                 * the game reads the zone at the character every frame,
                 * WorldEnv_Update effects.c:477) re-read per tick        */
                Es.lensFlareType = vcam_zone_flare_follow(sc.sh1x.camZones, cp.pos);
            }
            if (Ss.enabled) {
                if (ovr.useFixed)
                    snow_sync_live(&Ss, P.t, ovr.eye,
                                   v3_norm(v3_sub(ovr.target, ovr.eye)),
                                   track, &ovr);
                else
                    snow_sync_live(&Ss, P.t, cp.pos, cp.forward, track, NULL);
            }
            if (Fs.enabled) fire_sync_live(&Fs, P.t);
            if (Gs.enabled) glass_sync_live(&Gs, P.t);   /* W82 */
            if (As.enabled) acid_sync_live(&As, P.t);     /* W83 */
            if (Sm.enabled) smoke_sync_live(&Sm, P.t);    /* W83 */
            if (Dd.enabled) drool_sync_live(&Dd, P.t);    /* W102 A1-F2 */
            if (Us.enabled) ufo_sync_live(&Us, P.t);      /* W149 */
            if (Bd.enabled) blood_sync_live(&Bd, P.t);  /* W181 (S6) */
            sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
            sh_env_sync_live(&Es, P.t, cp.pos, cp.q, 0);
            fx_flare_walk_tick(&R, &cp); /* W60: the per-tick flare exec+ease */
            /* v43 (E-19/20-1): the four per-tick calls now run AFTER the
             * tSim advance — POST-advance, exactly like live_advance
             * (playback_step bumps sessionT FIRST, then the anims/water
             * read it; the frame drawn at the end of iteration k contains
             * the state after the k-th update, game_main.c:193-199). The
             * old PRE-increment pass left the shot anims one tick behind
             * the camera (k ticks of camera, k-1 of anims).
             * (GATE resolution: the V44 C-6 3rd arg &cp.pos KEPT.)        */
            tSim += tickDt;
            sh1x_anims_sync((Sh1x *)&R.sc->sh1x, tSim, &cp.pos);  /* v38: the session clock (the phase wraps) */
            fx_water_scroll_sync(&R.sc->sh1x, &Es, &cp); /* v34: scroll per tick */
            sh1x_water_ripple_tick((Sh1x *)&R.sc->sh1x, &Es, &cp); /* v37: ripple walk per tick */
            sh1x_waterfall_tick((Sh1x *)&R.sc->sh1x, &cp, tSim); /* v39 */
            lnDebt = tickDt;   /* W219: this tick's family advance — flushed at the next top */
            haveCp = 1;
        }
        if (!haveCp)
            cp = playback_step(&P, track, 0.0, sc.bounds.diag,
                               ovr.useFixed ? &ovr : NULL);  /* t=0: first-frame snap */
        else
            cp = playback_current_pose(&P, track,
                                       ovr.useFixed ? &ovr : NULL);
        /* W82: --vcam holds the last game-tick camera (the engine renders
         * nothing between ticks)                                          */
        if (vcamOn) vcam_held(vcam_global(), &cp);
        /* the held tick pose (bit-identical to the last playback_step) —
         * also covers the phase wrap/edge cases where the pose should be
         * re-read from the current phase rather than the stepped one      */
        sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
        sh_env_sync_live(&Es, P.t, cp.pos, cp.q, 0);
        sh1x_anims_sync((Sh1x *)&R.sc->sh1x, tSim, &cp.pos); /* v43: hold at the final session time (the in-loop call is post-advance, live parity; the V44 C-6 3rd arg kept) */
        if (getenv("FOGPOC_ENVRENDERDBG"))
            fprintf(stderr, "[envrenderdbg] tSim=%.6f ticksDone=%d fi=%d on=%d spot=%d "
                    "L28=(%d,%d,%d) Lpos=(%d,%d,%d) DQA=%d lensFlare=%d pairBoot=(%d,%d) "
                    "Ldir=(%d,%d,%d)\n",
                    tSim, Es.ticksDone, Es.flashlightIntensity, Es.isFlashlightOn,
                    Es.cur.effectsInfo.spotLightIntensity,
                    Es.light.field_28[0], Es.light.field_28[1], Es.light.field_28[2],
                    Es.light.pos[0], Es.light.pos[1], Es.light.pos[2], Es.light.dqa,
                    Es.lensFlareType, Es.env84[0].effectsInfo.spotLightIntensity,
                    Es.env84[1].effectsInfo.spotLightIntensity,
                    /* W130 (the lens-flare gate): the light DIRECTION —
                     * the func_8003F4DC product the zone's flare type
                     * drives in Directional rooms (the preset rot math,
                     * sh1_billboard.c:364-390; the zone-default containment
                     * is tools/tests/w94e_zone_flare_audit.mjs — the full
                     * law gate stays WORKLOG-REMAINS planned). */
                    Es.light.dir[0], Es.light.dir[1], Es.light.dir[2]);
        if (getenv("FOGPOC_POSEDUMP")) {
            fprintf(stderr, "[posedump] t=%.3f useFixed=%d eye=(%.3f, %.3f, %.3f) "
                    "fwd=(%.3f, %.3f, %.3f) fov=%.3f\n",
                    shots[i].t, ovr.useFixed, cp.pos.x, cp.pos.y, cp.pos.z,
                    cp.forward.x, cp.forward.y, cp.forward.z, cp.fovDeg);
        }
        render_frame(&fb, &R, &cp);
        lnDebt = 0.0;   /* W219: the bridge advanced the boundary tick — the debt is consumed */
        char out[1024];
        if (cli_path_is_abs(shots[i].file)) snprintf(out, sizeof(out), "%s", shots[i].file);
        else snprintf(out, sizeof(out), "%s/%s", outdir, shots[i].file);
        ensure_dir_simple(outdir);
        if (!write_frame_png(out, &fb)) {     /* W78: the 4:3 presentation */
            LOG_ERR("failed to write %s\n", out); return 1;
        }
        LOG_INFO("wrote %s (t=%.3f%s%s)\n", out, shots[i].t,
               ovr.useFixed ? " fixed-cam" : "",
               g_interlace ?
                   (g_presentW > 0 ? ", presented 4:3 (480i fields+weave)" :
                                    ", 480i fields+weave") :
                   (g_presentW > 0 ? ", presented 4:3 (320x224 raster)" : ""));
        if (vcamOn) vcam_report(vcam_global(), stdout);   /* W82 audit line */
    }
    if (fpDump) fclose(fpDump);
    if (snowDump) fclose(snowDump);
    if (g_lightDump) { fclose(g_lightDump); g_lightDump = NULL; }
    /* W130: the per-tick trace — closed at the deterministic-shot exit
     * (the trace lines were flushed per tick, so the file is complete
     * even on an abnormal path)                                        */
    if (vcamOn) vcam_trace_close(vcam_global());
    /* v27.2 (ASAN exit-teardown): the deterministic-shot path returns
     * without the realtime window — free the shot frame + the live-app
     * frame buffers it owns (A.fb/A.argb were allocated for the app
     * session; previously only freed implicitly at process exit). */
    free(fb.rgb); free(fb.z);
    free(A.argb);
    free(A.fb.rgb); free(A.fb.z);
    free(A.snow.gh);        /* v27.2: the snow ground heightmap      */
    A.snow.gh = NULL;
    scene_free(&sc);
    camdat_free(&cd);
    return 0;
}






