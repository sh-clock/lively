/* ========================================================================== */
/* sh1_gte.h — THE GTE FIXED-POINT VERTEX TRANSFORM: the public seam          */
/*                                                                            */
/* One function: sh1_gte_rtps() — the console's own per-vertex perspective   */
/* transform (the RTPS instruction), verbatim from swanstation's GTE core     */
/* (GPL-3; W185: the current tree's file is src/core/gte.c — the C port of    */
/* the upstream gte.cpp; the gte.cpp:NNN cites below carry the UPSTREAM      */
/* line numbers, re-verified against gte.c by the W185 differential).        */
/* driven on the register values the SHIPPED GAME feeds it.                    */
/*                                                                            */
/* The body lives in src/sh1_gte.c (the unity-build component fog_poc.c        */
/* #includes between sh1_env.c and sh1_billboard.c). This header is the       */
/* contract for the wiring consumer (transform_item2 in sh1_render.c):        */
/* every register input, in the game's own quantization, is documented below.  */
/* ========================================================================== */
#ifndef SH1_GTE_H
#define SH1_GTE_H

#include <stdint.h>

/* -------------------------------------------------------------------------- */
/* sh1_gte_rtps — RTPS (perspective transform single vertex) on explicit      */
/* register inputs. Body: swanstation gte.cpp:632-776 (RTPS), step-by-step    */
/* citations inline in sh1_gte.c.                                             */
/*                                                                            */
/*   vx,vy,vz  V0 — s16, the mesh vertex in Q8 world units (256 = 1 m)        */
/*   RT        the rotation matrix — s16 Q12 (1.3.12), 3x3                    */
/*   TR        the translation vector — s32 Q8 world units                    */
/*   H         the projection-plane distance — u16, GTE pixels (the           */
/*             SetGeomScreen value; 224 on the NTSC world path)                */
/*   ofx,ofy   OFX/OFY — s32 Q16.16 screen offsets (0 on the world path)     */
/*   lm,sf     the instruction bits (gte_types.h:171/:176): lm gates the IR    */
/*             saturation floor (0 => signed window [-0x8000,0x7FFF], 1 =>     */
/*             unsigned [0,0x7FFF]); sf picks the MAC shift (12 or 0).        */
/*             The shipped game encodes gte_rtps=0x4A180001 /                 */
/*             gte_rtpt=0x4A280030 (inline_no_dmpsx.h:8-18): sf=1, lm=0.      */
/*   out_xy    SXY2 — s16[2], the screen coords on the PS1 320x224 grid:      */
/*             OFX/OFY-relative (center at OFX>>16,OFY>>16), each component    */
/*             the MAC0 SAR 16 (arithmetic shift — floor toward -inf, NOT     */
/*             truncation toward zero: swanstation gte.cpp:698 `Sx >> 16` on  */
/*             int64) clamped to [-1024,1023].                              */
/*   sz_out    SZ3 — u16, z>>12 clamped to [0,0xFFFF] (the fog/depth feed).  */
/*                                                                            */
/* The SZ/SXY FIFO companions (SZ1..2, SXY0/1) are a consumer concern: the    */
/* game's gte_stsz3/gte_stsxy3c (func_80057B7C:537-538) read back the three   */
/* most recent pushes, which for the RTPT trio are just the three consecutive */
/* per-vertex outputs of this function.                                       */
/* -------------------------------------------------------------------------- */
void sh1_gte_rtps(int16_t vx, int16_t vy, int16_t vz,
                  const int16_t RT[3][3], const int32_t TR[3],
                  uint16_t H, int32_t ofx, int32_t ofy,
                  int lm, int sf,
                  int16_t out_xy[2], uint16_t *sz_out);

/* ========================================================================== */
/* THE REGISTER INPUTS, BIT-CORRECT — decomp-verified Q-formats (the findings) */
/* ========================================================================== */
/*                                                                            */
/* RT — s16 Q12 (1.3.12), saturated at every compose step.                    */
/*   The GTE register itself is int16_t[3][3] (swanstation gte_types.h:121) and */
/*   the Psy-Q MATRIX is { short m[3][3]; long t[3]; } (include/psyq/          */
/*   libgte.h:138-141). The world path's matrix is the VIEW matrix built by   */
/*   Vw_CoordToWorldAndViewMatrices (vw_calc.c:412-423) via                    */
/*   Vw_MultiplyAndTransformMatrix (vw_calc.c:264-280): per column,           */
/*   gte_ldclmv (inline_c.h:150-159) loads the s16 column into IR1..3,        */
/*   gte_rtir (=0x4A49E012, MVMVA mx=RT mv=IR tx=None sf=1 lm=0,              */
/*   inline_no_dmpsx.h:44-48) computes IR_i = clamp16(MAC_i >> 12) — the s16   */
/*   1.3.12 saturation — and gte_stclmv (inline_c.h:1148-1157) stores it.      */
/*   Call chain into the draw: WorldObjects_Draw (draw.c:557-580, the coord    */
/*   rotation built by Math_RotMatrixZxyNeg :577) -> WorldObjects_DrawStep     */
/*   (draw.c:611) -> func_80057090 (bodyprog_80056D8C.c:162) ->                */
/*   func_80057344 (:259) -> func_80057B7C (:509-603) whose :518-519 is       */
/*   SetRotMatrix(mat)/SetTransMatrix(mat) — the RT the GTE runs RTPT with.   */
/*                                                                            */
/* TR — s32 Q8 world units (256 = 1 m).                                       */
/*   GTE register int32_t[3] (gte_types.h:123). The camera translation is      */
/*   stored Q12_TO_Q8 (= >>4, fixed_point.h:399-400) in Vw_SetLookAtMatrix      */
/*   (vw_main.c:59-61); the object translation sits on the same Q8 world grid */
/*   (s_WorldObject position bitfields, world_object.h:27-38; the grid cell   */
/*   stride is 10240 = Q8(40 m) — CHUNK_SIZE 40.0f (formats/ipd.h:19) used  */
/*   as Q8(CHUNK_SIZE) in world/map.c:515-516; ipd2gltf.py:318-329            */
/*   SCALE/MAP_CELL). The view translation is composed by                    */
/*   Vw_CoordToWorldAndViewMatrices (vw_calc.c:415-417: worldMat.t -= cam t,   */
/*   Q8-Q8) and Vw_MultiplyAndTransformMatrix's tail (:277-279): gte_ldlvl     */
/*   (inline_c.h:112-117 — lwc2 into IR1..3: each s32 t component enters      */
/*   through the 16-bit IR registers, LOW 16 BITS KEPT — the console's own     */
/*   128 m camera-relative wrap) + gte_rtirtr (=0x4A498012, MVMVA mx=RT        */
/*   mv=IR tx=TR sf=1 lm=0, inline_no_dmpsx.h:74-78) + gte_stlvnl (inline_c.h */
/*   :1111-1117, swc2 $25/26/27 = MAC1..3, s32) — a Q12*Q8>>12 = Q8 s32.      */
/*                                                                            */
/* V (vx,vy,vz) — s16 Q8, the raw mesh vertices.                               */
/*   s_MeshHeader ships them as DVECTOR* verticesXy + s16* verticesZ          */
/*   (include/bodyprog/formats/model.h:48-59); func_800574D4                  */
/*   (bodyprog_80056D8C.c:264-301) copies them into the GTE scratch and       */
/*   func_80057B7C (:523-531, :554-560, :585-591) packs each trio for          */
/*   gte_ldv3c (inline_c.h:44; V0/V1/V2 = 3x s16 x,y,z). The GLB pipeline      */
/*   preserves them exactly: ipd2gltf.py:182 (the s16 x,y / s16 z layout),     */
/*   :286 pos = (x + 10240*cell, -y, -(z + 10240*cell))/256, :318             */
/*   SCALE = 1/256 — each GLB float is an exact integer/256 (15 significant   */
/*   bits in f32), so (int16_t)lrintf(v*256.0f) recovers the exact s16 Q8      */
/*   (the map-cell offset the ripper bakes into the GLB positions is a        */
/*   wiring-side concern, not a format one).                                  */
/*                                                                            */
/* H — u16 GTE pixels, 224 on the NTSC world path.                            */
/*   GTE register uint16_t (gte_types.h:132). The world path feeds it         */
/*   SetGeomScreen(SCREEN_GEOM_DIST) (vcInitCamera vc_util.c:22; per frame    */
/*   vcExecCamera vc_main.c:314) where SCREEN_GEOM_DIST = g_GameWork.         */
/*   gsScreenHeight (screen/data.h:43-50) = FRAMEBUFFER_HEIGHT_PROGRESSIVE    */
/*   = 224 (data.h:14-18, set at draw.c:35) on the 320x224 progressive grid.  */
/*                                                                            */
/* OFX/OFY — s32 Q16.16, ZERO on the world path.                              */
/*   GTE registers int32_t (gte_types.h:130-131); the hardware folds them in  */
/*   before the >>16 (Sx = UNR*IR1 + OFX, swanstation gte.cpp:691/:695). The   */
/*   world path NEVER calls SetGeomOffset — the only decomp callers are the   */
/*   item-inspection screen (camera.c:210) and the light/fog overlay passes   */
/*   which save+restore around themselves (bodyprog_80056D8C.c:357-362 read,   */
/*   set -1024,-1024/H=16, :461-462 restore; bodyprog_80055028.c:668-669/     */
/*   :716-717; bodyprog_80056D8C.c:1665-1666/:1754-1755). InitGeom at boot     */
/*   (game_main.c:154) zeroes the geometry environment, so on the RTPT path   */
/*   OFX=OFY=0 and SXY2 is CENTER-relative (screen center 160,112 enters at    */
/*   raster time, exactly like gte_snap_screen's callers).                    */
/*                                                                            */
/* Outputs.                                                                   */
/*   SXY2: s16[2] — MAC0 = UNR*IR + OFX (OFY) then SAR 16 — an ARITHMETIC      */
/*   shift = floor toward -inf (the R2 discriminators: Sy = 3584*-5 = -17920  */
/*   floors to -1 where trunc-toward-zero gives 0, and Sy = 0x1FFFF*-5 =     */
/*   -655355 floors to -10 where trunc gives -9; no +0x8000 rounding;          */
/*   swanstation gte.cpp:698 `int32_t(Sx >> 16)` on int64) — then the         */
/*   [-1024,1023] clamp per component (swanstation gte.cpp:698 + :353-380).   */
/*   SZ3: u16 — z>>12 clamped to [0,0xFFFF] (swanstation gte.cpp:659 +        */
/*   :382-399). This is the value the game's fog feed consumes:                */
/*   bodyprog_80056D8C.c:565-567 — sz < (1<<fog.depthShift) ?                  */
/*   fogRamp[(sz << 7) >> fog.depthShift] : 0xFF.                             */
/*   W126-B caveat — the game's readback is S16, not u16: gte_stsz3's          */
/*   swc2 destinations are the scratch MATRIX's short slots                    */
/*   (bodyprog_80056D8C.c:538; inline_c.h:1048-1054) and the copy target       */
/*   field_18C is s16[99] (bodyprog_80056D8C.h:12).  A console SZ3 >=          */
/*   0x8000 (view depth >= 128 m Q8) therefore reaches BOTH the fog feed       */
/*   (:565-567) and the :707-718 keep-the-max OTZ as a NEGATIVE value:         */
/*   the fog takes the (neg < (1<<shift)) branch into an OOB                   */
/*   fogRamp[(neg<<7)>>shift] read (deterministic garbage off the adjacent     */
/*   struct — NOT this engine's 255), and the OTZ MAX IGNORES the wrapped      */
/*   far vertex (a >=128 m mixed quad is DRAWN on console, culled here).       */
/*   The PoC consumers take the u16 view (sh1_render.c:338 + the MAX-vertex    */
/*   slab :2190-2193, sh1_fog.c:109-113 engine_fog_vertex, sh1_water.c:       */
/*   :693-695/:1421-1427/:1736-1750 gte_rtps_world) — a documented >=128 m     */
/*   boundary divergence; the shipped chunks are 40 m-local so the class       */
/*   is unreachable on the corpus (the W126-B hostile audit's verdict:         */
/*   law-level divergence REAL, shipped-data exposure ~nil).                   */
/* ========================================================================== */

/* R2 AUDIT (R2_Agent_c2_GteFixedPoint): the four GTE fixed-point laws were   */
/* re-diffed against the ACTUAL swanstation source compiled natively as an  */
/* oracle (the real gte.cpp bodies, no transcription):                        */
/*   (1) UNR reciprocal saturation — gte.cpp:414-460 (rhs*2 <= lhs ->        */
/*       0x1FFFF at :416-420; min(0x1FFFF) at :459)                          */
/*   (2) the s16 matrix-element law — the IR123 window [-0x8000,0x7FFF]     */
/*       (gte.cpp:23-24) through TruncateAndSetIR (:93-126) at every        */
/*       MVMVA/rtir compose store (:462-511); the RT register itself is      */
/*       int16_t[3][3] (gte_types.h:121) and register writes store the        */
/*       16-bit halves as-is (WriteRegister :328-333) — the saturation is     */
/*       the compose's IR window, which is what the PoC's compose runs       */
/*       (clamp16)                                                            */
/*   (3) the shift law — SAR 12 / SAR 16 = arithmetic shift = floor toward   */
/*       -inf on negatives (gte.cpp:88 `value >>= shift`, :698                */
/*       `Sx >> 16`) — NOT truncation toward zero and NOT rounding           */
/*   (4) the saturation windows — PushSXY [-1024,1023] (:353-380), PushSZ   */
/*       [0,0xFFFF] (:382-399), SetOTZ [0,0xFFFF] (:337-351); the game's     */
/*       own consumption: Gfx_MeshDraw bodyprog_80056D8C.c:707-734 (OTZ =    */
/*       MAX of 4 SZ; <=0 skip; <=32 -> 32; > field_1C skip) + the addPrim   */
/*       bucket sites :856/:859/:863/:865/:874-875/:993 (the enum-0 mirrors  */
/*       :1159-1175/:1317/:1408) — addPrim(&tag[(OTZ >> otShift) >> 2]).     */
/*       Result: 589,824 UNR cases + 400,000                                */
/*       randomized RTPS register sets (sf in {0,1}, lm in {0,1}) + all      */
/*       four laws' targeted corners: 0 mismatches — the TU was already     */
/*       behaviorally identical on every law; only this header's wording      */
/*       was tightened to the exact verified SAR/floor semantics (the        */
/*       earlier "TRUNCATION" wording was imprecise). Zero code-path change.  */

#endif /* SH1_GTE_H */
