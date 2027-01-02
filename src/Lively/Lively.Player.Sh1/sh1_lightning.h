/* ========================================================================== */
/* sh1_lightning.h — THE map7_s03 FINALE LIGHTNING/STATIC FAMILY (W134-A5)    */
/*                                                                            */
/* The THIRD FX system the port never had: map7_s03's own lightning state     */
/* machine + strike spawners + the 16x6 POLY_G4 bolt mesh renderer + the      */
/* static families (static-on-Harry, the ground-static grid, the epilogue      */
/* D_800F4820/dolly overlay) + the D_800ED274 choreography table (extracted   */
/* VERBATIM from sh1_assets/VIN/MAP7_S03.BIN at the W120-A1 overlay law       */
/* offset VA - 0x800C9578, validated byte-exact against the decomp's own       */
/* const arrays D_800CC320[8]/D_800CC5C8[1]). All engine cites are             */
/* src/maps/map7_s03/map7_s03_3.c unless noted.                                */
/*                                                                            */
/* THE DRIVER SURFACE (the mission contract — small, driver-facing):          */
/*   sh1_lightning_state_set(state)  func_800E1788 — the state setter the      */
/*                                    finale drivers call: 1/2/3 the birth     */
/*                                    flashes (func_800E4714 c19/c22), 4 the   */
/*                                    continuous conversation strikes          */
/*                                    (func_800E70F0 case 0), 5 the god        */
/*                                    barrage (case 4), 7/8 the death          */
/*                                    strikes (func_800E7380 case 0/5).        */
/*   sh1_lightning_tick(dt, ctx)    func_800E1854 + the strike spawners +      */
/*                                    the beam draws + the bolt pool walk +    */
/*                                    the static families = the per-frame FX   */
/*                                    hook func_800E9874 (:8233-8252).        */
/*   sh1_lightning_static_on(on)    func_800DAD54 + func_800DB288 (the arm)    */
/*                                    + the per-frame func_800DB154 walk —     */
/*                                    the static-on-Harry 400-slot sprites.   */
/*   sh1_lightning_ground_static(on) func_800DD7D0 arm + D_800F4828 = 1 —     */
/*                                    the ground-static grid (the birth aura   */
/*                                    overlay, func_800E4714 case 25).         */
/*   sh1_lightning_reset()          func_800E16FC — the boot/leave init.       */
/*                                                                            */
/* THE PAINT SEAM: the gouraud QUAD path (the 16x6 bolt mesh + the strike       */
/* ribbons) calls the port's own fx blitter fx_blit_gouraud_tri directly       */
/* (sh1_lens_flare.c:428-528) — the fog_poc.c unity build includes this        */
/* file AFTER sh1_raster.c and sh1_lens_flare.c so the Frame + the blitter are  */
/* visible; the SPRITE path keeps the family-owned 4bpp ELAST sampler (the      */
/* snow/rain/fire precedent) over the port's fx_tri_covers_px/quantize8        */
/* kernels. The tick's renderctx is the Sh1LightningCtx (the paint target +    */
/* the world->screen view registers in the port's gte_build_view form (the     */
/* engine's GsWSMATRIX + SetGeomScreen feed) + the host-side actor data the    */
/* engine reads from the live game state (the god/Dahlia positions, Harry's   */
/* bone positions). Fill it per frame where the fx pass runs (after the OT    */
/* walk — the engine's own layering: the bolts AddPrim at org[z>>1], the       */
/* beams AddPrim at org[1], the static sprites at org[depth>>1]).             */
/* ========================================================================== */
#ifndef SH1_LIGHTNING_H
#define SH1_LIGHTNING_H

#ifdef __cplusplus
extern "C" {
#endif

/* the world->screen view registers — the renderer's ShGteView form
 * (src/sh1_render.c:361-384 gte_build_view): rt = the s16 Q12 view
 * rotation, camQ8 = the Q8 camera position in the ENGINE-AXES form
 * ((x, -y, -z)*256 of the world camera), h = H (SetGeomScreen, GTE px;
 * 224 NTSC). The module runs the engine's own per-vertex projection law
 * through src/sh1_gte.c's sh1_gte_rtps (the RTPS instruction port). */
typedef struct Sh1LightningCtx {
    unsigned char *rgb;      /* the paint target: w*h*3 (the Frame law) */
    int   w, h;              /* the raster size in PoC px               */
    short rt[3][3];          /* s16 Q12 view rotation                    */
    int   camQ8[3];          /* Q8 camera position                       */
    int   viewH;             /* H = SetGeomScreen (GTE px; 224 NTSC)     */
    int   dither;            /* the R->dither flag (the GPU dtd law)     */
    int   ps1;              /* the R->opts.ps1 flag (the quantize law —
                             * fx_blit_gouraud_tri/sprite_quad's quantize
                             * argument; the engine draws every bolt
                             * primitive DTE-ON, sh1_lens_flare.c:366-377) */

    /* ---- the host-side actor data (the live game-state reads) ---- */
    /* NPC_CHARA(4).position — THE GOD (Incubator) Q12 world; the state-5
     * barrage anchor + the func_800E2664/func_800E27D0 strike anchor. NULL
     * = the fixed god anchor D_800ED244 (139.7, 0, -99.2). */
    const int (*godPos)[3];
    /* NPC_CHARA(1).position — Dahlia, func_800E27D0's form-1 anchor
     * (arg2 != 0: the "every OTHER frame" bolt of the god barrage).
     * NULL = the D_800ED244 anchor too (the ritual-room centre). */
    const int (*dahliaPos)[3];
    /* D_800F4B30's feed — the god's bone world position (Q12), the states
     * 7/8 track (g_SysWork.npcBoneCoordBuffer[1].workm.t[], map7_s03_3.c:
     * 4688-4690/4700-4702). NULL = the godPos/D_800ED244 fallback. */
    const int (*godBonePos)[3];
    /* Harry's live bone world positions (Q12) — func_800DB154's
     * Vw_CoordHierarchyMatrixCompute feed (the static-on-Harry sprites
     * ride bones 1..17, map7_s03_3.c:2842-2852). NULL = the engine's
     * un-posed form (all bones at the D_800F3D58 anchor (64, 0, -64)). */
    const int (*heroBones)[3]; /* [18][3] (HarryBone_Count)             */
} Sh1LightningCtx;

/* ---- the stats probe (non-engine surface; the tests + the report use it) -- */
enum {
    SH1_LN_STAT_QUADS = 0,        /* gouraud quads blitted this tick      */
    SH1_LN_STAT_BEAM_QUADS,       /* of them: the 16x6 beam mesh quads    */
    SH1_LN_STAT_BOLT_QUADS,       /* of them: the strike-bolt pool quads  */
    SH1_LN_STAT_STATIC_SPRITES,  /* ELAST sprite quads painted this tick */
    SH1_LN_STAT_STRIKES,         /* DD738 bolt spawns since reset        */
    SH1_LN_STAT_FLASHES,         /* DBAE8 impact-flash gates passed       */
    SH1_LN_STAT_STATE,           /* D_800F4B40.field_0 (the live state)   */
    SH1_LN_STAT_BOLTS_ACTIVE     /* live pool slots                      */
};

void sh1_lightning_state_set(int state);
void sh1_lightning_tick(float dt, void *renderctx);
/* the fast-forward paths' per-tick advance (the engine's per-frame hook
 * on the whole-tick grid — the render bridge still owns the boundary
 * tick's advance+paint); see sh1_lightning.c's W219 block */
void sh1_lightning_tick_sim(float dt);
void sh1_lightning_static_on(int on);
void sh1_lightning_ground_static(int on);
void sh1_lightning_epilogue(int on, int step);   /* E37: D_800F4820 + the
                                   D_800ED8B0[step] dolly walk (the
                                   func_800E7380 case-5 arm + tail) */
/* W231: the E62CC arm-only surface — func_800E62CC's case-11 arm
 * (:6716-6720) + case-0 clear (:6624): the same D_800F4820 family
 * (interference + static pool) but NO D_800ED8B0 dolly feed (the
 * rows are func_800E7380's OWN tail, :7196-7220) */
void sh1_lightning_epilogue_arm(int on);
/* W227/W233: THE E62CC GOD-BIRTH STORM — func_800E62CC's own D_800F4820
 * tail (map7_s03_3.c:6935-7006): the D_800F4824 weather machine + the
 * D7D74 seeder, the D7D08 200-speck CA noise grid, the D_800ED7E0[step]
 * row walk and the D_800F4830 screen bolts. sh1_lightning_storm is the
 * walk's per-tick state feed (the LAST5 epilogue feed's mirror); the
 * grid_init/clear pair are the case-9 (:6695-6696, func_800D7E50 +
 * func_800D947C) and case-36 (:6879, func_800D7ED0) hooks; rng_seed is
 * the case-0 Rng_SetSeed(0) surface (:6626). */
void sh1_lightning_storm(int on, int step, int32_t timerQ12);
void sh1_lightning_storm_grid_init(const int32_t *posQ12);  /* NULL = the
                                   D_800ED244 anchor fallback (the inst
                                   list resolves NPC_CHARA(2)/Chara_Incubus
                                   at the sh1_dms.c dispatch) */
void sh1_lightning_storm_grid_clear(void);
void sh1_lightning_rng_seed(uint32_t seed);
void sh1_lightning_reset(void);
int  sh1_lightning_stats(int which);

/* W134-W2b (the walk's wiring): the driver-side frame hooks — the walk
 * stores its tick dt (the engine's fx runs on the game clock; the render
 * bridge consumes it), and the render site fast-path gates on active() */
void sh1_lightning_set_dt(double dt);
int  sh1_lightning_active(void);

#ifdef __cplusplus
}
#endif
#endif /* SH1_LIGHTNING_H */
