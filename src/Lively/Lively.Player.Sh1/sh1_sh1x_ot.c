#include "sh1_log.h" /* W155: the canonical log law */
/* ==================================================================== */
/* v24 — SH1X: the OT layer bases + the WorldMap_Draw painter window     */
/* come from the GLB's scenes[0].extras.SH1X (the verbatim IPD payload   */
/* emitted by tools/ipd2gltf.py v14+; docs/SH1X_EXTRAS_SCHEMA.md).        */
/*                                                                      */
/* func_80057090 (bodyprog_80056D8C.c:129-165): every model's quads are  */
/* addPrim'd through `otTag = &arg1->org[func_800571D0(modelHdr->       */
/* field_B_1)]` — i.e. the OT bucket index is  BASE + (zQ8 >> 3), with   */
/* the per-model BASE from the s_ModelHeader::field_B_1 bits of the     */
/* room's IPD (func_800571D0: 0->2, 1->0, 2->4, 3->33, 4->66, 5->99).   */
/* Gfx_BillboardDraw adds at org[z>>3] with NO base (billboards + snow  */
/* flakes ride the base-0 section).                                     */
/* v16's IPD_MODEL_LAYERS was a THRF9FD-only hardcoded name table — it   */
/* flattened every other room's models to the default base 2 (the       */
/* HP0003 poster flicker). v24 reads the per-object ot_base the          */
/* converter emits on every instance/mesh node extras, and the          */
/* subcell/modelOrder/buffer/instance/billboard draw WINDOW from the     */
/* scene-level SH1X container — WorldMap_Draw verbatim for ANY room.    */
/* ==================================================================== */

/* W130: the TEXWINDOW register decode lives in sh1_raster.c (below this
 * component in the unity TU) — the forward seam so the rawTex parse can
 * DERIVE the twin masks from the register word (sh1_gpu_texwindow — the
 * verbatim SetTextureWindow port, gpu.cpp:1480-1499).                     */
void sh1_gpu_texwindow(uint32_t value,
                       uint8_t *andX, uint8_t *orX,
                       uint8_t *andY, uint8_t *orY);

/* func_800571D0 — verbatim base table (kept: the extras fallback for
 * pre-SH1X GLBs reconstructs base from field_B_1 when present) */
static int sh_ot_base_of_field(int fieldB1) {
    switch (fieldB1) {
        default: case 0: return 2;
        case 1: return 0;
        case 2: return 4;
        case 3: return 33;
        case 4: return 66;
        case 5: return 99;
    }
}

/* v24: the node's own extras carry the engine ot_base (converter v14+:
 * {"ot_base": N, "field_B_1": b, "SH1X": {...}} on every instance/mesh
 * node; billboards {"ot_base": 0, "billboard": true}). Legacy GLBs
 * (v11-v13 extras {ot_base, field_B_1} on some nodes) still resolve; the
 * old NAME TABLE is gone — the fallback is base 2 (field_B_1=0), exactly
 * the engine default for an un-tabled model name. */
static int sh_node_ot_base(const JValue *node) {
    const JValue *ex = jget(node, "extras");
    if (ex) {
        int ob = jint(ex, "ot_base", -1);
        if (ob >= 0) return ob;
        int fb = jint(ex, "field_B_1", -1);
        if (fb >= 0) return sh_ot_base_of_field(fb);
    }
    return 2;   /* engine default: field_B_1 = 0 -> base 2 */
}


/* walk a mesh node (recursive; composes transforms) */
static void glb_walk_node(Glb *g, const JValue *nodes, int nodeIdx, mat4 parent,
                          SceneBuild *sb, const JValue *meshes, int depth,
                          int *path, int pathLen) {
    const JValue *node = jat(nodes, nodeIdx);
    if (!node) return;
    /* W189-M (the W176 OOM law): a growable buffer already refused — the
     * load will be rejected by scene_load_glb_q's sb.failed check right
     * after the walk; stop the recursion instead of walking the rest of
     * the tree with every push no-op'ing. */
    if (sb->failed) return;
    /* W55 (a1q-F1): the glTF 2.0 node hierarchy MUST be acyclic (spec §5.24
     * nodes; the official glTF validator's NODE_CYCLIC) — a malformed
     * <room>.glb whose children indices close a cycle (A a child of B, B a
     * child of A) recursed here until the stack exhausted (SEGV), reachable
     * through BOTH the main --glb load AND the silent mapLink neighbor
     * probe (sh1x_load_neighbors loads every <room>.glb next to the active
     * room — the same crafted-neighbor-GLB class as V42 D-5 / v27.2 C-D2,
     * both fixed for ASan-proven SEGVs). Depth-cap the walk at the same 64
     * the file's JSON parser uses (jparse_value); every legit rip tree is
     * <= 4 deep (root -> instance -> mesh), so nothing real is clipped. */
    if (depth > 64) return;
    /* W65 (hostile battery): the depth cap alone does NOT terminate a
     * cycle's PATH EXPLOSION — a mutual A<->B cycle keeps every original
     * child list intact, so the walk re-emits the whole subtree on every
     * path down to depth 64 (branch^64 appends — observed as unbounded
     * memory growth / OOM-SIGKILL on the cyclic hostile mutants, identical
     * pre- and post-W63). Per-path ANCESTOR membership now cuts the cycle:
     * a node is skipped only when it is its OWN ANCESTOR on this path, so a
     * legit multi-parent DAG (a node shared by several parents — legal in
     * glTF 2.0) still renders on every path, and any true cycle (every
     * cycle revisits an ancestor) terminates. The residual hostile class
     * (an ACYCLIC wide DAG of depth 64) stays depth-capped exactly as W55
     * accepted it. path[] holds <= 65 indices (depth 0..64). */
    for (int i = 0; i < pathLen; i++)
        if (path[i] == nodeIdx) return;
    path[pathLen] = nodeIdx;
    mat4 local = node_matrix(node);
    mat4 world = mat4_mul(&parent, &local);
    int meshIdx = jint(node, "mesh", -1);
    const JValue *mesh = jat(meshes, meshIdx);
    const char *nodeName = jstr(node, "name", "");
    int nodeOtBase = sh_node_ot_base(node);   /* v24: extras ot_base     */
    /* v24: the node extras also tag WHICH model buffer this instance
     * belongs to (converter emits SH1X.buffer on every instance node) —
     * used by the WorldMap_Draw window at render. add_seq was DROPPED
     * v48 RIP-8 (D4-5) (ipd2gltf.py:9785-9790 — W186-I re-pointed from the
     * rotted :9417); the tolerant -1 parse stays
     * for old GLBs (never read) — the draw order is the emission order
     * (sh1x["render"]["addOrder"]).                                     */
    const JValue *ex = jget(node, "extras");
    const JValue *sx = ex ? jget(ex, "SH1X") : NULL;
    int nodeBuffer = sx ? jint(sx, "buffer", -1) : -1;
    int nodeAddSeq = sx ? jint(sx, "add_seq", -1) : -1;
    int nodeIsBillboard = ex ? jbool(ex, "billboard", 0) : 0;
    /* v27.2: posed-node tags (the ripper's propAnimPosed emission): the
     * AUTHORITATIVE per-instance index (the emission order — beats the
     * distance-rank for tight clusters like the 16 beans) + the
     * cutsceneOnly visibility contract. */
    int nodePosedInst = ex ? jint(ex, "animInst", -1) : -1;
    int nodeCutsceneOnly = ex ? jintb(ex, "cutsceneOnly", 0) : 0;
    if (mesh) {
        const JValue *prims = jarr(mesh, "primitives");
        int np = jcount(prims);
        for (int p = 0; p < np; p++) {
            const JValue *prim = jat(prims, p);
            const JValue *attrs = jget(prim, "attributes");
            if (!attrs) continue;
            int posAcc = jint(attrs, "POSITION", -1);
            int uvAcc = jint(attrs, "TEXCOORD_0", -1);
            int nrmAcc = jint(attrs, "NORMAL", -1);
            if (posAcc < 0 || uvAcc < 0) continue;      /* need both */
            AccView pos, uv, nrm;
            if (!glb_accessor(g, posAcc, &pos) || !glb_accessor(g, uvAcc, &uv)) continue;
            if (pos.count != uv.count || pos.comps != 3 || uv.comps != 2) continue;
            int haveNrm = (nrmAcc >= 0 && glb_accessor(g, nrmAcc, &nrm) &&
                           nrm.count == pos.count && nrm.comps == 3);
            int matIdx = jint(prim, "material", -1);
            int idxAcc = jint(prim, "indices", -1);
            DrawItem item;
            item.matIdx = matIdx;
            item.model = world;
            snprintf(item.name, sizeof(item.name), "%s", nodeName);
            item.otBase = nodeOtBase;
            item.buffer = nodeBuffer;      /* v24: SH1X.buffer (-1 = n/a)  */
            /* W167b: the node's model-instance index — resolved to the
             * instance's console MATRIX.t below (the GTE feed anchor). */
            item.objIdx = sx ? jint(sx, "objIdx", -1) : -1;
            item.addSeq = nodeAddSeq;      /* v24: engine add slot         */
            item.isBillboard = nodeIsBillboard;
            item.animIdx = -1;   /* v26.3: bound in sh1x_anims_bind */
            /* W186-E: the uninit-copy guard — animInst/instAnchor[]/
             * hasInstAnchor were the ONLY DrawItem fields glb_walk_node
             * never wrote before sb_push_item's struct copy carried
             * them (stack garbage into the item buffer). Every current
             * read is gated (animInst under animIdx >= 0 — the bind
             * pass at sh1_render.c:2537-2538/:2562-2563/:2592-2593 writes
             * both; the anchor pass zeroes hasInstAnchor for every item at
             * :716 and sh1_render.c:1004 reads under it), so this changes no
             * behavior today — but the values were garbage-by-luck, and
             * the neighbor path (:892-893) already inits animIdx/animInst
             * explicitly. Zeros = the gated-off semantics of all three. */
            item.animInst = 0;
            item.hasInstAnchor = 0;
            item.instAnchor[0] = 0.0f; item.instAnchor[1] = 0.0f; item.instAnchor[2] = 0.0f;
            item.posedInst = nodePosedInst;   /* v27.2                  */
            item.cutsceneOnly = nodeCutsceneOnly; /* v27.2               */
            item.nbMerged = 0;   /* v43 (E-03-1/E-03-2): native item      */
            item.vbase = (int)(sb->n / 8);
            item.ibase = (int)sb->in;
            for (int i = 0; i < pos.count; i++) {
                float nx = 0, ny = 0, nz = 0;
                if (haveNrm) {
                    nx = (float)acc_get(&nrm, i, 0);
                    ny = (float)acc_get(&nrm, i, 1);
                    nz = (float)acc_get(&nrm, i, 2);
                }
                sb_push_vert(sb,
                    (float)acc_get(&pos, i, 0), (float)acc_get(&pos, i, 1),
                    (float)acc_get(&pos, i, 2),
                    (float)acc_get(&uv, i, 0), (float)acc_get(&uv, i, 1),
                    nx, ny, nz);
            }
            item.vcount = pos.count;
            if (idxAcc >= 0) {
                AccView idx;
                if (glb_accessor(g, idxAcc, &idx) && idx.comps == 1) {
                    for (int i = 0; i < idx.count; i++)
                        sb_push_idx(sb, (uint32_t)acc_get(&idx, i, 0));
                }
            } else {
                for (int i = 0; i < pos.count; i++)
                    sb_push_idx(sb, (uint32_t)i);       /* non-indexed */
            }
            item.icount = (int)(sb->in - (size_t)item.ibase);
            sb_push_item(sb, item);
        }
    }
    const JValue *children = jarr(node, "children");
    int nc = jcount(children);
    for (int c = 0; c < nc; c++) {
        /* W189-F: the raw (int)jat(...)->num was the unguarded C11
         * 6.3.1.4 cast class (hostile "children":[1e999] -> strtod inf
         * -> (int)inf UB — UBSAN float-cast-overflow on this line), and
         * the element type was unchecked. jint's law for array
         * elements — strict JV_NUM + jd2i — keeps every well-formed
         * index bit-identical (jd2i == (int) wherever (int) is
         * defined) and sends every hostile one to INT_MIN, the x86-64
         * cvttsd2si "integer indefinite" every validated build
         * produced there (jat NULL -> the benign skip). */
        const JValue *ch = jat(children, c);
        if (ch && ch->type == JV_NUM)
            glb_walk_node(g, nodes, jd2i(ch->num), world, sb, meshes,
                          depth + 1, path, pathLen + 1);
    }
}

/* W88: defined later in the unity build (sh1_render.c) — the anim
 * bind-cache reset every NEW Scene instance must perform */
static void sh1x_anims_bind_scene_reset(void);

/* W189-M (the W176 OOM law, this file's catch-up): scene_load_glb_q's
 * mid-assembly OOM refuses free the partially-assembled Scene through
 * scene_free — defined at this file's tail (after the loader, next to
 * the merge that owns it). Hoisted here like scene_load_glb_q's own
 * decl below. Safe on every refuse point the loader can reach: the
 * rawTex walk is count-gated and a count is only ever nonzero over a
 * LIVE mat array (the one site where the mat calloc itself refuses
 * is BEFORE anything else lands in s and frees its parts directly,
 * never through scene_free), free(NULL) is a no-op for the not-yet-
 * allocated fields, and sh1x_free on the still-zeroed sh1x frees
 * nothing (sh1x_load runs at the loader's tail). */
static void scene_free(Scene *s);

/* full GLB -> Scene load. Returns 1 on success. */
static int scene_load_glb_q(Scene *s, const char *path, int quiet);
static int scene_load_glb(Scene *s, const char *path) {
    return scene_load_glb_q(s, path, 0);
}

/* v27.2 (C-D3): the quiet variant — the mapLink neighbor probe contract
 * is a SILENT no-op for present-but-invalid files (absent files were
 * already silent); parse errors go to stderr only for the MAIN load. */
static int scene_load_glb_q(Scene *s, const char *path, int quiet) {
    memset(s, 0, sizeof(*s));
    snprintf(s->srcFile, sizeof(s->srcFile), "%s", path);
    Glb g;
    if (!glb_open(&g, path)) {
        if (!quiet)
            LOG_ERR("cannot open GLB %s (not a glTF 2.0 binary?)\n", path);
        return 0;
    }
    const JValue *meshes = jarr(g.json, "meshes");
    const JValue *materials = jarr(g.json, "materials");
    const JValue *textures = jarr(g.json, "textures");
    const JValue *images = jarr(g.json, "images");

    /* ---- geometry: walk the default scene's node graph ---- */
    SceneBuild sb;
    memset(&sb, 0, sizeof(sb));
    const JValue *nodes = jarr(g.json, "nodes");
    int sceneIdx = jint(g.json, "scene", 0);
    const JValue *sceneDef = jat(jarr(g.json, "scenes"), sceneIdx);
    const JValue *roots = jarr(sceneDef, "nodes");
    int nRoots = jcount(roots);
    if (nRoots == 0) {
        /* v43 (E-03-3): present-but-invalid neighbor GLBs are a SILENT
         * no-op (the scene_load_glb_q contract) — gate like the !quiet
         * image-decode arm below (:549-563) */
        if (!quiet) LOG_ERR("GLB has no scene nodes\n");
        glb_close(&g); return 0;
    }
    mat4 ident = mat4_identity();
    int walkPath[65];
    for (int i = 0; i < nRoots; i++) {
        /* W189-F: the children walk's own law (see above) — a hostile
         * "scenes":[{"nodes":[1e999]}] took the same (int)inf UB
         * here; strict JV_NUM + jd2i keeps every well-formed root
         * identical and sends every hostile one to INT_MIN -> jat NULL
         * -> skipped. */
        const JValue *rn = jat(roots, i);
        if (rn && rn->type == JV_NUM)
            glb_walk_node(&g, nodes, jd2i(rn->num), ident, &sb, meshes, 0,
                          walkPath, 0);
    }

    /* W189-M (the W176 OOM law — the catch-up for the sb_push family):
     * a growable buffer's grow realloc refused mid-assembly. The old
     * unchecked form assigned the NULL over the only live pointer and
     * wrote through it (the immediate NULL-deref SEGV at the first
     * pushed vert/index/item after the OOM). Refuse the load cleanly:
     * free whatever the walk did assemble (the failed realloc leaves
     * the OLD block intact — the refuse path owns it), close the GLB,
     * return 0 — the caller's scene_load_glb failure contract, the
     * same clean-refuse the checked allocators 90 lines around this
     * file already follow (read_whole_file, glb_open, jnew's W176). */
    if (sb.failed) {
        free(sb.v); free(sb.i); free(sb.it);
        glb_close(&g);
        if (!quiet) LOG_ERR("scene assembly out of memory\n");
        return 0;
    }

    /* W149 (the RSU boot law): a NODEFUL but MESHLESS room GLB is NOT a
     * parse failure — it is the v51 emission's authentic ZERO-MODEL
     * chunk contract (ipd2gltf.py:10103-10113 — W186-I re-pointed from the
     * rotted :9729-9751: a zero-model IPD —
     * modelInfoCount == modelBufferCount == modelOrderSize == 0,
     * include/bodyprog/formats/ipd.h:168-170, e.g. RSUFF05/RSUFF06 —
     * emits ONE identity root node precisely so "the GLB must stay
     * LOADABLE"). The engine's own law, verbatim: WorldMap_ChunkInit
     * (decomp src/bodyprog/world/map.c:659-702, 0x80042C3C) loads every
     * chunk with NO model-count gate, and WorldMap_Draw (map.c:1348,
     * 0x80044090) iterates modelOrder — EMPTY for a zero-model IPD —
     * ZERO times: the engine boots the room and draws NOTHING (the RSU
     * cutscene map6_s00.c:170 func_800EB11C runs over a black screen).
     * The old hard reject made the boot die before the walk could start
     * ("GLB has no drawable meshes" -> return 0 -> sh1_main.c:5617
     * return 1 — W186-I re-pointed from the rotted :5197; W213 re-pointed
     * again from the rotted :5530). ACCEPT the room: itemCount 0 — the render loop iterates
     * zero times, exactly WorldMap_Draw's own zero iterations. The v43
     * quiet family keeps its teeth: a GLB with NO scene nodes at all is
     * still rejected above (nRoots == 0), and a meshless NEIGHBOR still
     * merges nothing (scene_merge: src->itemCount <= 0 -> 0, the silent
     * no-op — with its fields now scene_free()d by the caller). */

    /* ---- materials ---- */
    int nMats = jcount(materials);
    s->matCount = nMats ? nMats : 1;
    s->mat = (MaterialInfo *)calloc((size_t)s->matCount, sizeof(MaterialInfo));
    /* W189-M (the W176 OOM law — this loader's own catch-up; the
     * sb_push precedent is 60 lines above, the sh1_scene.c :1089-1244
     * landed form): the calloc refused — the loop below writes texIdx
     * through the NULL at once. Refuse the load cleanly: free the
     * walk's assembled parts, close the GLB, return 0. Nothing is in
     * s yet (s->mat IS the NULL this refuse is about), so no
     * scene_free needed — the same shape as the sb.failed refuse
     * above. The 0-return contract is SELF-CLEANING: every caller
     * treats the Scene as garbage (sh1_main.c's stack sc + return 1;
     * sh1_anm.c's two stack-tmp loads that return without
     * scene_free(&tmp); the mapLink probe's free(ns) frees the STRUCT
     * ONLY — the fields must already be gone). */
    if (!s->mat) {
        free(sb.v); free(sb.i); free(sb.it);
        glb_close(&g);
        if (!quiet) LOG_ERR("scene assembly out of memory\n");
        return 0;
    }
    for (int i = 0; i < nMats; i++) {
        const JValue *m = jat(materials, i);
        s->mat[i].texIdx = -1;
        const char *alpha = jstr(m, "alphaMode", "OPAQUE");
        /* v14 engine-exact STP class split (decomp-verified; see
         * MaterialInfo): MASK = Gfx_BillboardDraw leaves (ST clear,
         * center-depth OT bucket), BLEND = Gfx_MeshDraw STP prims
         * (ST clear + fog veil on top, MAX-vertex-SZ OT bucket).
         * Both stay in the transparent pass (per-texel 0x0000 holes). */
        s->mat[i].alphaMode = !strcmp(alpha, "MASK") ? 1 :
                              !strcmp(alpha, "BLEND") ? 2 : 0;
        const JValue *pm = jget(m, "pbrMetallicRoughness");
        const JValue *bct = jget(pm, "baseColorTexture");
        int texIdx = jint(bct, "index", -1);
        const JValue *tex = jat(textures, texIdx);
        int srcImg = jint(tex, "source", -1);
        s->mat[i].texIdx = srcImg;
        /* W179 (chara-transparency audit): the ilm2gltf chara-GLB
         * material extras — TOP-LEVEL (not under SH1X): sh1xStp (the
         * material group's baked ILM prim STP bit — the file-shipped
         * semi-transparency class; the converter keys each texture
         * variant on (pal_row, pal_x, prim.is_transparent), ilm2gltf.py
         * :1224, so a material is uniform in the bit) and
         * sh1xBlendMode (the CHARA_FILE_INFOS materialBlendMode of the
         * conversion row, applied at model load — draw.c:1238's %4:
         * Average 0 / Additive 1 / Subtractive 2). Room GLBs carry
         * neither: 0 / -1 (the render chain is untouched for them). */
        {
            const JValue *exT = jget(m, "extras");
            s->mat[i].charaStp = (int)jint(exT, "sh1xStp", 0);
            const char *bm = jstr(exT, "sh1xBlendMode", "");
            s->mat[i].charaAbr = !strcmp(bm, "BlendMode_Average") ? 0
                              : !strcmp(bm, "BlendMode_Additive") ? 1
                              : !strcmp(bm, "BlendMode_Subtractive") ? 2 : -1;
        }
        /* v33 (S20): SH1X.waterLive — the material the ENGINE redirects
         * to the live animated tile at every chunk load
         * (WorldMap_ChunkPropertiesSet -> func_8008E4EC matches the
         * material by NAME — "DWAVE" in the sewer IPDs — and rewrites
         * its tpage to 13 x=832, lens_flare.c:502-507 + map.c:1167-1186);
         * func_8008E5B4 then rewrites the 32x32 window per frame.
         * v45: the extras' "floor" spec (uvUnits) marks the TILE-relative
         * UV form — the v45 ripper normalizes the MIZ floor prims' UVs on
         * the 32x32 live tile (the v33..v44 GLBs carried the mangled
         * sheet-normalized v 3.5..3.98). */
        {
            const JValue *ex = jget(m, "extras");
            const JValue *sx = jget(ex, "SH1X");
            s->mat[i].waterLive = jintb(sx, "waterLive", 0);
            s->mat[i].waterAdd = jintb(sx, "waterAdd", 0);
            /* v46-2/W71: the waterAdd floor extras carry the STANDARD UV
             * normalization (floor.uvUnits: "u/tim_w, v/tim_h — the
             * STANDARD normalization (NOT tile-relative)") — the TILE-
             * relative flag stays a waterLive-only contract. */
            s->mat[i].waterLiveUvTile = !s->mat[i].waterAdd &&
                                        jget(sx, "floor") != NULL;
            /* W103: SH1X.rawTex — the raw engine texture payload (the
             * converter's ADDITIVE per-material emission: the 4bpp/8bpp
             * sheet + the packet's own CLUT row + the GPU texture
             * window). Parsed here, consumed by the mesh raster as the
             * GPU's own texel source (sh1_raster.c rawtex_entry — the
             * runtime nibble/byte -> CLUT lookup + the TWIN mask law,
             * replacing the converter's offline RGBA8 pre-expansion for
             * mesh quads). Any malformed block (wrong bpp, a short
             * sheet, a missing clut row) is a LOUD no-op: the material
             * keeps the RGBA8 fallback path — the graceful contract for
             * the GLBs predating W103. */
            const JValue *rtx = jget(sx, "rawTex");
            if (rtx && rtx->type == JV_OBJ) {
                int rw = jint(rtx, "width", 0), rh = jint(rtx, "height", 0);
                int bpp = jint(rtx, "bpp", 0);
                const JValue *cl = jarr(rtx, "clut");
                int clN = jcount(cl);
                int stride = (bpp == 8) ? rw : (bpp == 4) ? rw / 2 : 0;
                size_t expect = stride > 0 && rh > 0
                                ? (size_t)stride * (size_t)rh : 0;
                if (bpp != 4 && bpp != 8) {
                    if (!quiet)
                        LOG_ERR("sh1x: rawTex: bpp %d (expect 4 "
                                        "or 8) — RGBA8 fallback\n", bpp);
                } else if (rw <= 0 || rw > 256 || rh <= 0 || rh > 256 ||
                           (rw & 1)) {
                    if (!quiet)
                        LOG_ERR("sh1x: rawTex: %dx%d out of range "
                                        "— RGBA8 fallback\n", rw, rh);
                } else if (clN < (bpp == 4 ? 16 : 1)) {
                    if (!quiet)
                        LOG_ERR("sh1x: rawTex: clut row has %d "
                                        "entries — RGBA8 fallback\n", clN);
                } else {
                    if (clN > 256) clN = 256;
                    uint8_t *sheet = (uint8_t *)malloc(expect);
                    uint16_t *clut =
                        (uint16_t *)calloc((size_t)256, sizeof(uint16_t));
                    const char *b64 = jstr(rtx, "pixels", "");
                    int nb = sheet ? sh_b64_decode(b64, sheet,
                                                  (int)expect) : -1;
                    if (!sheet || !clut || nb != (int)expect) {
                        if (!quiet)
                            LOG_ERR("sh1x: rawTex: decoded %d of "
                                            "%d sheet bytes — RGBA8 "
                                            "fallback\n", nb, (int)expect);
                        free(sheet); free(clut);
                    } else {
                        for (int k = 0; k < clN; k++) {
                            const JValue *cv = jat(cl, k);
                            if (cv)
                                /* W189-F: (int)cv->num was the unguarded
                                 * C11 6.3.1.4 cast class (hostile clut
                                 * row 1e999 -> inf); jd2i keeps every
                                 * in-range RGB555 row bit-identical and
                                 * maps every hostile one to INT_MIN —
                                 * & 0xFFFF = 0x0000 (the low 16 bits of
                                 * the x86-64 cvttsd2si indefinite),
                                 * exactly the pre-fix x86-64 result */
                                clut[k] = (uint16_t)(jd2i(cv->num) & 0xFFFF);
                        }
                        /* the 4bpp nibble read masks to the row's own 16;
                         * an 8bpp index beyond a short row reads the
                         * 0x0000 pad (the stale-VRAM-as-0 convention)   */
                        const JValue *tw = jget(rtx, "twin");
                        RawTexInfo *rt = &s->mat[i].rawTex;
                        rt->sheet = sheet;
                        rt->sheetW = rw; rt->sheetH = rh;
                        rt->bpp = bpp;
                        rt->clut = clut;
                        rt->clutN = clN;
                        /* v50 (B1-F1): the ripper emits stp as a JSON
                         * bool (ipd2gltf.py "stp": bool(stp)) — jint's
                         * strict JV_NUM test silently took the default
                         * 0 for every block, leaving the STP-alpha law
                         * (sh1_raster.c: ta=127 for bit15-set texels of
                         * semi-trans prims, swanstation gpu_sw_backend
                         * .cpp:156) dead on the raw path; jintb accepts
                         * the bool (the v27 waterLive/waterAdd class) */
                        rt->stp = jintb(rtx, "stp", 0);
                        /* W130: the GPU texture-window mask, DERIVED FROM
                         * THE REGISTER WORD when the extras carry it — the
                         * verbatim SetTextureWindow decode (sh1_raster.c
                         * sh1_gpu_texwindow, swanstation gpu.cpp:1480-1499:
                         * mask_x = reg&0x1F, and_x = ~(mask_x*8),
                         * or_x = (offset_x & mask_x)*8 — the offset ANDed
                         * with the mask before the 8-texel shift). The
                         * converter emits twin.reg verbatim (ipd2gltf.py
                         * "reg": 0 — the engine never queues a DR_TWIN, so
                         * the register holds the power-on default); a
                         * hand-written and/or pair that DISAGREES with the
                         * decoded register is a hostile/stale field — the
                         * REGISTER is the GPU's own state and wins, with
                         * a loud note. Absent reg keeps the W103 contract
                         * (the and/or fields, default identity 255/0). */
                        int regTwin = jint(tw, "reg", -1);
                        rt->andX = (uint8_t)jint(tw, "andX", 255);
                        rt->orX  = (uint8_t)jint(tw, "orX", 0);
                        rt->andY = (uint8_t)jint(tw, "andY", 255);
                        rt->orY  = (uint8_t)jint(tw, "orY", 0);
                        if (regTwin >= 0) {
                            uint8_t dAndX, dOrX, dAndY, dOrY;
                            sh1_gpu_texwindow((uint32_t)regTwin,
                                              &dAndX, &dOrX, &dAndY, &dOrY);
                            if (rt->andX != dAndX || rt->orX != dOrX ||
                                rt->andY != dAndY || rt->orY != dOrY) {
                                if (!quiet)
                                    LOG_ERR("sh1x: rawTex: twin "
                                                    "{%d,%d,%d,%d} disagrees "
                                                    "with reg 0x%x decode "
                                                    "{%d,%d,%d,%d} — the "
                                                    "register law wins\n",
                                            rt->andX, rt->orX, rt->andY,
                                            rt->orY, regTwin,
                                            dAndX, dOrX, dAndY, dOrY);
                            }
                            rt->andX = dAndX; rt->orX = dOrX;
                            rt->andY = dAndY; rt->orY = dOrY;
                        }
                        s->mat[i].hasRawTex = 1;
                    }
                }
            }
        }
    }

    /* ---- textures: decode every image (PNG in the BIN chunk) ---- */
    int nImgs = jcount(images);
    s->texCount = nImgs ? nImgs : 1;
    s->tex = (TexInfo *)calloc((size_t)s->texCount, sizeof(TexInfo));
    /* W189-M (the W176 OOM law): same refuse as the mat calloc above —
     * every tex[i] write below would deref the NULL. s->mat (and its
     * rawTex sheets) is live at this point: scene_free owns that walk. */
    if (!s->tex) {
        free(sb.v); free(sb.i); free(sb.it);
        scene_free(s);
        glb_close(&g);
        if (!quiet) LOG_ERR("scene assembly out of memory\n");
        return 0;
    }
    size_t blobCap = 0, blobN = 0;
    /* W111 (perf): the blob-dead image set. An image's RGBA8 blob is
     * dereferenced ONLY through the OT quad loop's `tex = texBlob + off`
     * (sh1_water.c) and ONLY when the material's quads rasterize through
     * the rt==NULL branches: the waterAdd family (rt passed NULL) and
     * every material without a usable W103 rawTex payload. The waterLive
     * family replaces `tex` with the live composite tile before any
     * raster_tri call, and a hasRawTex material (not waterAdd) draws every
     * texel through rawtex_entry on its own sheet — the RGBA8 blob bytes
     * for such an image are DEAD WORK (the profile: 73 MB of un-filter +
     * expansion + blob copy per boot, the largest single block left).
     * Those images run png_probe_rgba instead: the SAME validation
     * pipeline and the SAME failure set (a probe failure = the decode
     * failure: w/h -1, the quad-draw gate `t->w <= 0` culls identically,
     * the stderr warning fires identically) — only the pixel
     * materialization is skipped, so every observable stays
     * bit-identical. The probe's tex[].off points at the next blob byte
     * and is never dereferenced (the skip rule guarantees rt != NULL /
     * tex-replacement for every consumer of the image). */
    unsigned char *imgBlobDead = (unsigned char *)calloc(
        (size_t)(nImgs > 0 ? nImgs : 1), 1);
    /* W189-M (the W176 OOM law): same refuse — the tri-state analysis
     * loop below writes imgBlobDead[ti] through the NULL. */
    if (!imgBlobDead) {
        free(sb.v); free(sb.i); free(sb.it);
        scene_free(s);
        glb_close(&g);
        if (!quiet) LOG_ERR("scene assembly out of memory\n");
        return 0;
    }
    for (int i = 0; i < nMats; i++) {
        int ti = s->mat[i].texIdx;
        if (ti < 0 || ti >= nImgs) continue;
        int blobUsed = s->mat[i].waterAdd ||
                       !(s->mat[i].hasRawTex || s->mat[i].waterLive);
        /* tri-state: 0 untouched (decodes — conservative), 1 skip-safe,
         * 2 needed; a needing material always wins over a skip candidate */
        if (blobUsed) imgBlobDead[ti] = 2;
        else if (imgBlobDead[ti] != 2) imgBlobDead[ti] = 1;
    }
    for (int i = 0; i < nImgs; i++) {
        const JValue *img = jat(images, i);
        int bvIdx = jint(img, "bufferView", -1);
        const JValue *bv = jat(jarr(g.json, "bufferViews"), bvIdx);
        if (!bv) { s->tex[i].w = s->tex[i].h = -1; s->tex[i].off = 0; continue; }
        int offI = jint(bv, "byteOffset", 0);          /* V42 D-5 (the   */
        int lenI = jint(bv, "byteLength", 0);          /* gate extension:*/
        if (offI < 0 || lenI < 0) { s->tex[i].w = s->tex[i].h = -1; continue; }
        size_t off = (size_t)offI;                     /* the image path*/
        size_t len = (size_t)lenI;                     /* had the SAME */
        if (off + len > g.binLen) { s->tex[i].w = s->tex[i].h = -1; continue; }
        int w = 0, h = 0;
        if (imgBlobDead[i] == 1) {
            if (!png_probe_rgba(g.bin + off, len, &w, &h)) {
                /* the probe's failure set == the decode's: identical
                 * warning, identical w/h -1, identical draw-gate cull */
                if (!quiet)
                    LOG_WARN("warning: image %d failed to decode\n", i);
                s->tex[i].w = s->tex[i].h = -1;
                continue;
            }
            s->tex[i].w = w; s->tex[i].h = h;
            s->tex[i].off = (uint32_t)blobN;  /* never dereferenced (above) */
            continue;
        }
        uint8_t *rgba = png_decode_rgba(g.bin + off, len, &w, &h);
        if (!rgba) {
            /* v43 (E-03-3): image decode warnings go to stderr only for
             * the MAIN load — a neighbor probe with one corrupt PNG is a
             * silent no-op for that texture (tex w/h -1, skipped)       */
            if (!quiet) LOG_WARN("warning: image %d failed to decode\n", i);
            s->tex[i].w = s->tex[i].h = -1;
            continue;
        }
        size_t sz = (size_t)w * h * 4;
        /* W189-M (the W176 OOM law — the blob grow): the old loop
         * assigned the realloc result straight over s->texBlob AND
         * updated blobCap regardless of failure: on an OOM the pointer
         * became NULL while blobCap kept growing, the loop EXITED (the
         * cap test now passes) and the memcpy below wrote through the
         * NULL — the old block leaked. (If the loop instead ran again,
         * the next grow re-realloc'd the NULL: a FRESH block — every
         * earlier image's assembled bytes LOST.) Grow through a
         * checked temp; on the refuse, free this image's decoded rgba
         * and the analysis set (locals), the walk's parts, the
         * assembled Scene (scene_free: mat+rawTex, tex, the partial
         * blob), close the GLB — the self-cleaning 0-return. */
        while (blobN + sz > blobCap) {
            size_t nc = blobCap ? blobCap * 2 : (size_t)1 << 20;
            uint8_t *np = (uint8_t *)realloc(s->texBlob, nc);
            if (!np) {
                free(rgba); free(imgBlobDead);
                free(sb.v); free(sb.i); free(sb.it);
                scene_free(s);
                glb_close(&g);
                if (!quiet) LOG_ERR("scene assembly out of memory\n");
                return 0;
            }
            s->texBlob = np; blobCap = nc;
        }
        s->tex[i].w = w; s->tex[i].h = h; s->tex[i].off = (uint32_t)blobN;
        memcpy(s->texBlob + blobN, rgba, sz);
        blobN += sz;
        free(rgba);
    }
    free(imgBlobDead);   /* W111: the blob-dead analysis set */
    /* v31.2 (task 17-FIX1, SITAI proof enablement): UNTEXTURED materials —
     * the ripper's MISSING_TEX_* placeholders for rooms whose TIM files
     * are unavailable (the DRU sewer TIMs are not on the CDN) — get a 1x1
     * FLAT texel from the material's own baseColorFactor so the room
     * geometry still renders. The engine draws these prims flat-colored
     * (Gfx_MeshDraw's untextured POLY_F/G path); the PoC previously
     * SKIPPED texIdx<0 quads entirely, so untextured rooms painted NOTHING
     * (only the fog background + snow). Fully-textured rooms are unchanged
     * (every texIdx >= 0; this loop never runs). alpha 255 = no STP holes. */
    {
        int flatN = 0;
        for (int i = 0; i < nMats; i++)
            if (s->mat[i].texIdx < 0) flatN++;
        if (flatN > 0) {
            /* W189-M (the W176 OOM law — the flat-tex grow): the old
             * unchecked form clobbered s->tex with the NULL (the old
             * block leaked) and the tex[ti] writes at the loop's tail
             * deref'd it. The failed realloc leaves the OLD block
             * intact — refuse and let scene_free own it. */
            TexInfo *ntex = (TexInfo *)realloc(s->tex,
                sizeof(TexInfo) * (size_t)(s->texCount + flatN));
            if (!ntex) {
                free(sb.v); free(sb.i); free(sb.it);
                scene_free(s);
                glb_close(&g);
                if (!quiet) LOG_ERR("scene assembly out of memory\n");
                return 0;
            }
            s->tex = ntex;
            for (int i = 0; i < nMats; i++) {
                if (s->mat[i].texIdx >= 0) continue;
                const JValue *m = jat(materials, i);
                const JValue *pm = jget(m, "pbrMetallicRoughness");
                const JValue *bcf = jget(pm, "baseColorFactor");
                float cr = 0.5f, cg = 0.5f, cb = 0.5f;
                if (bcf && bcf->type == JV_ARR && bcf->count >= 3) {
                    /* W189-F: the raw (float)jat(bcf,k)->num is the C11
                     * 6.3.1.5 demotion UB class (a hostile FINITE
                     * baseColorFactor 1e39 is past float's range) and it
                     * feeds (int)(cr*255.0f+0.5f) below — the 6.3.1.4
                     * cast of an inf-derived value (1e999 -> inf).
                     * jd2f/jd2i keep every in-range color bit-identical
                     * and define the hostile path (inf -> the flat byte
                     * 0, the x86-64 result every validated build
                     * produced). */
                    cr = jd2f(jat(bcf, 0)->num);
                    cg = jd2f(jat(bcf, 1)->num);
                    cb = jd2f(jat(bcf, 2)->num);
                }
                while (blobN + 4 > blobCap) {
                    /* W189-M (the W176 OOM law — the flat-texel blob
                     * grow): the twin of the image-loop grow above
                     * (same NULL clobber — the loop exits once blobCap
                     * is big enough and the byte writes below it go
                     * through the NULL; the earlier flat texels'
                     * bytes are already in the block scene_free
                     * frees). imgBlobDead and rgba are already
                     * released at this point (the loop locals). */
                    size_t nc = blobCap ? blobCap * 2 : (size_t)1 << 20;
                    uint8_t *np = (uint8_t *)realloc(s->texBlob, nc);
                    if (!np) {
                        free(sb.v); free(sb.i); free(sb.it);
                        scene_free(s);
                        glb_close(&g);
                        if (!quiet) LOG_ERR("scene assembly out of "
                                            "memory\n");
                        return 0;
                    }
                    s->texBlob = np; blobCap = nc;
                }
                s->texBlob[blobN + 0] = (uint8_t)jd2i(cr * 255.0f + 0.5f);
                s->texBlob[blobN + 1] = (uint8_t)jd2i(cg * 255.0f + 0.5f);
                s->texBlob[blobN + 2] = (uint8_t)jd2i(cb * 255.0f + 0.5f);
                s->texBlob[blobN + 3] = 255;
                int ti = s->texCount++;
                s->tex[ti].w = 1; s->tex[ti].h = 1; s->tex[ti].off = (uint32_t)blobN;
                blobN += 4;
                s->mat[i].texIdx = ti;
            }
        }
    }
    s->texBlobSize = blobN;

    s->item = sb.it; s->itemCount = (int)sb.itn;
    s->verts = sb.v; s->vertCount = (int)(sb.n / 8);
    s->idxs = sb.i; s->idxCount = (int)sb.in;

    /* ---- bounds + diag (camdat activeModelInfo: Box3.setFromObject) ---- */
    v3 bmin = {1e30f, 1e30f, 1e30f}, bmax = {-1e30f, -1e30f, -1e30f};
    for (int i = 0; i < s->itemCount; i++) {
        const DrawItem *it = &s->item[i];
        for (int k = 0; k < it->icount; k++) {
            uint32_t vi = s->idxs[it->ibase + k];
            if (vi >= (uint32_t)it->vcount) continue;
            const float *V = s->verts + (size_t)(it->vbase + (int)vi) * 8;
            float x = it->model.m[0]*V[0] + it->model.m[4]*V[1] + it->model.m[8]*V[2] + it->model.m[12];
            float y = it->model.m[1]*V[0] + it->model.m[5]*V[1] + it->model.m[9]*V[2] + it->model.m[13];
            float z = it->model.m[2]*V[0] + it->model.m[6]*V[1] + it->model.m[10]*V[2] + it->model.m[14];
            if (x < bmin.x) bmin.x = x;
            if (x > bmax.x) bmax.x = x;
            if (y < bmin.y) bmin.y = y;
            if (y > bmax.y) bmax.y = y;
            if (z < bmin.z) bmin.z = z;
            if (z > bmax.z) bmax.z = z;
        }
    }
    s->bounds.bmin = bmin; s->bounds.bmax = bmax;
    /* W149: an ACCEPTED empty cell (itemCount == 0 — the zero-model
     * chunk the engine loads and never draws, WorldMap_Draw's zero
     * modelOrder iterations, map.c:1348) leaves the sentinel box
     * inverted (+/-1e30) — the loop above never ran. Collapse it to the
     * degenerate zero box so every bounds consumer (the mapdata plane
     * anchor sh1_main.c:5625, the camera fit sh1_main.c:6285-6291 —
     * W186-I re-pointed from the rotted :5205/:5844; W213 re-pointed
     * again from the rotted :5538/:6194-6200) stays
     * finite; the 10.0 diag floor below then applies. */
    if (s->itemCount == 0) {
        bmin.x = bmin.y = bmin.z = 0.0f;
        bmax.x = bmax.y = bmax.z = 0.0f;
        s->bounds.bmin = bmin; s->bounds.bmax = bmax;
    }
    v3 szv = v3_sub(bmax, bmin);
    s->bounds.diag = v3_len(szv);
    if (s->bounds.diag <= 0.0f) s->bounds.diag = 10.0f;

    /* v24: the SH1X container (before glb_close frees the JSON) */
    sh1x_load(&s->sh1x, g.json, quiet);

    /* W167b — ONE GTE FEED ANCHOR PER MODEL INSTANCE.
     * THE CONSOLE'S LAW: the GTE is fed ONE composed matrix per MODEL
     * INSTANCE. WorldMap_Draw walks modelOrder -> buffer -> instance
     * (map.c:1348-1447), and for each instance it composes the buffer's
     * s_IpdModelInstance MATRIX into the world/view matrix ONCE
     * (map.c:1408-1420 modelCoord.workm.t += chunkEdge; vw_calc.c:250-290
     * Vw_MultiplyAndTransformMatrix -> gte_rtirtr at :277-280). Every mesh
     * buffer and every material group of that instance is then drawn
     * through that SAME composed matrix, including its ONE truncating
     * >>12 store. Two items of one instance therefore map a shared world
     * vertex to the SAME MAC integer — the console cannot crack an
     * intra-instance join.
     * THE PORT'S DEFECT: a baked (world-vertex) item had no instance
     * transform, so the GTE feed was anchored at the ITEM's own bbox
     * centroid. The composed view translation truncates (>>12), so a
     * PER-ITEM anchor hands every ITEM its own discarded remainder and
     * the same world vertex lands one Q8 unit apart in two items of one
     * instance — a 1-pixel background hole along the join. MEASURED
     * (HP0202 --fixcam 1, before this fix): item 42 NU_BACK2_m5/mat8 and
     * item 44 NU_BACK2_m5/mat9 both carry the world vertex
     * (97.80078125, 0.80078125, -97.69921875) (Q8 (25037,205,-25011),
     * identical in both POSITION accessors) yet project to sx2 119 vs
     * 120 / sy2 -2 vs -3: MAC_x 1917240 vs 1921180, i.e. IR1 468 vs 469.
     * The 147 fog-coloured pixels of --fixcam 1 are 100% INTER-item pairs
     * (measured with --dbg-item: 0 of them survive with one item alone),
     * and every pair is inside ONE instance (all in buffer 2 / objIdx 2
     * of this room).
     * THE FIX: the anchor is computed over the WHOLE INSTANCE (the union
     * of every item sharing this item's (buffer, objIdx)) — the same
     * Q8-grid centroid rule the per-item anchor used, applied per
     * instance. Every item of the instance then feeds its shared vertices
     * identically and composes the identical translation, so the
     * truncation remainder is instance-wide: the join is watertight
     * exactly as on the console, and no item moves relative to its
     * instance-mates. Items without the extras tagging (legacy GLBs, the
     * merged mapLink neighbours, posed nodes) keep the legacy per-item
     * anchor unchanged. */
    {
        int nGroup = 0;
        for (int i = 0; i < s->itemCount; i++) {
            DrawItem *it = &s->item[i];
            it->hasInstAnchor = 0;
            if (it->buffer < 0 || it->objIdx < 0) continue;
            if (it->posedInst >= 0) continue;      /* posed: local-vert path */
            int first = 1;
            float mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
            for (int j = 0; j < s->itemCount; j++) {
                const DrawItem *o = &s->item[j];
                if (o->buffer != it->buffer || o->objIdx != it->objIdx)
                    continue;
                if (o->posedInst >= 0) continue;
                for (int k = 0; k < o->vcount; k++) {
                    const float *V = s->verts +
                        (size_t)(o->vbase + k) * 8;
                    float p[3];
                    p[0] = o->model.m[0]*V[0] + o->model.m[4]*V[1] +
                           o->model.m[8]*V[2] + o->model.m[12];
                    p[1] = o->model.m[1]*V[0] + o->model.m[5]*V[1] +
                           o->model.m[9]*V[2] + o->model.m[13];
                    p[2] = o->model.m[2]*V[0] + o->model.m[6]*V[1] +
                           o->model.m[10]*V[2] + o->model.m[14];
                    for (int c = 0; c < 3; c++) {
                        if (first || p[c] < mn[c]) mn[c] = p[c];
                        if (first || p[c] > mx[c]) mx[c] = p[c];
                    }
                    first = 0;
                }
            }
            if (first) continue;
            for (int c = 0; c < 3; c++)
                it->instAnchor[c] =
                    floorf((mn[c] + mx[c]) * 0.5f * 256.0f) * (1.0f / 256.0f);
            it->hasInstAnchor = 1;
            if (getenv("FOGPOC_INSTANCHOR"))
                fprintf(stderr, "[W167b] buf %d obj %d anchor (%.6f,%.6f,%.6f)\n",
                        it->buffer, it->objIdx, it->instAnchor[0],
                        it->instAnchor[1], it->instAnchor[2]);
            nGroup++;
        }
        (void)nGroup;
    }

    /* W95 (the audio stack): the SH1X.audio ambient bed parse — the MAIN
     * scene only (quiet==0). The mapLink neighbor probes load through the
     * same function and must NOT replace the active room's bed (the audio
     * is a singleton — one active room at a time, like the user light). */
    if (!quiet)
        sh1_audio_parse(g.json);

    /* W88 (the Android settings-change animation freeze): a NEW Scene
     * instance drops the render-side anim-bind cache — the guard is keyed
     * by the Scene POINTER, and an in-process engine restart (the Android
     * wallpaper's stop()/start()) reuses the address, so without this
     * reset the fresh scene's items never bound (animIdx stayed -1 and
     * every propAnim froze at its authored pose). Every load (the main
     * room + the mapLink neighbors) happens before the first draw, so the
     * reset can never race an already-applied frame. */
    sh1x_anims_bind_scene_reset();

    glb_close(&g);
    return 1;
}

static void scene_free(Scene *s) {
    /* W103: the per-material raw payload (SH1X.rawTex) is owned by the
     * material array — release the sheets/rows before the array itself */
    for (int i = 0; i < s->matCount; i++) {
        if (s->mat[i].hasRawTex) {
            free(s->mat[i].rawTex.sheet);
            free(s->mat[i].rawTex.clut);
        }
    }
    free(s->tex); free(s->mat); free(s->item);
    free(s->verts); free(s->idxs); free(s->texBlob);
    sh1x_free(&s->sh1x);
    memset(s, 0, sizeof(*s));
}

/* ---- v27 mapLink: neighbor room merging (task 6) ------------------- */
/* Engine ground (map.c, ANIMS_MAPLINK evidence): exterior maps stream
 * their 8 grid neighbors into the active 3x3 chunk set (WorldMap_
 * ChunkLoad) — a single-room consumer shows the map EDGE ("cliff") at
 * the room bounds. When the neighbor GLB files sit next to the active
 * room's GLB, they are loaded and MERGED (textures, materials, verts,
 * items) so the camera looking toward the edge sees the continuation.
 * A MISSING FILE IS A SILENT NO-OP — nothing renders, no error output:
 * the room behaves exactly as before (the user's explicit contract).
 * Neighbor items ride the legacy always-drawn path (buffer -1, the
 * engine's active-chunk set) and render STATIC (their own propAnims
 * are not driven — documented limitation for v27). */
static int g_mapLinkLoad = 1;      /* --maplink 0 disables (regression A/B) */
/* W90c: EXTRA mapLink search dirs (--maplink-dir PATH, repeatable, max
 * 8). The engine's chunk grid attaches EVERY <tag><XX><ZZ>.IPD of the
 * map (WorldMap_MakeGrid map.c:405-422) — the disc carries all rooms,
 * and the consumer's file layout is the only limit. The default probe
 * (the active GLB's own dir) is unchanged — the players' graceful
 * no-op contract holds; the extra dirs let a full-corpus checkout
 * (glbs_all) stream neighbors a per-room dir (glbs_anim) does not
 * carry. A missing file in EVERY probed dir stays the silent no-op. */
static char g_mapLinkDirs[8][512];
static int  g_nMapLinkDirs = 0;
int sh1x_maplink_dir_add(const char *path) {
    if (!path || !*path || g_nMapLinkDirs >= 8) return g_nMapLinkDirs;
    snprintf(g_mapLinkDirs[g_nMapLinkDirs], sizeof(g_mapLinkDirs[0]),
             "%s", path);
    /* strip a trailing '/' so <dir>/<room>.glb never doubles it */
    size_t L = strlen(g_mapLinkDirs[g_nMapLinkDirs]);
    if (L && g_mapLinkDirs[g_nMapLinkDirs][L-1] == '/')
        g_mapLinkDirs[g_nMapLinkDirs][L-1] = 0;
    return ++g_nMapLinkDirs;
}

static int scene_merge(Scene *dst, Scene *src) {
    if (!src || src->itemCount <= 0) return 0;
    const int texOff = dst->texCount, matOff = dst->matCount;
    const int vertOff = dst->vertCount, idxOff = dst->idxCount;
    const size_t blobOff = dst->texBlobSize;
    /* W189-M (the W176 OOM law — the merge's catch-up, the same PR #985
     * family as the loader's refuses above): the six grow reallocs used
     * to assign their result straight over the live dst pointer. On an
     * OOM realloc returns NULL and leaves the OLD block intact — the
     * assignment clobbered the only live pointer to it (the block
     * LEAKED) and the copy loop right below wrote through the NULL
     * (SEGV); and since the counts bump only at the END of the merge,
     * a mid-merge failure left dst with NULL pointers under the OLD
     * counts — the LIVE room scene corrupted for every later deref.
     *
     * THE PRE-FLIGHT: grow all six arrays BEFORE any copy or ownership
     * transfer, each success COMMITTED immediately (dst->X = nX). A
     * LATER refusal must not leak the EARLIER successes — a committed
     * realloc has already moved/freed the old block, and the moved
     * block's CONTENT is identical (realloc preserves), so committing
     * keeps dst owning exactly one live copy. A commit-then-refused dst
     * is therefore bit-identical to the pre-merge dst within the
     * counts: every count is unchanged (the counts are the only
     * authoritative bounds — every consumer indexes within them), every
     * array is valid, so the 0-return contract "leave dst UNCHANGED"
     * holds logically and byte-for-byte. On the first refusal: return 0
     * — the CALLERS free src themselves and never touch dst (the
     * mapLink loader's scene_free(ns) + free(ns) refusal arm; the
     * sh1_anm.c chara/re-bind callers' scene_free(&tmp) arms — the
     * W149 comment at the mapLink call site documents the same
     * "returned 0 WITHOUT scene_free(src)" contract).
     *
     * The rawTex ownership transfer (the mat copy loop below) stays in
     * the COPY phase, AFTER the pre-flight: a refused merge never moves
     * sheet ownership — src keeps owning its rawTex blocks, the
     * caller's scene_free(src) frees them exactly once (no leak, no
     * double-free).
     *
     * Zero-count corners: only grow when the new total is > 0 —
     * realloc(ptr, 0) is glibc's free+NULL (a FALSE OOM refusal, plus
     * the NULL clobber all over again), and a zero-total grow's copy
     * below is count-gated to a no-op anyway. Every loadable scene
     * carries texCount/matCount >= 1 (the loader folds the empty count
     * to 1) and a mergeable src has itemCount >= 1 (the gate above), so
     * the guards never fire on a real pair — they exist for the
     * hand-constructed degenerate corners only. */
    if (dst->texCount + src->texCount > 0) {
        TexInfo *ntex = (TexInfo *)realloc(dst->tex,
            (size_t)(dst->texCount + src->texCount) * sizeof(TexInfo));
        if (!ntex) return 0;
        dst->tex = ntex;
    }
    if (dst->matCount + src->matCount > 0) {
        MaterialInfo *nmat = (MaterialInfo *)realloc(dst->mat,
            (size_t)(dst->matCount + src->matCount) * sizeof(MaterialInfo));
        if (!nmat) return 0;
        dst->mat = nmat;
    }
    if (dst->vertCount + src->vertCount > 0) {
        float *nverts = (float *)realloc(dst->verts,
            (size_t)(dst->vertCount + src->vertCount) * 8 * sizeof(float));
        if (!nverts) return 0;
        dst->verts = nverts;
    }
    if (dst->idxCount + src->idxCount > 0) {
        uint32_t *nidxs = (uint32_t *)realloc(dst->idxs,
            (size_t)(dst->idxCount + src->idxCount) * sizeof(uint32_t));
        if (!nidxs) return 0;
        dst->idxs = nidxs;
    }
    if (src->texBlobSize) {
        uint8_t *nblob = (uint8_t *)realloc(dst->texBlob,
            dst->texBlobSize + src->texBlobSize);
        if (!nblob) return 0;
        dst->texBlob = nblob;
    }
    {
        /* src->itemCount > 0 (the gate above) — the total is always
         * positive here; kept in the same guard shape as its siblings
         * for the family's uniformity. */
        DrawItem *nitem = (DrawItem *)realloc(dst->item,
            (size_t)(dst->itemCount + src->itemCount) * sizeof(DrawItem));
        if (!nitem) return 0;
        dst->item = nitem;
    }
    /* ---- the copy phase: every loop is count-gated, none can fail ---- */
    for (int i = 0; i < src->texCount; i++) {
        dst->tex[texOff + i] = src->tex[i];
        if (dst->tex[texOff + i].w > 0)
            dst->tex[texOff + i].off += (uint32_t)blobOff;
    }
    for (int i = 0; i < src->matCount; i++) {
        dst->mat[matOff + i] = src->mat[i];
        if (dst->mat[matOff + i].texIdx >= 0)
            dst->mat[matOff + i].texIdx += texOff;
        /* W104-b3 (the batch3 corpus's first mapLink merge with rawTex):
         * the W103 rawTex sheets/rows are OWNED pointers — the shallow
         * struct copy above made dst and src SHARE them, and the
         * scene_free(src) at the end of the merge freed them while dst
         * still held the aliases, so the destination's own scene_free
         * DOUBLE-FREED them ("double free or corruption (out)" at exit;
         * reproduced 5/5 loading any batch3 room next to a batch3
         * neighbor — the pre-W103 corpus never hit this: hasRawTex was
         * always 0). Ownership TRANSFER: dst owns them from here, src
         * forgets them before scene_free(src) runs. */
        if (src->mat[i].hasRawTex) {
            src->mat[i].hasRawTex = 0;
            src->mat[i].rawTex.sheet = NULL;
            src->mat[i].rawTex.clut = NULL;
        }
    }
    memcpy(dst->verts + (size_t)dst->vertCount * 8, src->verts,
           (size_t)src->vertCount * 8 * sizeof(float));
    memcpy(dst->idxs + dst->idxCount, src->idxs,
           (size_t)src->idxCount * sizeof(uint32_t));
    if (src->texBlobSize) {
        memcpy(dst->texBlob + blobOff, src->texBlob, src->texBlobSize);
    }
    for (int i = 0; i < src->itemCount; i++) {
        DrawItem it = src->item[i];
        /* v43 (E-03-4): the -1 "no material" sentinel must survive the
         * merge — an unconditional += matOff turned it into matOff-1 >= 0
         * (s->matCount = nMats ? nMats : 1 at load, so matOff >= 1), a
         * VALID destination index, so the render-time skip (matIdx < 0 ||
         * matIdx >= matCount) never fired and the quad drew with the
         * destination map's last material. First-party GLBs always emit
         * "material" on every primitive (ipd2gltf.py:7491/:8079 — W186-I
         * re-pointed from the rotted :7133/:7721) — this
         * is the hand-edited/malformed-input class.                        */
        it.matIdx = (it.matIdx >= 0) ? it.matIdx + matOff : -1;
        it.vbase += vertOff;
        it.ibase += idxOff;
        it.buffer = -1;          /* legacy always-drawn (active chunk set) */
        it.addSeq = dst->itemCount + i;
        it.animIdx = -1;        /* neighbors render static (documented)    */
        it.animInst = 0;
        it.posedInst = -1;      /* v43 (E-03-2): posedInst was NOT reset —
                                  the lazy bind (sh1x_anims_draw_apply)
                                  runs AFTER this merge over the FULL item
                                  list and its name-based candidate filter
                                  + posedInst grouping could still bind a
                                  merged neighbor item to a MAIN driver   */
        it.nbMerged = 1;        /* v43 (E-03-1/E-03-2): merged neighbor
                                  item — (a) do not resolve its billboard
                                  buffer against the MAIN room's subcell
                                  windows (map.c:1387-1446: a neighbor
                                  chunk's billboards follow the NEIGHBOR's
                                  own chunk; always-drawn is the merge
                                  block's documented contract, see
                                  :799-801 above) and (b) non-bindable — checked
                                  at the top of the bind candidate loop
                                  (the "neighbors render static"
                                  contract, see :799-801 + the :892-893 inits below)   */
        dst->item[dst->itemCount + i] = it;
    }
    dst->texCount += src->texCount;
    dst->matCount += src->matCount;
    dst->vertCount += src->vertCount;
    dst->idxCount += src->idxCount;
    dst->itemCount += src->itemCount;
    dst->texBlobSize += src->texBlobSize;
    /* union bounds */
    if (src->bounds.bmin.x < dst->bounds.bmin.x) dst->bounds.bmin.x = src->bounds.bmin.x;
    if (src->bounds.bmin.y < dst->bounds.bmin.y) dst->bounds.bmin.y = src->bounds.bmin.y;
    if (src->bounds.bmin.z < dst->bounds.bmin.z) dst->bounds.bmin.z = src->bounds.bmin.z;
    if (src->bounds.bmax.x > dst->bounds.bmax.x) dst->bounds.bmax.x = src->bounds.bmax.x;
    if (src->bounds.bmax.y > dst->bounds.bmax.y) dst->bounds.bmax.y = src->bounds.bmax.y;
    if (src->bounds.bmax.z > dst->bounds.bmax.z) dst->bounds.bmax.z = src->bounds.bmax.z;
    v3 szv = v3_sub(dst->bounds.bmax, dst->bounds.bmin);
    dst->bounds.diag = v3_len(szv);
    scene_free(src);
    return 1;
}

/* ---- FLEET-5 (W108-a): the per-frame neighbour CHUNK-STREAM gate --------
 * THE ENGINE'S OWN LAW, verbatim from the decomp (src/bodyprog/world/map.c):
 *
 *   WorldMap_ChunkLoad (:740-807) — per tick:
 *     chunkX = FLOOR_TO_STEP(Q12_TO_Q8(posX), Q8(CHUNK_SIZE))  (:758-759;
 *     CHUNK_SIZE = 40.0f, formats/ipd.h:19 — 40 m cells; FLOOR_TO_STEP is
 *     the floor-division macro, arithmetic.h:113-114);
 *     iterate the 3x3 ring (curChunkZ/X = -1..1, :770-772); a neighbour
 *     cell loads ONLY when WorldMap_PaddedDistanceToChunkEdgeGet(posX,
 *     posZ, nextChunkX, nextChunkZ, isExterior) <= Q12(0.0f) (:780-781);
 *     the ring is exterior-only beyond the current cell (:774
 *     `terrain->isExterior || (curChunkX == 0 && curChunkZ == 0)`).
 *   WorldMap_PaddedDistanceToChunkEdgeGet (:704-719) — dist =
 *     WorldMap_DistanceToChunkEdgeGet(Q12_TO_Q8(posX), Q12_TO_Q8(posZ),
 *     chunkX, chunkZ); exterior: dist -= Q12(1.0f), clamped at 0 (:711-715);
 *     interior: unpadded.
 *   WorldMap_DistanceToChunkEdgeGet (:721-738) — the OUTSIDE_DIST macro
 *     per axis (:723-724) on the Q8 grid (chunkEdgeX = chunkX *
 *     Q8(CHUNK_SIZE) = chunkX*10240, :732-733), then vwRet3DLength(dx,
 *     Q12(0.0f), dz) (:737) — the fixed-point magnitude PRESERVES the
 *     input scale (vc_main.c:2944-2955: the shift/<< pair cancels;
 *     Math_Vector3MagCalc, math.h:204-205), so the whole law runs on the
 *     Q8 grid (256/m) — cross-evidenced by the engine's own Q8-typed pad on
 *     the SAME call family, Q8(4.5f) at map.c:1073.
 *   ACTIVE_CHUNK_COUNT_MAX = 4 (include/bodyprog/map/terrain.h:8);
 *     eviction: WorldMap_FreeChunkGet (:917-987) reclaims the least-close
 *     slot when the 4 are full; a chunk whose paddedDistanceToEdge == 0
 *     (the camera inside/on it — the room's OWN chunk) is NEVER evicted
 *     (:971-974 `if (curDist == Q12(0.0f)) continue;`).
 *
 * THE PAD, spelled exactly as the decomp does it: `dist -= Q12(1.0f)`
 * (map.c:711) subtracts the RAW 4096 from the Q8-scaled distance — on the
 * Q8 grid 4096 = 16 m (the decomp's own Q8-typed pad for the same
 * chunk-distance family is spelled Q8(4.5f) at :1073, so the scale mix
 * here is the decomp's own text). The exterior admission is therefore
 * distQ8 <= 4096 — the neighbour appears when the camera comes within
 * 16 m OUTSIDE its cell (0 inside the box). The brief's "1m PAD" reads
 * the Q12 macro's NAME, not the Q8 grid the subtraction lands on; this
 * port follows the arithmetic (the decomp is the authority).
 *
 * INTERIOR (W181-S5 — the W59 "boot queue set, no per-tick law" reading
 * was REFUTED): the engine's ring NEVER admits a neighbour cell for
 * interior maps (map.c:774 admits only the current chunk, dx=dz=0), and
 * the BOOT path runs the SAME law — game_boot.c:152-165 boots through
 * Fs_QueueChunksLoad -> WorldGfx_ChunksInitCheck -> WorldGfx_CloseRange-
 * ChunksInit -> WorldMap_ChunkLoad, whose interior ring admits ONLY the
 * position's own cell. The per-tick path (game_sys_states.c:185) is the
 * same call. The interior neighbours the PoC merges are therefore NEVER
 * admitted by the engine — not at boot, not per tick — and the ones that
 * somehow loaded would still be draw-masked (map.c:1128-1129 + :1136-
 * 1145: an interior chunk is drawn only when its cell == the projPos
 * cell). The gate applies the interior law below (own-cell-only
 * admission + the projPos draw match); --chunk-stream 0 restores the
 * static always-drawn merge for both classes (the A/B lever).
 *
 * The PoC port: the neighbours are STILL merged at boot (the merge
 * machinery is unchanged — no alloc churn); each merged neighbour's items
 * get a per-frame 'active chunk' draw flag computed from this law with
 * the ADMISSION point's engine Q8 position (the player-keyed `pos` of
 * WorldGfx_CloseRangeChunksInit when a player chara is staged — the
 * cutscene HERO; the render's own camera otherwise, the pre-W181 form).
 * The POP-IN is the law itself: as the point moves, a neighbour's items
 * appear exactly when its cell enters the 16 m pad (and the 3x3 ring —
 * a cell 2+ cells away is always >= 40 m out, so the pad alone implies
 * the ring, map.c:770-781).                    */
static int g_chunkStream = 1;   /* --chunk-stream 0 disables (regression A/B) */

/* OUTSIDE_DIST, map.c:723-724 — verbatim */
static int sh_cs_outside_dist(int val, int lo, int hi) {
    return (val < lo) ? (lo - val) : ((hi <= val) ? (val - hi) : 0);
}

/* WorldMap_DistanceToChunkEdgeGet, map.c:721-738 — the Q8-grid distance to
 * the cell's 40x40 box (0 inside). vwRet3DLength(dx, Q12(0), dz) is the
 * integer magnitude (SquareRoot0 of the squared sum — the double form is
 * exact for every Q8 sum in the world range; the engine's pre-shift
 * (vc_main.c:2950-2954) is an overflow guard whose quantization differs
 * only at >64 m magnitudes, past the admission pad either way).        */
static int sh_cs_dist_edge_q8(int posQ8x, int posQ8z, int chunkX, int chunkZ) {
    /* Q8(CHUNK_SIZE 40.0f) = 10240 — formats/ipd.h:19, map.c:732-733.
     * Unsigned multiply: the w64-s2 defined-wrap idiom (the subcell
     * window's own chunkEdgeX, sh1_water.c).                            */
    int edgeX = (int)((unsigned)chunkX * 10240u);
    int edgeZ = (int)((unsigned)chunkZ * 10240u);
    int dx = sh_cs_outside_dist(posQ8x, edgeX, edgeX + 10240);
    int dz = sh_cs_outside_dist(posQ8z, edgeZ, edgeZ + 10240);
    return (int)floor(sqrt((double)dx * dx + (double)dz * dz));
}

/* WorldMap_PaddedDistanceToChunkEdgeGet, map.c:704-719 — verbatim */
static int sh_cs_padded_dist_edge_q8(int posQ8x, int posQ8z,
                                     int chunkX, int chunkZ, int isExterior) {
    int dist = sh_cs_dist_edge_q8(posQ8x, posQ8z, chunkX, chunkZ);
    if (isExterior) {
        dist -= 4096;              /* map.c:711 — Q12(1.0f), raw 4096 on Q8 */
        if (dist < 0) dist = 0;    /* map.c:712-715 */
    }
    return dist;
}

/* The per-frame gate: vis[i] = 1 iff merged neighbour i's cell passes the
 * engine's ring admission at the ADMISSION point's ENGINE Q8 position AND
 * survives the active-chunk cap AND (interiors) the draw match. The cap
 * emulates the eviction law the brief sanctions ("rank by padded distance,
 * keep the closest") — the room's own chunk is always active (map.c:971-
 * 974: a paddedDistance == 0 chunk is never evicted) and is NOT counted
 * against the neighbours; the engine's own FreeChunkGet tie-break is
 * materialCount-first (map.c:977) — the ranking here is by the raw Q8
 * distance-to-edge (the monotone pre-clamp form of the padded distance:
 * every admitted chunk clamps to 0, so the raw value is the only
 * discriminator), ties by merge order.
 *
 * W181-S5 — THE INTERIOR LAW (the W59 "interior exempt" contract was
 * REFUTED by the boot-path read: game_boot.c:152-165 boots interiors
 * through the SAME Fs_QueueChunksLoad -> WorldGfx_ChunksInitCheck ->
 * WorldGfx_CloseRangeChunksInit -> WorldMap_ChunkLoad chain, and the ring
 * admits ONLY the position's own cell for interior maps — map.c:774
 * `terrain->isExterior || (curChunkX == 0 && curChunkZ == 0)` — at boot
 * too; the engine never loads, let alone draws, an interior neighbour
 * during the endings):
 *   admission — posQ8 is WorldGfx_CloseRangeChunksInit's `pos` (the
 *     player-keyed load point; the caller passes the legacy camera when
 *     no player chara is staged). The interior ring's own-cell-only
 *     constraint is the unpadded-distance admission
 *     (map.c:780-781): `PaddedDistanceToChunkEdgeGet(pos, ...) <= 0` with
 *     NO exterior pad means the point must be INSIDE the cell — i.e. the
 *     pos cell itself — EXCEPT at an exact cell edge: a pos on a multiple
 *     of 10240 Q8 measures OUTSIDE_DIST 0 from the LOWER cell's side too
 *     and would admit a neighbour the engine's own ring never considers
 *     (map.c:774: interiors gate on curChunkX == 0 && curChunkZ == 0 —
 *     only the FLOOR cell is ever a ring candidate). Unreachable in
 *     practice: every real interior is TwoActiveChunks (map_info.c:517-
 *     530) and the engine-faithful player point is align-clamped off
 *     every 2.5 m edge (draw.c:393-417, ported at sh1_water.c:2862-2883)
 *     — the corner needs a hostile/hand-made extras block. Off the
 *     exact-edge lattice, every merged neighbour whose cell is not the
 *     pos cell is never admitted.
 *   draw match — map.c:1128-1129 + :1136-1145
 *     (WorldMap_ChunksDraw's WorldMap_ChunkPositionMatchCheck): an
 *     interior chunk is drawn only when its cell equals terrain->chunkX/Z,
 *     which WorldMap_ChunkLoad set to the PROJPOS cell (:763-764) — so an
 *     admitted neighbour is also masked unless its cell == the projPos
 *     cell (projQ8 is that point; exterior maps short-circuit to always
 *     eligible, `return terrain->isExterior != false;` :1144).
 * The exterior path (admission pad + cap) is byte-identical to the
 * pre-W181 form.                                                            */
static void sh1x_chunkstream_gate(const Scene *sc, int posQ8x, int posQ8z,
                                  int projQ8x, int projQ8z,
                                  unsigned char vis[8]) {
    const Sh1xMapLink *ml = &sc->sh1x.mapLink;
    const int isExt = ml->isExterior;
    int n = sc->nbChunkCount;
    if (n > 8) n = 8;
    int keep = ml->activeChunks;
    if (keep < 1) keep = 1;
    if (keep > 4) keep = 4;       /* ACTIVE_CHUNK_COUNT_MAX, terrain.h:8 */
    keep -= 1;                    /* the room's own chunk always active  */
    int dist[8];
    for (int i = 0; i < 8; i++) vis[i] = 0;
    /* map.c:758-761 — the projPos cell (FLOOR_TO_STEP(Q12_TO_Q8(projPos),
     * Q8(CHUNK_SIZE)) on the Q8 grid; arithmetic.h:113-114's floor-step
     * form — the same idiom the subcell window uses) */
    int projChunkX = (projQ8x >= 0) ? (projQ8x / 10240)
                                    : ((projQ8x - 10239) / 10240);
    int projChunkZ = (projQ8z >= 0) ? (projQ8z / 10240)
                                    : ((projQ8z - 10239) / 10240);
    for (int i = 0; i < n; i++) {
        dist[i] = sh_cs_dist_edge_q8(posQ8x, posQ8z,
                                      sc->nbChunk[i].chunkX, sc->nbChunk[i].chunkZ);
        /* admission (map.c:780-781): PaddedDistanceToChunkEdgeGet <= 0 */
        vis[i] = (sh_cs_padded_dist_edge_q8(posQ8x, posQ8z,
                                            sc->nbChunk[i].chunkX,
                                            sc->nbChunk[i].chunkZ,
                                            isExt) <= 0) ? 1 : 0;
        /* the interior draw match (map.c:1136-1145) */
        if (vis[i] && !isExt &&
            (sc->nbChunk[i].chunkX != projChunkX ||
             sc->nbChunk[i].chunkZ != projChunkZ))
            vis[i] = 0;
    }
    /* the cap: drop the beyond-rank admitted cells (the eviction analog) */
    for (int i = 0; i < n; i++) {
        if (!vis[i]) continue;
        int rank = 0;
        for (int j = 0; j < n; j++) {
            if (!vis[j] || j == i) continue;
            if (dist[j] < dist[i] || (dist[j] == dist[i] && j < i)) rank++;
        }
        if (rank >= keep) vis[i] = 0;
    }
}

/* record one merged neighbour's cell + item range (called right after the
 * scene_merge that appended its items) */
static void sh1x_nbchunk_record(Scene *sc, int chunkX, int chunkZ,
                                int firstItem, int itemCount) {
    if (sc->nbChunkCount >= 8) return;      /* Sh1xMapLinkNb cap (8)      */
    if (firstItem < 0 || itemCount <= 0) return;
    sc->nbChunk[sc->nbChunkCount].chunkX = chunkX;
    sc->nbChunk[sc->nbChunkCount].chunkZ = chunkZ;
    sc->nbChunk[sc->nbChunkCount].firstItem = firstItem;
    sc->nbChunk[sc->nbChunkCount].itemCount = itemCount;
    sc->nbChunkCount++;
}

/* Load the mapLink neighbors of the room at glbPath into sc. Returns the
 * number merged. Rooms without mapLink extras or without join-data
 * neighbors are a no-op. W59: the old isExterior MERGE gate was RETIRED —
 * every join-data neighbor merges regardless of interior/exterior (the
 * W181-S5 law below then admits/draws them exactly like the engine).
 * WorldMap_MakeGrid (decomp world/map.c:386-419) attaches EVERY
 * <tag><XX><ZZ>.IPD of the map into the chunks grid — but the ADMISSION
 * is NOT unsplit: Fs_QueueChunksLoad's ring (map.c:774) admits all nine
 * cells for EXTERIOR maps and ONLY the own cell (dx=dz=0) for INTERIOR
 * ones, and WorldMap_ChunkPositionMatchCheck (map.c:1136-1145) draw-
 * matches the position cell for interiors (the Nowhere ER chain: e.g.
 * ERFDFE <-> ERFDFF, activeChunks=2 — the elevator bay's authentic
 * surroundings are the streamed neighbor chunk, not a door transition).
 * (W186-I: the old text claimed interiors stream "exactly like exterior
 * ones" and isExterior "never feeds the chunk load" — both false at the
 * pinned decomp; superseded by the W181-S5 block below.) isExterior
 * stays in the extras as the unbiased MAP_INFOS flag (it feeds the
 * env-pair drawCase, effects.c:221-268 — and the engine's own admission
 * + draw-match law above). */
static int sh1x_load_neighbors(Scene *sc, const char *glbPath) {
    if (!g_mapLinkLoad || !sc->sh1x.hasMapLink) return 0;
    if (!sc->sh1x.mapLink.nNbs) return 0;
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", glbPath);
    char *slash = strrchr(dir, '/');
#ifdef _WIN32
    /* W108: the RUN_THR.bat defect — the one-click .bat passes
     * "--glb input\\THRF9FD.glb" (backslash separators), and the dir
     * computation below saw NO '/' — strrchr(dir,'/') = NULL — so the
     * probe dir fell back to "." (the zip root, where no neighbour
     * GLB ever sits) and EVERY neighbour probed missed: Windows boots
     * merged NOTHING and the street showed the map-edge cliff, while
     * the same build on POSIX (forward slashes) merged the full ring.
     * The codebase's own Windows idiom (sh1_main.c:333-335,
     * sh1_platform.c:244-247, sh1_camdat.c:584-588) takes the LAST
     * separator of EITHER kind; this TU was simply missed. The mingw
     * twin byte-copies this TU, so the fix carries bytewise. */
    { char *bs = strrchr(dir, '\\');
      if (bs && (!slash || bs > slash)) slash = bs; }
#endif
    if (slash) *slash = 0;
    else snprintf(dir, sizeof(dir), ".");
    /* the ACTIVE room's own stem ("<ROOM>.glb" minus the extension) —
     * the self-reference guard compares against it (the ripper derives
     * neighbors from the filename GRID, WorldMap_MakeGrid map.c:405-422,
     * and skips dx==0&&dz==0 — ipd2gltf.py:_room_maplink — so a self
     * entry is purely the hostile/hand-edited class) */
    char selfName[24];
    {
        const char *base = glbPath;
        const char *sl2 = strrchr(glbPath, '/');
#ifdef _WIN32
        { const char *bs2 = strrchr(glbPath, '\\');
          if (bs2 && (!sl2 || bs2 > sl2)) sl2 = bs2; }   /* W108: same idiom */
#endif
        if (sl2) base = sl2 + 1;
        snprintf(selfName, sizeof(selfName), "%s", base);
        /* strip a ".glb"/".GLB" extension (hand-rolled: strcasecmp is not
         * strict-ANSI portable — the mingw twin byte-copies this TU) */
        size_t sl = strlen(selfName);
        if (sl > 4 && selfName[sl-4] == '.') {
            char e0 = selfName[sl-3], e1 = selfName[sl-2], e2 = selfName[sl-1];
            if (e0 >= 'A' && e0 <= 'Z') e0 += 32;
            if (e1 >= 'A' && e1 <= 'Z') e1 += 32;
            if (e2 >= 'A' && e2 <= 'Z') e2 += 32;
            if (e0 == 'g' && e1 == 'l' && e2 == 'b') selfName[sl-4] = 0;
        }
    }
    int loaded = 0;
    for (int n = 0; n < sc->sh1x.mapLink.nNbs; n++) {
        const Sh1xMapLinkNb *nb = &sc->sh1x.mapLink.nbs[n];
        /* W102 A7-F1 (the hostile-mapLink battery class — same family as
         * W89-e/W65/V42 D-5): the mapLink block is JSON in the GLB, so
         * neighbors[] is attacker-controlled even though the ripper only
         * emits the filename-grid form. THREE hostile shapes each merged
         * their room BEFORE this guard (verified: a list of [legit, dup,
         * self] printed "3 neighbor room(s) merged"):
         *  (a) SELF-REFERENCE (room == the active room): the whole room
         *      merged ONTO ITSELF — every item duplicated (z-fighting on
         *      the alpha prims, double the draw load);
         *  (b) DUPLICATE entries: the same neighbor merged twice — same
         *      duplication;
         *  (c) PATH-TRAVERSAL room ("../x/y"): the probe escapes the
         *      search dir (the engine's own form is tag + 4 hex digits,
         *      ConvertHexToS8 map.c:415-416 — no separators ever).
         * All three now skip SILENTLY (the mapLink contract: absent or
         * invalid neighbor = no-op). */
        int bad = 0;
        if (!nb->room[0]) bad = 1;                       /* empty name  */
        for (const char *c = nb->room; *c && !bad; c++)   /* separators  */
            if (*c == '/' || *c == '\\') bad = 1;
        if (!bad && nb->room[0] == '.' && nb->room[1] == '.') bad = 1;
        if (!bad) {                                      /* self        */
            int k, same = 1;
            for (k = 0; nb->room[k] || selfName[k]; k++) {
                char a = nb->room[k], b = selfName[k];
                if (a >= 'a' && a <= 'z') a -= 32;      /* case-blind   */
                if (b >= 'a' && b <= 'z') b -= 32;
                if (a != b) { same = 0; break; }
            }
            if (same) bad = 1;
        }
        if (!bad) {                                      /* duplicates   */
            /* W102 V5: case-blind like the self check — a case-variant
             * duplicate ([SU0203, su0203]) still merged twice pre-fix,
             * and on the case-insensitive Windows/mingw twin both probe
             * the same file anyway. */
            for (int p = 0; p < n; p++) {
                int k, same = 1;
                for (k = 0; sc->sh1x.mapLink.nbs[p].room[k] || nb->room[k]; k++) {
                    char a = sc->sh1x.mapLink.nbs[p].room[k], b = nb->room[k];
                    if (a >= 'a' && a <= 'z') a -= 32;  /* case-blind   */
                    if (b >= 'a' && b <= 'z') b -= 32;
                    if (a != b) { same = 0; break; }
                }
                if (same) { bad = 1; break; }
            }
        }
        if (bad) continue;
        char p[1024];
        int found = 0;
        /* W90c: probe the GLB's own dir first (the unchanged default —
         * the players' shipped-set contract), then every --maplink-dir
         * in order. First hit wins; none = the silent no-op.            */
        for (int d = -1; d < g_nMapLinkDirs && !found; d++) {
            const char *base = (d < 0) ? dir : g_mapLinkDirs[d];
            snprintf(p, sizeof(p), "%s/%s.glb", base, nb->room);
            FILE *f = fopen(p, "rb");   /* silent no-op when absent */
            if (!f) continue;
            fclose(f);
            found = 1;
        }
        if (!found) continue;
        Scene *ns = (Scene *)calloc(1, sizeof(Scene));
        if (!scene_load_glb_q(ns, p, 1)) {  /* parse failure: silent skip */
            free(ns);
            continue;
        }
        /* FLEET-5 (W108-a): capture the append range + the neighbour's
         * own cell BEFORE scene_merge — scene_merge's scene_free(src)
         * memsets the source, so ns->itemCount is gone afterwards. The
         * cell = the ROOM's mapLink chunk + this entry's dx/dz (the
         * absolute cell the ripper baked the neighbour's geometry at —
         * WorldMap_MakeGrid's filename grid, map.c:386-419, the same
         * derivation the extras' dx/dz carry).                           */
        int firstItem = sc->itemCount, nItems = ns->itemCount;
        if (scene_merge(sc, ns)) {
            loaded++;
            sh1x_nbchunk_record(sc,
                                sc->sh1x.mapLink.chunkX + nb->dx,
                                sc->sh1x.mapLink.chunkZ + nb->dz,
                                firstItem, nItems);
        } else {
            /* W149: a meshless-but-loadable neighbor (the v51 empty-cell
             * stub) reaches here — scene_merge returned 0 WITHOUT
             * scene_free(src), so the old `free(ns)` alone would LEAK
             * its tex/mat/item/verts/idxs/sh1x fields (pre-W149 the
             * loader rejected such GLBs before this point, so the leak
             * was unreachable). Free the fields too: the merged-nothing
             * contract stays the silent no-op it always was. */
            scene_free(ns);
        }
        free(ns);                     /* scene_free freed the fields */
    }
    return loaded;
}

