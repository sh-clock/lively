#!/usr/bin/env node
/* w128_d3_camtrack_audit.mjs — the W128-D (D3-F1/F2) JS-twin law gate.
 *
 * THE SCOPE: the D3 clipping audit's two HIGH divergences were in the
 * three.js viewer's OT emulation (tools/camtrack.html), while the C twin
 * already carried both laws (sh1_render.c:1075-1112 the w77 stretch;
 * sh1_water.c the per-quad OTZ walk):
 *   F1 (HIGH) the NEAR-PLANE CLIP: WebGL tore at its 0.05 m near plane
 *      what the PS1 stretches (SH_VERT fell to the raw clip path at the
 *      old `} else {` when clip.w <= 0; SH_FRAG discarded per-fragment
 *      at `depth <= 0.05`; the cull walk gated the far/nclip verdicts on
 *      qok = "every corner in front").
 *   F2 (HIGH) the PER-QUAD OTZ: the engine computes ONE OTZ per quad
 *      (the MAX-vertex SZ, `<=32 -> 32', addPrim tag[(OTZ>>1)>>2] —
 *      bodyprog_80056D8C.c:706-738) and paints the WHOLE quad at that
 *      bucket; the JS bucketed each VERTEX by its own depth (a steep
 *      quad's corners landed in different buckets).
 *
 * THE FIX (this wave): the flat per-quad OTZ slab attribute (shQotz,
 * computed in perVertexPass' walk, consumed by SH_VERT as the one
 * bucketDepth for every vertex of the quad) + the w77 saturate branch
 * in SH_VERT (behind corners pin to the PushSXY window edge — the C
 * twin's sh1_render.c:1075-1112 law verbatim: gte.cpp:382-399 PushSZ
 * SZ3=0, :414-420 UNR 0x1FFFF, :353-380 PushSXY [-1024,1023]) + the
 * near-discard gated to the non-psx path only + the qok gates removed
 * (the walk reads the saturated pins; the MAX takes the SZ3=0).
 *
 * WebGL itself is not headless-runnable here, so this gate asserts the
 * LAWS STRUCTURALLY on the real camtrack.html text (the shader source +
 * the walk code the browser would run), plus the numeric slab law
 * re-derived from the extracted expressions. The C-twin side of both
 * laws is proven numerically by tools/tests/w128_d3_clipharness.c
 * (raster_tri itself); the GTE saturate law is proven bit-exact by
 * tools/tests/gte_rtps_verbatim.py.
 *
 * usage: node w128_d3_camtrack_audit.mjs [camtrack.html]
 * exit:  0 all PASS, 1 any FAIL
 */
import { readFileSync } from 'fs';
import { dirname, join, resolve } from 'path';
import { fileURLToPath } from 'url';

const here = dirname(fileURLToPath(import.meta.url));
const HTML = resolve(process.argv[2] ?? join(here, '../../tools/camtrack.html'));
const html = readFileSync(HTML, 'utf8');

let PASS = 0, FAIL = 0;
const ok = (m) => { console.log('  PASS  ' + m); PASS++; };
const bad = (m) => { console.log('  **FAIL ' + m); FAIL++; };
const check = (cond, m) => { cond ? ok(m) : bad(m); };

/* extract the SH_VERT / SH_FRAG template literals (the exact source the
 * ShaderMaterial compiles) */
function extractTemplate(name) {
  const i = html.indexOf('const ' + name + ' = `');
  if (i < 0) return null;
  const j = html.indexOf('`;', i);
  return html.slice(i, j + 2);
}
const SH_VERT = extractTemplate('SH_VERT');
const SH_FRAG = extractTemplate('SH_FRAG');
check(!!SH_VERT && !!SH_FRAG, 'SH_VERT/SH_FRAG extracted from camtrack.html');

/* F1: the w77 saturate branch in SH_VERT */
check(SH_VERT.includes('attribute float shQotz;'),
      'F2: SH_VERT declares the flat per-quad OTZ slab attribute shQotz');
check(SH_VERT.includes('} else if (uPsx > 0.5) {'),
      'F1: SH_VERT has the dedicated behind-camera branch (clip.w <= 0)');
check(SH_VERT.includes('1183.0 / 320.0 * 2.0 - 1.0') &&
      SH_VERT.includes('-864.0 / 320.0 * 2.0 - 1.0') &&
      SH_VERT.includes('(-912.0) / 224.0 * 2.0') &&
      SH_VERT.includes('1135.0 / 224.0 * 2.0'),
      'F1: the pin targets are the PushSXY window edges (1183/-864/-912/1135 abs px)');
check(SH_VERT.includes('mvPosition.x > 0.0 ? (1183.0') &&
      SH_VERT.includes('mvPosition.y > 0.0 ? (1.0 - (-912.0)'),
      'F1: the pin direction is the view-space x/y sign (IR1/IR2 — the C twin law)');
check(SH_VERT.includes('vDepth = 0.0;             /* PushSZ saturation: SZ3 = 0 */'),
      'F1: the behind corner carries the saturated SZ3 = 0 depth');
check(!/if \(uPsx > 0\.5 && clip\.w > 0\.0\) \{[\s\S]*?\} else \{\s*gl_Position = clip;/.
      test(SH_VERT.slice(0, SH_VERT.indexOf('float bucketDepth') + 400)),
      'F1: the raw clip fall-through no longer swallows the near-plane class');
check(SH_VERT.includes('float bucketDepth = shQotz > 0.0 ? shQotz'),
      'F2: SH_VERT consumes the flat per-quad slab as the bucket depth');

/* F1: the near discard is gated to the non-psx path (the C twin's
 * --modern-only per-tri discard, sh1_water.c:4557) */
check(SH_FRAG.includes('if (uPsx < 0.5 && depth <= 0.05) discard;'),
      'F1: SH_FRAG keeps the 0.05 near discard ONLY on the non-psx path');
check(!/\bif \(depth <= 0\.05\) discard;\b/.test(SH_FRAG),
      'F1: the unconditional per-fragment near clip is gone');

/* F2: the flat slab law in perVertexPass' walk */
check(html.includes("qotz[vi0] = slabM; qotz[vi1] = slabM; qotz[vi2] = slabM;"),
      'F2: the walk writes the one slab onto every corner of the kept quad');
check(html.includes('if (mz < 32) mz = 32;        /* engine: OTZ <= 32 -> 32 */'),
      "F2: the OPAQUE slab carries the engine's `OTZ <= 32 -> 32' clamp");
check(html.includes("slabM = (mz >> 3) / 32 + (1.0 / 64.0);") &&
      html.includes('slabM = (cq8 >> 3) / 32 + (1.0 / 64.0);'),
      'F2: the slab is the OTZ>>3 bucket center (OPAQUE max-vertex / MASK anchor)');
check(html.includes('const q8 = Math.max(Math.floor(depths[viq] * 256) | 0, 0);'),
      'F1: the MAX-vertex OTZ takes the PushSZ-saturated 0 for behind corners');
check(!html.includes('if (qok[vi0] && qok[vi1] && qok[vi2] && (nv === 3 || qok[vi3]))'),
      'F1: the far-cull walk no longer gates on "every corner in front" (qok)');
check(!html.includes('nv === 4 && qok[vi0] && qok[vi1] && qok[vi2] && qok[vi3]'),
      'F1: the nclip walk no longer gates behind corners out of the verdict');
check(html.includes("a.qsx[i] = (mvx > 0 ? 1183 : mvx < 0 ? -864 : 160) * gteScaleX;") &&
      html.includes('a.qsy[i] = (mvy > 0 ? -912 : mvy < 0 ? 1135 : 112) * gteScaleY;'),
      'F1: the CPU walk carries the saturated behind-corner screen pins (the SXY FIFO)');
check(html.includes("geo.setAttribute('shQotz', qotz);"),
      'F2: the geometry carries the shQotz attribute (the shader binding)');

/* the numeric law: re-derive the slab expression for a few OTZ values
 * against the engine formula  bucketM = floor(mz/8)/32 + 1/64          */
function slabM(mz) { return (mz >> 3) / 32 + (1.0 / 64.0); }
let numOk = true;
for (const mz of [32, 33, 128, 512, 1024, 15584]) {
  const want = Math.floor(mz / 8) / 32 + 1.0 / 64.0;
  if (Math.abs(slabM(mz) - want) > 1e-12) numOk = false;
}
check(numOk, 'F2: the slab expression == the engine bucket formula floor(mz/8)/32 + 1/64');
/* the same-bucket tie: two quads in one bucket share ONE depth (the LIFO
 * tie falls to the draw order — the v5 law the flat slab preserves)     */
check(slabM(1024) === slabM(1024 + 7), 'F2: same-bucket quads share one slab depth (the LIFO tie)');

/* the whole HTML still parses as JS (every <script> block, the same
 * function-body form the browser compiles) — pre-existing non-JS
 * block 0 (JSON-LD style) is exempt                                  */
{
  const re = /<script\b[^>]*>([\s\S]*?)<\/script>/gi;
  let m, badBlocks = 0, i = 0;
  while ((m = re.exec(html))) {
    try { new Function(m[1]); } catch (e) { if (i > 0) badBlocks++; }
    i++;
  }
  check(badBlocks === 0, 'every camtrack.html script block parses (no template-literal breakage)');
}

console.log('== W128-D camtrack law gate: ' + PASS + ' pass, ' + FAIL + ' fail ==');
process.exit(FAIL ? 1 : 0);
