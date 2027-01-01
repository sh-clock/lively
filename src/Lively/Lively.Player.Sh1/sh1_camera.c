/* ==================================================================== */
/* CAMERA — verbatim port of tools/camtrack.html (the CamTrack Editor     */
/* reference).                                                             */
/*                                                                        */
/* evalTrack / phase01 / tri01 / angleAt / catmullRom(+Tangent) /         */
/* curveLUT / curveParamAt / curvePosAt / curveTangentAt /                */
/* normalFromTangent / evTargetQuat / updateTrackCam / turnStepLimited —  */
/* every function below mirrors its JS counterpart 1:1 (tickPlayback    */
/* lives in the playback twin: playback_step,                          */
/* sh1_playback_selfview.c:514).                                          */
/* ==================================================================== */
#define CAM_DEG (M_PI / 180.0)

/* tri01(u): u = ((u%2)+2)%2; return u < 1 ? u : 2 - u; */
static double tri01(double u) {
    u = fmod(fmod(u, 2.0) + 2.0, 2.0);
    return u < 1.0 ? u : 2.0 - u;
}
/* phase01(t, T, mode) */
static double cam_phase01(double t, double T, int mode) {
    if (!(T > 0)) return 0;
    double u = t / T;
    if (mode == LOOP_LOOP) return fmod(fmod(u, 1.0) + 1.0, 1.0);
    if (mode == LOOP_ONCE) return u < 1.0 ? u : 1.0;
    return tri01(u);                                  /* pingPong */
}
/* angleAt(t, a0, w, dir, min, max, mode) — free if !(max > min) */
static double cam_angle_at(double t, double a0, double w, double dir,
                           int hasBounds, double min, double max, int mode) {
    double v = a0 + dir * w * t;
    if (!hasBounds || !(max > min)) return v;         /* free rotation */
    double a = a0;
    if (a < min) a = min;
    if (a > max) a = max;                             /* clamp(a0,min,max) */
    double x = (a + dir * w * t) - min;
    double span = max - min;
    if (mode == LOOP_LOOP) return min + fmod(fmod(x, span) + span, span);
    if (mode == LOOP_ONCE) {
        double c = a + dir * w * t;
        if (c < min) c = min;
        if (c > max) c = max;
        return c;
    }
    /* pingPong */
    double k = floor(x / span);
    double r = x - k * span;
    /* W89-C: the twin's parity test is the NUMBER k % 2 (camtrack.html:7740
     * `((k % 2) + 2) % 2 === 0` — JS % on a number = fmod, no narrowing).
     * The old (long long)k cast is UB for |k| >= 2^63 (C11 6.3.1.4 — a
     * hostile bounded track: yawSpeedDegS 1e30 over a 1e-7-deg span puts
     * k ~ 1e37; the same W63-f2/W87-E2 float-cast-overflow class) while
     * the pure-double fmod is defined everywhere and is the exact JS
     * semantics: identical for every in-range k (k is integral, fmod
     * returns its exact parity; any integer-valued double >= 2^53 is an
     * even multiple of 2 -> fmod 0, both forms).                      */
    return (fmod(fmod(k, 2.0) + 2.0, 2.0) == 0.0) ? min + r : max - r;
}

/* ---- uniform Catmull-Rom + arc-length table (camdat constants) -------- */
#define CURVE_SAMPLES 64   /* fixed by the camdat format — do not change */

typedef struct {
    double *samples;      /* 3*(n-1)*CURVE_SAMPLES+3 — the JS's float64 table */
    double *cum;          /* cumulative chord distance at each sample */
    double *ms;           /* per-sample slope dx/dd for the Hermite map */
    int n1;               /* samples.length */
    double total;
} CurveLUT;

static void curve_at(const CamTrack *t, int i, v3 *out) {
    if (i < 0) i = 0;
    if (i > t->nPoints - 1) i = t->nPoints - 1;
    *out = t->points[i];
}
/* W139: catmullRom / catmullRomTangent build their samples in float64
 * (camtrack.html:7755-7775 — `out[i] = 0.5 * (2 * p1[i] + ...)`, the
 * float64 array pushed into the curve table). The old ports stored each
 * component through (float) at the SAMPLE — a rounding the JS performs
 * only once at the final gate, not per sample — and every chord/slope
 * downstream then measured the rounded table. The polynomial below runs
 * in double on the (accepted float32) anchors; the ONLY float store is
 * the consumer's final position/tangent return. */
static void catmull_rom(v3 p0, v3 p1, v3 p2, v3 p3, double u, double out[3]) {
    double u2 = u * u, u3 = u2 * u;
    const float *a = &p0.x, *b = &p1.x, *c = &p2.x, *d = &p3.x;
    for (int i = 0; i < 3; i++)
        out[i] = 0.5 * (2 * b[i] + (-a[i] + c[i]) * u +
            (2 * a[i] - 5 * b[i] + 4 * c[i] - d[i]) * u2 +
            (-a[i] + 3 * b[i] - 3 * c[i] + d[i]) * u3);
}
static void catmull_rom_tangent(v3 p0, v3 p1, v3 p2, v3 p3, double u,
                                double out[3]) {
    double u2 = u * u;
    const float *a = &p0.x, *b = &p1.x, *c = &p2.x, *d = &p3.x;
    for (int i = 0; i < 3; i++)
        out[i] = 0.5 * ((-a[i] + c[i]) +
            2 * (2 * a[i] - 5 * b[i] + 4 * c[i] - d[i]) * u +
            3 * (-a[i] + 3 * b[i] - 3 * c[i] + d[i]) * u2);
}
/* dist3 (camtrack.html:7491, Math.hypot) — the double chord; the sqrt
 * form is the file's established W132 tangent idiom (1 ulp vs hypot) */
static double cam_dist3_d(const double a[3], const double b[3]) {
    double dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    return sqrt(dx * dx + dy * dy + dz * dz);
}
static void curve_lut_build(const CamTrack *t, CurveLUT *lut) {
    int n = t->nPoints;
    int per = (n - 1) * CURVE_SAMPLES + 1;
    lut->samples = (double *)malloc(sizeof(double) * 3 * (size_t)per);
    lut->cum = (double *)malloc(sizeof(double) * (size_t)per);
    lut->ms = (double *)malloc(sizeof(double) * (size_t)per);
    lut->n1 = per;
    double total = 0;
    int k = 0;
    for (int s = 0; s < n - 1; s++) {
        for (int j = 0; j < CURVE_SAMPLES; j++) {
            v3 p0, p1, p2, p3;
            curve_at(t, s - 1, &p0); curve_at(t, s, &p1);
            curve_at(t, s + 1, &p2); curve_at(t, s + 2, &p3);
            double p[3];
            catmull_rom(p0, p1, p2, p3, (double)j / CURVE_SAMPLES, p);
            if (k > 0) total += cam_dist3_d(&lut->samples[(k - 1) * 3], p);
            lut->cum[k] = total;
            lut->samples[k * 3] = p[0];
            lut->samples[k * 3 + 1] = p[1];
            lut->samples[k * 3 + 2] = p[2];
            k++;
        }
    }
    double end[3] = { (double)t->points[n - 1].x, (double)t->points[n - 1].y,
                      (double)t->points[n - 1].z };
    total += cam_dist3_d(&lut->samples[(k - 1) * 3], end);
    lut->cum[k] = total;
    lut->samples[k * 3] = end[0];
    lut->samples[k * 3 + 1] = end[1];
    lut->samples[k * 3 + 2] = end[2];
    lut->total = total;

    /* per-sample slope dx/dd: EXACT rate K/|dseg(u_i)|, chord-secant fallback */
    for (int i = 0; i < per; i++) {
        int sg = i / CURVE_SAMPLES;
        if (sg > n - 2) sg = n - 2;
        double u = (double)(i - sg * CURVE_SAMPLES) / CURVE_SAMPLES;
        v3 p0, p1, p2, p3;
        curve_at(t, sg - 1, &p0); curve_at(t, sg, &p1);
        curve_at(t, sg + 1, &p2); curve_at(t, sg + 2, &p3);
        double dv[3];
        catmull_rom_tangent(p0, p1, p2, p3, u, dv);
        double L = sqrt(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
        if (L > 1e-9) {
            lut->ms[i] = CURVE_SAMPLES / L;
        } else {
            double a, b;
            if (i == 0) { a = lut->cum[0]; b = per > 1 ? lut->cum[1] : lut->cum[0] + 1; }
            else if (i == per - 1) { a = lut->cum[per - 2]; b = lut->cum[per - 1]; }
            else { a = lut->cum[i - 1]; b = lut->cum[i + 1]; }
            double w = b - a;
            lut->ms[i] = w > 1e-12 ? ((i == 0 || i == per - 1) ? 1.0 / w : 2.0 / w) : 0;
        }
    }
}
static void curve_lut_free(CurveLUT *lut) {
    free(lut->samples); free(lut->cum); free(lut->ms);
    memset(lut, 0, sizeof(*lut));
}
/* arc-length d -> spline parameter (binary search + monotone cubic
 * Hermite, Fritsch-Carlson clamped) */
static void curve_param_at(const CurveLUT *lut, double d, int *segOut, double *uOut, int *loOut) {
    const double *cum = lut->cum;
    int n = /* points */ (lut->n1 - 1) / CURVE_SAMPLES + 1;
    d = d < 0 ? 0 : (d > lut->total ? lut->total : d);
    int lo = 0, hi = lut->n1 - 1;
    while (hi - lo > 1) {
        int mid = (lo + hi) >> 1;
        if (cum[mid] <= d) lo = mid; else hi = mid;
    }
    double span = cum[hi] - cum[lo];
    double f = span > 1e-12 ? (d - cum[lo]) / span : 0;
    double M0 = lut->ms[lo] > 0 ? lut->ms[lo] : 0;
    double M1 = lut->ms[hi] > 0 ? lut->ms[hi] : 0;
    M0 *= span; M1 *= span;
    double mSum = M0 + M1;
    if (mSum > 3) { M0 *= 3 / mSum; M1 *= 3 / mSum; }
    double f2 = f * f, f3 = f2 * f;
    double x = lo + (f3 - 2 * f2 + f) * M0 + (-2 * f3 + 3 * f2) + (f3 - f2) * M1;
    int seg = (int)floor(x / CURVE_SAMPLES);
    if (seg > n - 2) seg = n - 2;
    double u = (x - seg * CURVE_SAMPLES) / CURVE_SAMPLES;
    if (u < 0) u = 0;
    if (u > 1) u = 1;
    *segOut = seg; *uOut = u; *loOut = lo;
}
static v3 curve_pos_at(const CamTrack *t, const CurveLUT *lut, double d) {
    int seg; double u; int lo;
    curve_param_at(lut, d, &seg, &u, &lo);
    v3 p0, p1, p2, p3;
    curve_at(t, seg - 1, &p0); curve_at(t, seg, &p1);
    curve_at(t, seg + 1, &p2); curve_at(t, seg + 2, &p3);
    double o[3];
    catmull_rom(p0, p1, p2, p3, u, o);
    v3 out = { (float)o[0], (float)o[1], (float)o[2] };  /* cast once at the store */
    return out;
}
static v3 curve_tangent_at(const CamTrack *t, const CurveLUT *lut, double d) {
    int seg; double u; int lo;
    curve_param_at(lut, d, &seg, &u, &lo);
    v3 p0, p1, p2, p3;
    curve_at(t, seg - 1, &p0); curve_at(t, seg, &p1);
    curve_at(t, seg + 1, &p2); curve_at(t, seg + 2, &p3);
    double tv[3];
    catmull_rom_tangent(p0, p1, p2, p3, u, tv);
    double L = sqrt(tv[0] * tv[0] + tv[1] * tv[1] + tv[2] * tv[2]);
    if (L < 1e-9) {
        /* degenerate derivative: fall back to the table chord (the JS's
         * sub3 on the float64 samples, camtrack.html:7890-7897) */
        for (int kk = lo; kk < lut->n1 - 1; kk++) {
            double c[3] = { lut->samples[(kk + 1) * 3] - lut->samples[kk * 3],
                            lut->samples[(kk + 1) * 3 + 1] - lut->samples[kk * 3 + 1],
                            lut->samples[(kk + 1) * 3 + 2] - lut->samples[kk * 3 + 2] };
            double cl = sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
            if (cl > 1e-9) { tv[0] = c[0]; tv[1] = c[1]; tv[2] = c[2]; L = cl; break; }
        }
    }
    /* normSafe (camtrack.html:7496): divide in double, [0,0,-1] default */
    if (L > 1e-9) {
        v3 out = { (float)(tv[0] / L), (float)(tv[1] / L), (float)(tv[2] / L) };
        return out;
    }
    v3 z = { 0.0f, 0.0f, -1.0f };
    return z;
}
/* lookMode "normal": N = normalize(cross(T, up)), +Y up; fallback chain
 * cross(T,+Z) then cross(T,+X); backward selects -N.
 * W139: normalFromTangent's internals run in float64 on both sides
 * (camtrack.html:7993-7998: normSafe / cross3 / Math.hypot checks); the
 * old float32 v3_cross/v3_len/v3_norm chain added roundings the JS
 * never performs. The T argument stays the caller's float32 store and
 * the return stays the float32 store — the file's established form. */
static v3 cam_normal_from_tangent(v3 T, int backward) {
    double t[3] = { (double)T.x, (double)T.y, (double)T.z };
    double l = sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
    if (l > 1e-9) { t[0] /= l; t[1] /= l; t[2] /= l; }
    else { t[0] = 0; t[1] = 0; t[2] = -1; }          /* normSafe default */
    double n[3];
    /* cross3(T, up) with up = +Y, then +Z, then +X (the fallback chain) */
    static const double up[3] = { 0, 1, 0 }, zp[3] = { 0, 0, 1 }, xp[3] = { 1, 0, 0 };
    const double *axis = up;
    for (int pass = 0; pass < 3; pass++) {
        n[0] = t[1] * axis[2] - t[2] * axis[1];
        n[1] = t[2] * axis[0] - t[0] * axis[2];
        n[2] = t[0] * axis[1] - t[1] * axis[0];
        double nl = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (pass < 2 && nl < (pass == 0 ? 1e-6 : 1e-9)) { axis = pass == 0 ? zp : xp; continue; }
        break;
    }
    double nl = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    v3 out;
    if (nl > 1e-9) {
        out.x = (float)(n[0] / nl); out.y = (float)(n[1] / nl); out.z = (float)(n[2] / nl);
    } else {
        out.x = 0.0f; out.y = 0.0f; out.z = -1.0f;     /* normSafe default */
    }
    return backward ? (v3){ -out.x, -out.y, -out.z } : out;
}

/* ---- polyline / zigzag math (camtrack.html, verbatim) ------------------
   A polyline is a line with multiple turns: straight segments joining the
   waypoints (points[]) at constant speedMS. Arc length is EXACT here (sum
   of segment lengths) — no chord table: binary-search the cumulative
   lengths, walk into the segment, lerp. lookMode 'path' uses the exact
   segment direction (piecewise constant — corners are true corners).
   zigzag reuses the same walk over an auto-generated waypoint list (pure
   function of its parameters).                                        */
typedef struct {
    double *P;                /* waypoints as [x,y,z] triplets — the JS's
                              * float64 table (pointsLUT keeps P verbatim,
                              * camtrack.html:7911-7917); the polyline path
                              * widens the loader's float32 anchors exactly,
                              * the zigzag path stores the derived float64
                              * waypoints (no (float) store — see below) */
    int n;                    /* P.length                                */
    double *cum;              /* cumulative chord lengths (n entries)    */
    double total;
} PolyLUT;

/* the shared chord walk: cum from the double chords — the JS's dist3
 * (camtrack.html:7491, Math.hypot; the sqrt form is the file's W132
 * tangent idiom, 1 ulp) — the old v3_dist ran the diff/dot/sqrtf chain
 * in float32 on every segment */
static void poly_lut_chords(PolyLUT *lut) {
    double total = 0;
    lut->cum[0] = 0;
    for (int i = 0; i < lut->n - 1; i++) {
        double dx = lut->P[(i + 1) * 3] - lut->P[i * 3];
        double dy = lut->P[(i + 1) * 3 + 1] - lut->P[i * 3 + 1];
        double dz = lut->P[(i + 1) * 3 + 2] - lut->P[i * 3 + 2];
        total += sqrt(dx * dx + dy * dy + dz * dz);
        lut->cum[i + 1] = total;
    }
    lut->total = total;
}

/* pointsLUT(P): cumulative chord lengths over a waypoint array */
static void poly_lut_build(const v3 *P, int n, PolyLUT *lut) {
    lut->n = n;
    lut->P = (double *)malloc(sizeof(double) * 3 * (size_t)(n > 0 ? n : 1));
    lut->cum = (double *)malloc(sizeof(double) * (size_t)(n > 0 ? n : 1));
    for (int i = 0; i < n; i++) {   /* widen the float32 anchors exactly */
        lut->P[i * 3] = (double)P[i].x;
        lut->P[i * 3 + 1] = (double)P[i].y;
        lut->P[i * 3 + 2] = (double)P[i].z;
    }
    poly_lut_chords(lut);
}
static void poly_lut_free(PolyLUT *lut) {
    free(lut->P); free(lut->cum);
    memset(lut, 0, sizeof(*lut));
}
/* polyParamAt(lut, d) -> {seg, f}: binary-search cum[], then the linear
   fraction inside the segment (constant speed is exact by construction) */
static void poly_param_at(const PolyLUT *lut, double d, int *segOut, double *fOut) {
    const double *cum = lut->cum;
    int n = lut->n;
    if (d < 0) d = 0;
    if (d > lut->total) d = lut->total;
    int lo = 0, hi = n - 1;
    while (hi - lo > 1) {
        int mid = (lo + hi) >> 1;
        if (cum[mid] <= d) lo = mid; else hi = mid;
    }
    double span = cum[hi] - cum[lo];
    double f = span > 1e-12 ? (d - cum[lo]) / span : 0;
    *segOut = lo;
    *fOut = f;
}
static v3 poly_pos_at(const PolyLUT *lut, double d) {
    int seg; double f;
    poly_param_at(lut, d, &seg, &f);
    /* W139: the lerp3 form verbatim (a + (b - a) * f) in double on the
     * float64 table, cast once at the store — the JS's polyPosAt
     * (camtrack.html:7938-7941) lerps the float64 table in float64; the
     * old v3_scale/v3_add chain ran the float32 form a*(1-f)+b*f. */
    v3 out;
    out.x = (float)(lut->P[seg * 3] +
                    (lut->P[(seg + 1) * 3] - lut->P[seg * 3]) * f);
    out.y = (float)(lut->P[seg * 3 + 1] +
                    (lut->P[(seg + 1) * 3 + 1] - lut->P[seg * 3 + 1]) * f);
    out.z = (float)(lut->P[seg * 3 + 2] +
                    (lut->P[(seg + 1) * 3 + 2] - lut->P[seg * 3 + 2]) * f);
    return out;
}
/* polyTangentAt: segment direction, skipping zero-length segments forward,
   then backward (degenerate anchors); fallback [0,0,-1]
   W139: sub3 + the > 1e-9 checks + normSafe run in float64 in the JS
   (camtrack.html:7943-7955); the old float32 v3_sub/v3_len/v3_norm chain
   added roundings the reference never performs. */
static v3 poly_tangent_at(const PolyLUT *lut, double d) {
    int seg; double f;
    poly_param_at(lut, d, &seg, &f);
    const double *P = lut->P;
    int n = lut->n;
    for (int i = seg; i < n - 1; i++) {
        double t[3] = { P[(i + 1) * 3] - P[i * 3],
                        P[(i + 1) * 3 + 1] - P[i * 3 + 1],
                        P[(i + 1) * 3 + 2] - P[i * 3 + 2] };
        double L = sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
        if (L > 1e-9)
            return (v3){ (float)(t[0] / L), (float)(t[1] / L), (float)(t[2] / L) };
    }
    for (int i = seg - 1; i >= 0; i--) {
        double t[3] = { P[(i + 1) * 3] - P[i * 3],
                        P[(i + 1) * 3 + 1] - P[i * 3 + 1],
                        P[(i + 1) * 3 + 2] - P[i * 3 + 2] };
        double L = sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
        if (L > 1e-9)
            return (v3){ (float)(t[0] / L), (float)(t[1] / L), (float)(t[2] / L) };
    }
    { v3 z = {0, 0, -1}; return z; }
}
/* zigzagPoints(tr): lawnmower / boustrophedon sweep over a sizeX x sizeZ
   rectangle centered at center — lanes passes along X, alternating
   direction, advancing sizeZ/(lanes-1) in Z between passes. Pure function
   of params. 2*lanes waypoints (max 128 for lanes<=64).
   W139: the JS pushes the float64 waypoints straight into the LUT
   (camtrack.html:7959-7972, the pushes at :7967-7969); the old port
   stored each through (float) into a v3 scratch — a
   rounding the reference never performs on the derived waypoints. */
static int cam_zigzag_points(const CamTrack *tr, double out[3 * 128]) {
    double cx = (double)tr->center.x, cy = (double)tr->center.y,
           cz = (double)tr->center.z;
    double w = tr->sizeX > 0.01 ? tr->sizeX : 0.01;   /* Math.max(sizeX,0.01) */
    double d = tr->sizeZ > 0.01 ? tr->sizeZ : 0.01;
    int lanes = tr->lanes >= 2 ? tr->lanes : 2;       /* Math.max(2, round) */
    double dz = d / (lanes - 1);
    int k = 0;
    int side = -1;                                    /* first pass -X -> +X */
    for (int i = 0; i < lanes; i++) {
        double z = cz - d / 2 + i * dz;
        out[k * 3] = cx + side * w / 2;
        out[k * 3 + 1] = cy;
        out[k * 3 + 2] = z;
        k++;
        side = -side;
        out[k * 3] = cx + side * w / 2;
        out[k * 3 + 1] = cy;
        out[k * 3 + 2] = z;
        k++;
    }
    return k;
}
/* the zigzag waypoint scratch (max 2*64) — the JS's float64 waypoints */
static void cam_zigzag_lut(const CamTrack *tr, double scratch[3 * 128], PolyLUT *lut) {
    int n = cam_zigzag_points(tr, scratch);
    lut->n = n;
    lut->P = (double *)malloc(sizeof(double) * 3 * (size_t)(n > 0 ? n : 1));
    lut->cum = (double *)malloc(sizeof(double) * (size_t)(n > 0 ? n : 1));
    memcpy(lut->P, scratch, sizeof(double) * 3 * (size_t)n);
    poly_lut_chords(lut);
}

/* evalTrack(tr, time) — the full camdat reference implementation */
typedef struct {
    v3 pos;
    v3 lookAt;
    int hasLookAt;
    double yaw, pitch;        /* degrees (lookMode fixed) */
    float fovDeg;
} TrackEv;

static TrackEv camtrack_eval(const CamTrack *tr, double time) {
    TrackEv ev;
    memset(&ev, 0, sizeof(ev));
    ev.fovDeg = tr->fovDeg;
    if (tr->type == TRK_LINE) {
        /* W139: dist3 in double (camtrack.html:7491, Math.hypot; the
         * sqrt form is the file's W132 tangent idiom) — the old v3_dist
         * ran the float32 diff/dot/sqrtf chain on the chord */
        double dx = (double)tr->end.x - (double)tr->start.x;
        double dy = (double)tr->end.y - (double)tr->start.y;
        double dz = (double)tr->end.z - (double)tr->start.z;
        double L = sqrt(dx * dx + dy * dy + dz * dz);
        double T = L / (tr->speedMS > 1e-6 ? tr->speedMS : 1e-6);
        double s = cam_phase01(time, T, tr->loopMode);
        /* W139: the lerp3 form verbatim — a + (b - a) * s computed in double
         * (the JS's own op order, camtrack.html:7492 `lerp3`, used at :8008)
         * and cast ONCE at the ev.pos store. The old form
         * v3_scale(start,(float)(1-s)) + v3_scale(end,(float)s) ran the
         * multiply-add chain in float32 AND with a formula the reference
         * never uses (a*(1-s)+b*s vs a+(b-a)*s): on the authored grid
         * ~40% of (a,b,s) samples store a different float32 pos and ~0.29%
         * flip the engine Q12 trunc (e.g. start.x=50.2268, end.x=52.7923,
         * s=0.913375298: old C 52.570068359375 -> Q12 215327, the JS
         * 52.570064544677734 -> Q12 215326 — one 4096-grid step). Same
         * class as the W132 circle/figure-8 fix (the double-then-cast
         * law; the anchors stay the loader's float32 stores). */
        double px = (double)tr->start.x +
                    ((double)tr->end.x - (double)tr->start.x) * s;
        double py = (double)tr->start.y +
                    ((double)tr->end.y - (double)tr->start.y) * s;
        double pz = (double)tr->start.z +
                    ((double)tr->end.z - (double)tr->start.z) * s;
        ev.pos.x = (float)px;
        ev.pos.y = (float)py;
        ev.pos.z = (float)pz;
        if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY) {
            double u = T > 0 ? time / T : 0;
            int returning = tr->loopMode == LOOP_PINGPONG &&
                            fmod(fmod(u, 2.0) + 2.0, 2.0) >= 1.0;
            /* W139: normSafe on the double segment vector (camtrack.html
             * :7985 `normSafe(returning ? sub3(start, end) :
             * sub3(end, start))`, Math.hypot); the old v3_norm ran the
             * float32 chain. Cast once at the v3 store. */
            double tdx = returning ? (double)tr->start.x - (double)tr->end.x
                                   : (double)tr->end.x - (double)tr->start.x;
            double tdy = returning ? (double)tr->start.y - (double)tr->end.y
                                   : (double)tr->end.y - (double)tr->start.y;
            double tdz = returning ? (double)tr->start.z - (double)tr->end.z
                                   : (double)tr->end.z - (double)tr->start.z;
            double tL = sqrt(tdx * tdx + tdy * tdy + tdz * tdz);
            /* W198: the lookAt sum rides the twin's f64 add3 (camtrack.html
             * :7985 `add3(pos, normSafe(...))`; add3 :7466) — the JS sums the
             * float64 pos and tangent and rounds ONCE, at the engine gate's
             * Math.fround (sh1LookQ12(f32(lookAt[0])), :9285); it never
             * materializes a float32 tangent or a float32 sum. The old
             * `ev.lookAt = v3_add(ev.pos, tan)` ran the float32 add of the
             * two float32 stores: the operand pre-rounding (f32 pos + f32
             * tangent vs the JS's float64 operands) flips the stored sum on
             * ~25.7% of (pos,tan) samples (1 ulp32; the pos operand carries
             * ~24 of the ~25.7 points), ~0.25% flip a Q12 unit and ~3e-4 a
             * dQ8 (>>4) — one 0.088 deg ratan2 grid step. The W132/W139
             * double-then-cast-once law now reaches the 14 lookAt sites:
             * the lerp value and the tangent quotients stay in double
             * through the add, ONE cast at the lookAt store. */
            double tnx = 0.0, tny = 0.0, tnz = -1.0;   /* normSafe default */
            if (tL > 1e-9) { tnx = tdx / tL; tny = tdy / tL; tnz = tdz / tL; }
            ev.lookAt.x = (float)(px + tnx);
            ev.lookAt.y = (float)(py + tny);
            ev.lookAt.z = (float)(pz + tnz);
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_NORMAL) {
            double u = T > 0 ? time / T : 0;
            int returning = tr->loopMode == LOOP_PINGPONG &&
                            fmod(fmod(u, 2.0) + 2.0, 2.0) >= 1.0;
            double tdx = returning ? (double)tr->start.x - (double)tr->end.x
                                   : (double)tr->end.x - (double)tr->start.x;
            double tdy = returning ? (double)tr->start.y - (double)tr->end.y
                                   : (double)tr->end.y - (double)tr->start.y;
            double tdz = returning ? (double)tr->start.z - (double)tr->end.z
                                   : (double)tr->end.z - (double)tr->start.z;
            double tL = sqrt(tdx * tdx + tdy * tdy + tdz * tdz);
            v3 tan = tL > 1e-9
                ? (v3){ (float)(tdx / tL), (float)(tdy / tL), (float)(tdz / tL) }
                : (v3){ 0.0f, 0.0f, -1.0f };   /* normSafe default */
            /* W198: the sum rides the f64 add3 with the f64 pos (the 'path'
             * note above); the normal operand stays the helper's float32
             * store law (cam_normal_from_tangent casts once at its return —
             * the surviving operand class, disclosed in the W198 PR). */
            v3 nrm = cam_normal_from_tangent(tan, tr->normalDirection);
            ev.lookAt.x = (float)(px + (double)nrm.x);
            ev.lookAt.y = (float)(py + (double)nrm.y);
            ev.lookAt.z = (float)(pz + (double)nrm.z);
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_POINT) {
            ev.lookAt = tr->lookAt;
            ev.hasLookAt = 1;
        } else {
            ev.yaw = tr->yawDeg;
            ev.pitch = tr->pitchDeg;
        }
    } else if (tr->type == TRK_CIRCLE) {
        double dir = tr->direction ? -1.0 : 1.0;
        int bounded = tr->arcBounds && tr->arcMaxDeg > tr->arcMinDeg;
        double w = fabs(tr->speedDegS);
        double th = cam_angle_at(time, tr->startAngleDeg, w, dir, bounded,
                                 bounded ? tr->arcMinDeg : 0, bounded ? tr->arcMaxDeg : 0,
                                 tr->loopMode);
        double rad = th * CAM_DEG;
        /* W132: compute in double (the JS's own op order) and cast ONCE
         * at the store — the old (float)cos/(float)sin cast rounded the
         * trig value to float32 BEFORE the product, adding a second
         * rounding the reference never performs (the spiral branch below
         * already keeps this rule). On the editor grid this flips a Q12
         * yaw step: circle r=13.75, start 19 deg, t=0 -> JS rot.vy -808,
         * the old C -807. */
        double px = (double)tr->center.x + (double)tr->radiusX * cos(rad);
        double py = (double)tr->center.y;
        double pz = (double)tr->center.z + (double)tr->radiusZ * sin(rad);
        ev.pos.x = (float)px;
        ev.pos.y = (float)py;
        ev.pos.z = (float)pz;
        /* W117: the bounded pingPong RETURN leg — cam_angle_at reflects
         * the sweep on odd k (max->min), so the travel direction flips
         * and the tangent must flip with it (the same `returning` law
         * every other track type carries; the Help contract states it:
         * "reversed on the pingPong return leg, same rule as path").
         * A free (unbounded) circle never reverses. */
        double tdir = dir;
        if (bounded && tr->loopMode == LOOP_PINGPONG) {
            double a0c = tr->startAngleDeg;
            if (a0c < (double)tr->arcMinDeg) a0c = tr->arcMinDeg;
            if (a0c > (double)tr->arcMaxDeg) a0c = tr->arcMaxDeg;
            double xw = (a0c + dir * w * time) - (double)tr->arcMinDeg;
            double spanw = (double)tr->arcMaxDeg - (double)tr->arcMinDeg;
            double uw = spanw > 0 ? xw / spanw : 0;
            if (fmod(fmod(uw, 2.0) + 2.0, 2.0) >= 1.0) tdir = -dir;
        }
        if (tr->lookMode == LOOK_CENTER) {
            ev.lookAt = tr->center;                /* lookMode 'center' */
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_POINT) {
            ev.lookAt = tr->lookAt;
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY) {
            /* tangent look: [tdir*-radiusX*sin, 0, tdir*radiusZ*cos] normalized */
            double tx = -(double)tr->radiusX * sin(rad), tz = (double)tr->radiusZ * cos(rad);
            double Ll = sqrt(tx * tx + tz * tz);
            /* W198-F2 corrected (the PRV-Q verdict): the twin's guard is
             * `Math.hypot(tx, tz) || 1` (camtrack.html:8046) — JS `||`
             * fires on EVERY falsy number: 0, -0 and NaN (NaN || 1 -> 1,
             * node-proven — NaN is falsy, not truthy as the first W198
             * reading claimed). The exact C law: `Ll == 0.0 ||
             * isnan(Ll)`. The old `< 1e-9` reset also caught every
             * 0 < Ll < 1e-9, dividing out the tiny length where the JS
             * divides by the tiny value (it substitutes nothing); on
             * NaN the old form agreed only by accident (NaN < 1e-9 is
             * false -> the NaN passed through). Dead-on-data both
             * loaders: radiusX/radiusZ clamp >= 0.01 (sh1_camdat.c:404-
             * 405; the JS Math.max(...,0.01), camtrack.html:8574-8575),
             * so a live Ll >= 0.01 — the guard never fires on authored
             * data. The sqrt form stays (the W132 <=1-ulp hypot idiom). */
            if (Ll == 0.0 || isnan(Ll)) Ll = 1.0;
            /* W198: the sum rides the twin's f64 add3 (camtrack.html:8047
             * `add3(pos, [tdir * tx / L, 0, tdir * tz / L])`) — the line
             * branch's note; one cast at the lookAt store. */
            double tnx = tdir * tx / Ll, tny = 0.0, tnz = tdir * tz / Ll;
            ev.lookAt.x = (float)(px + tnx);
            ev.lookAt.y = (float)(py + tny);
            ev.lookAt.z = (float)(pz + tnz);
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_NORMAL) {
            double tx = -(double)tr->radiusX * sin(rad), tz = (double)tr->radiusZ * cos(rad);
            double Ll = sqrt(tx * tx + tz * tz);
            /* W198-F2 corrected: the falsy || 1 law — the :548 note (the
             * JS twin of this branch: camtrack.html:8050). */
            if (Ll == 0.0 || isnan(Ll)) Ll = 1.0;
            v3 tan = { (float)(tdir * tx / Ll), 0, (float)(tdir * tz / Ll) };
            /* W198: the sum rides the f64 add3 with the f64 pos (the line
             * 'path' note); the normal operand stays the helper's f32 law. */
            v3 nrm = cam_normal_from_tangent(tan, tr->normalDirection);
            ev.lookAt.x = (float)(px + (double)nrm.x);
            ev.lookAt.y = (float)(py + (double)nrm.y);
            ev.lookAt.z = (float)(pz + (double)nrm.z);
            ev.hasLookAt = 1;
        } else {
            ev.yaw = tr->yawDeg;
            ev.pitch = tr->pitchDeg;
        }
    } else if (tr->type == TRK_CURVE) {
        CurveLUT lut;
        curve_lut_build(tr, &lut);
        double T = lut.total / (tr->speedMS > 1e-6 ? tr->speedMS : 1e-6);
        double s = cam_phase01(time, T, tr->loopMode);
        double d = s * lut.total;
        ev.pos = curve_pos_at(tr, &lut, d);
        if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY) {
            double u = T > 0 ? time / T : 0;
            int returning = tr->loopMode == LOOP_PINGPONG &&
                            fmod(fmod(u, 2.0) + 2.0, 2.0) >= 1.0;
            v3 tan = curve_tangent_at(tr, &lut, d);
            if (returning) tan = v3_scale(tan, -1.0f);
            /* W198: the sum takes the twin's add3 form (camtrack.html:8063
             * `add3(pos, returning ? [-t[0],…] : tan)`) — but both operands
             * here are the helpers' float32 stores (curve_pos_at /
             * curve_tangent_at cast once inside, the W139 storage law), so
             * the operand pre-rounding class SURVIVES at this site; only the
             * SUM's own rounding is law-exact (the double add, one cast at
             * the store — numerically identical to the old v3_add here).
             * Disclosed in the W198 PR body. */
            ev.lookAt.x = (float)((double)ev.pos.x + (double)tan.x);
            ev.lookAt.y = (float)((double)ev.pos.y + (double)tan.y);
            ev.lookAt.z = (float)((double)ev.pos.z + (double)tan.z);
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_NORMAL) {
            double u = T > 0 ? time / T : 0;
            int returning = tr->loopMode == LOOP_PINGPONG &&
                            fmod(fmod(u, 2.0) + 2.0, 2.0) >= 1.0;
            v3 tan = curve_tangent_at(tr, &lut, d);
            if (returning) tan = v3_scale(tan, -1.0f);
            /* W198: the add3 form on the helpers' float32 stores — the
             * curve 'path' note above (the operand class survives). */
            v3 nrm = cam_normal_from_tangent(tan, tr->normalDirection);
            ev.lookAt.x = (float)((double)ev.pos.x + (double)nrm.x);
            ev.lookAt.y = (float)((double)ev.pos.y + (double)nrm.y);
            ev.lookAt.z = (float)((double)ev.pos.z + (double)nrm.z);
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_POINT) {
            ev.lookAt = tr->lookAt;
            ev.hasLookAt = 1;
        } else {
            ev.yaw = tr->yawDeg;
            ev.pitch = tr->pitchDeg;
        }
        curve_lut_free(&lut);
    } else if (tr->type == TRK_POLYLINE) {
        PolyLUT lut;
        poly_lut_build(tr->points, tr->nPoints, &lut);
        double T = lut.total / (tr->speedMS > 1e-6 ? tr->speedMS : 1e-6);
        double s = cam_phase01(time, T, tr->loopMode);
        double d = s * lut.total;
        ev.pos = poly_pos_at(&lut, d);
        if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY || tr->lookMode == LOOK_NORMAL) {
            double u = T > 0 ? time / T : 0;
            int returning = tr->loopMode == LOOP_PINGPONG &&
                            fmod(fmod(u, 2.0) + 2.0, 2.0) >= 1.0;
            v3 tan = poly_tangent_at(&lut, d);
            v3 tanT = returning ? v3_scale(tan, -1.0f) : tan;
            /* W198: the add3 form (camtrack.html:8083/:8084) on the helpers'
             * float32 stores — the curve 'path' note (the operand class
             * survives; the sum's own rounding is law-exact). */
            if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY) {
                ev.lookAt.x = (float)((double)ev.pos.x + (double)tanT.x);
                ev.lookAt.y = (float)((double)ev.pos.y + (double)tanT.y);
                ev.lookAt.z = (float)((double)ev.pos.z + (double)tanT.z);
            } else {
                v3 nrm = cam_normal_from_tangent(tanT, tr->normalDirection);
                ev.lookAt.x = (float)((double)ev.pos.x + (double)nrm.x);
                ev.lookAt.y = (float)((double)ev.pos.y + (double)nrm.y);
                ev.lookAt.z = (float)((double)ev.pos.z + (double)nrm.z);
            }
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_POINT) {
            ev.lookAt = tr->lookAt;
            ev.hasLookAt = 1;
        } else {
            ev.yaw = tr->yawDeg;
            ev.pitch = tr->pitchDeg;
        }
        poly_lut_free(&lut);
    } else if (tr->type == TRK_SPIRAL) {
        double dir = tr->direction ? -1.0 : 1.0;
        double sweep = fabs((double)tr->turns) * 360.0;
        double T = sweep / (tr->speedDegS > 1e-6 ? tr->speedDegS : 1e-6);
        double f = cam_phase01(time, T, tr->loopMode);
        double th = (tr->startAngleDeg + dir * sweep * f) * CAM_DEG;
        double r = tr->radiusStart + (tr->radiusEnd - tr->radiusStart) * f;
        /* compute in double (same op order as the JS) then cast once: keeps
         * catastrophic cancellation (huge yStart/yEnd spans) as exact as the
         * float32 storage of the result allows                        */
        double px = (double)tr->center.x + r * cos(th);
        double py = (double)tr->center.y + (double)tr->yStart +
                    ((double)tr->yEnd - (double)tr->yStart) * f;
        double pz = (double)tr->center.z + r * sin(th);
        ev.pos.x = (float)px;
        ev.pos.y = (float)py;
        ev.pos.z = (float)pz;
        if (tr->lookMode == LOOK_CENTER) {
            ev.lookAt = tr->center;
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_POINT) {
            ev.lookAt = tr->lookAt;
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY || tr->lookMode == LOOK_NORMAL) {
            double u = T > 0 ? time / T : 0;
            int returning = tr->loopMode == LOOP_PINGPONG &&
                            fmod(fmod(u, 2.0) + 2.0, 2.0) >= 1.0;
            /* analytic d(pos)/df — the exact spiral tangent: dth per unit f,
             * dr and dy are the (constant) interpolation rates */
            double dth = dir * sweep * CAM_DEG;
            double dr = tr->radiusEnd - tr->radiusStart;
            double dy = tr->yEnd - tr->yStart;
            /* W139: normalize the double tangent, cast ONCE at the store —
             * the JS normalizes the float64 components (normSafe,
             * camtrack.html:8105-8106 `normSafe([dr * Math.cos(th) -
             * r * Math.sin(th) * dth, dy, ...])`, Math.hypot). The old form
             * cast each component to float32 BEFORE v3_norm — three
             * roundings the reference never performs: on the camtest
             * spiral corpus the tangent v3 store matched the JS's fround
             * value on only 35.1% of samples; the double form restores it
             * to 66.6% (the floor = the loader's float32 param stores for
             * radiusStart/radiusEnd/yStart/yEnd/turns/speedDegS — the
             * documented 'float32 storage vs float64 ground truth' class).
             * Same law as the spiral pos directly above (the W132
             * double-then-cast rule) and the circle/figure-8 tangent
             * branches (the sqrt-vs-Math.hypot last-ulp form is the
             * file's documented W132 tangent idiom). */
            double ttx = dr * cos(th) - r * sin(th) * dth;
            double tty = dy;
            double ttz = dr * sin(th) + r * cos(th) * dth;
            double ttL = sqrt(ttx * ttx + tty * tty + ttz * ttz);
            /* W198: the tangent quotients stay in double (the JS never
             * materializes a float32 tangent, camtrack.html:8105-8108) and
             * the negation rides the double too (exact — the JS's
             * `[-t[0], -t[1], -t[2]]`); the sum rides the f64 add3 with the
             * px/py/pz locals (the line 'path' note), one cast at the
             * store. The normal branch keeps a float32 tangent store only
             * as the helper's input law (cam_normal_from_tangent's f32
             * argument — the surviving operand class, disclosed in the W198
             * PR). */
            double tnx = 0.0, tny = 0.0, tnz = -1.0;   /* normSafe default */
            if (ttL > 1e-9) { tnx = ttx / ttL; tny = tty / ttL; tnz = ttz / ttL; }
            if (returning) { tnx = -tnx; tny = -tny; tnz = -tnz; }
            if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY) {
                ev.lookAt.x = (float)(px + tnx);
                ev.lookAt.y = (float)(py + tny);
                ev.lookAt.z = (float)(pz + tnz);
            } else {
                v3 tan = { (float)tnx, (float)tny, (float)tnz };
                v3 nrm = cam_normal_from_tangent(tan, tr->normalDirection);
                ev.lookAt.x = (float)(px + (double)nrm.x);
                ev.lookAt.y = (float)(py + (double)nrm.y);
                ev.lookAt.z = (float)(pz + (double)nrm.z);
            }
            ev.hasLookAt = 1;
        } else {
            ev.yaw = tr->yawDeg;
            ev.pitch = tr->pitchDeg;
        }
    } else if (tr->type == TRK_ZIGZAG) {
        double scratch[3 * 128];
        PolyLUT lut;
        cam_zigzag_lut(tr, scratch, &lut);
        double T = lut.total / (tr->speedMS > 1e-6 ? tr->speedMS : 1e-6);
        double s = cam_phase01(time, T, tr->loopMode);
        double d = s * lut.total;
        ev.pos = poly_pos_at(&lut, d);
        if (tr->lookMode == LOOK_CENTER) {
            ev.lookAt = tr->center;
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_POINT) {
            ev.lookAt = tr->lookAt;
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY || tr->lookMode == LOOK_NORMAL) {
            double u = T > 0 ? time / T : 0;
            int returning = tr->loopMode == LOOP_PINGPONG &&
                            fmod(fmod(u, 2.0) + 2.0, 2.0) >= 1.0;
            v3 tan = poly_tangent_at(&lut, d);
            v3 tanT = returning ? v3_scale(tan, -1.0f) : tan;
            /* W198: the add3 form (camtrack.html:8124/:8125) on the helpers'
             * float32 stores — the curve 'path' note (the operand class
             * survives; the sum's own rounding is law-exact). */
            if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY) {
                ev.lookAt.x = (float)((double)ev.pos.x + (double)tanT.x);
                ev.lookAt.y = (float)((double)ev.pos.y + (double)tanT.y);
                ev.lookAt.z = (float)((double)ev.pos.z + (double)tanT.z);
            } else {
                v3 nrm = cam_normal_from_tangent(tanT, tr->normalDirection);
                ev.lookAt.x = (float)((double)ev.pos.x + (double)nrm.x);
                ev.lookAt.y = (float)((double)ev.pos.y + (double)nrm.y);
                ev.lookAt.z = (float)((double)ev.pos.z + (double)nrm.z);
            }
            ev.hasLookAt = 1;
        } else {
            ev.yaw = tr->yawDeg;
            ev.pitch = tr->pitchDeg;
        }
        poly_lut_free(&lut);
    } else if (tr->type == TRK_FIGURE8) {
        double dir = tr->direction ? -1.0 : 1.0;
        /* bound the sweep to exactly one full 360 deg period so loopMode is
         * meaningful: loop wraps seamlessly, pingPong travels the 8 forward
         * then backward, once stops after a single period */
        double aMin = dir > 0 ? (double)tr->startAngleDeg : (double)tr->startAngleDeg - 360.0;
        double aMax = dir > 0 ? (double)tr->startAngleDeg + 360.0 : (double)tr->startAngleDeg;
        double th = cam_angle_at(time, tr->startAngleDeg, fabs((double)tr->speedDegS), dir,
                                 1, aMin, aMax, tr->loopMode);
        double rad = th * CAM_DEG;
        /* W132: the same double-then-cast rule as the circle/spiral (the
         * JS's Math.sin is double; the old (float)sin pre-rounding added
         * a second rounding the reference never performs). */
        double px = (double)tr->center.x + (double)tr->semiX * sin(rad);
        double py = (double)tr->center.y;
        double pz = (double)tr->center.z + (double)tr->semiZ * sin(2.0 * rad);
        ev.pos.x = (float)px;
        ev.pos.y = (float)py;
        ev.pos.z = (float)pz;
        if (tr->lookMode == LOOK_CENTER) {
            ev.lookAt = tr->center;
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_POINT) {
            ev.lookAt = tr->lookAt;
            ev.hasLookAt = 1;
        } else if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY || tr->lookMode == LOOK_NORMAL) {
            double T = 360.0 / (tr->speedDegS > 1e-6 ? tr->speedDegS : 1e-6);
            double u = T > 0 ? time / T : 0;
            int returning = tr->loopMode == LOOP_PINGPONG &&
                            fmod(fmod(u, 2.0) + 2.0, 2.0) >= 1.0;
            /* analytic tangent of pos(theta): d/dtheta [semiX*sin, 0,
             * semiZ*sin(2th)]; travel dir = dir * dpos/dtheta */
            double tx = (double)tr->semiX * cos(rad);
            double tz = 2.0 * (double)tr->semiZ * cos(2.0 * rad);
            double Ll = sqrt(tx * tx + tz * tz);
            /* W198-F2 corrected: the falsy || 1 law — the circle :548
             * note (the JS twin: `Math.hypot(tx, tz) || 1`,
             * camtrack.html:8119). Dead-on-data: semiX/semiZ clamp >= 0.02
             * (sh1_camdat.c:537-540; the JS Math.max(...,0.02),
             * camtrack.html:8685-8686). */
            if (Ll == 0.0 || isnan(Ll)) Ll = 1.0;
            /* W198: the tangent quotients stay in double and the negation
             * rides the double (exact — the JS's `[-tan[0], …]`,
             * camtrack.html:8120-8122); the sum rides the f64 add3 with the
             * px/py/pz locals (the line 'path' note), one cast at the
             * store. The normal branch keeps a float32 tangent store only
             * as the helper's input law (the surviving operand class). */
            double tnx = dir * tx / Ll, tny = 0.0, tnz = dir * tz / Ll;
            if (returning) { tnx = -tnx; tnz = -tnz; }
            if (tr->lookMode == LOOK_PATH || tr->lookMode == LOOK_LAZY) {
                ev.lookAt.x = (float)(px + tnx);
                ev.lookAt.y = (float)(py + tny);
                ev.lookAt.z = (float)(pz + tnz);
            } else {
                v3 tan = { (float)tnx, 0.0f, (float)tnz };
                v3 nrm = cam_normal_from_tangent(tan, tr->normalDirection);
                ev.lookAt.x = (float)(px + (double)nrm.x);
                ev.lookAt.y = (float)(py + (double)nrm.y);
                ev.lookAt.z = (float)(pz + (double)nrm.z);
            }
            ev.hasLookAt = 1;
        } else {
            ev.yaw = tr->yawDeg;
            ev.pitch = tr->pitchDeg;
        }
    } else { /* fixed */
        ev.pos = tr->position;
        int yb = tr->yawBounds && tr->yawMaxDeg > tr->yawMinDeg;
        int pb = tr->pitchBounds && tr->pitchMaxDeg > tr->pitchMinDeg;
        double ydir = tr->yawSpeedDegS < 0 ? -1 : 1;              /* Math.sign(x||1) */
        double pdir = tr->pitchSpeedDegS < 0 ? -1 : 1;
        ev.yaw = cam_angle_at(time, tr->yawDeg, fabs(tr->yawSpeedDegS), ydir, yb,
                              yb ? tr->yawMinDeg : 0, yb ? tr->yawMaxDeg : 0, tr->loopMode);
        ev.pitch = cam_angle_at(time, tr->pitchDeg, fabs(tr->pitchSpeedDegS), pdir, pb,
                                pb ? tr->pitchMinDeg : 0, pb ? tr->pitchMaxDeg : 0, tr->loopMode);
    }
    return ev;
}

/* cycleDuration(tr) — one playback cycle */
static double camtrack_cycle_duration(const CamTrack *tr) {
    if (tr->type == TRK_LINE) {
        double dx = (double)tr->end.x - (double)tr->start.x;
        double dy = (double)tr->end.y - (double)tr->start.y;
        double dz = (double)tr->end.z - (double)tr->start.z;
        double L = sqrt(dx * dx + dy * dy + dz * dz);   /* dist3 in double */
        double T = L / (tr->speedMS > 1e-6 ? tr->speedMS : 1e-6);
        return tr->loopMode == LOOP_PINGPONG ? T * 2 : T;
    }
    if (tr->type == TRK_CIRCLE) {
        double w = fabs(tr->speedDegS);
        /* dead guard, twin divergence (V45 B-5): the editor twin uses
         * `Math.abs(tr.speedDegS) || 1e-6` (camtrack.html:8213); BOTH
         * fallbacks are unreachable — the parse clamps circle speedDegS
         * >= 0.001 (the v41 B-1 clamp in camdat_load_track) and
         * sanitizeTrack floors it at 0.001 (camtrack.html:8578). 1e-9
         * vs 1e-6 only changes the absurd zero-speed cycleDuration
         * display value. */
        if (w < 1e-9) w = 1e-9;
        int bounded = tr->arcBounds && tr->arcMaxDeg > tr->arcMinDeg;
        if (bounded) {
            double span = tr->arcMaxDeg - tr->arcMinDeg;
            return tr->loopMode == LOOP_PINGPONG ? 2 * span / w : span / w;
        }
        return tr->loopMode == LOOP_ONCE ? INFINITY : 360.0 / w;
    }
    if (tr->type == TRK_CURVE) {
        CurveLUT lut;
        curve_lut_build(tr, &lut);
        double L = lut.total;
        curve_lut_free(&lut);
        double T = L / (tr->speedMS > 1e-6 ? tr->speedMS : 1e-6);
        return tr->loopMode == LOOP_PINGPONG ? T * 2 : T;
    }
    if (tr->type == TRK_POLYLINE) {
        PolyLUT lut;
        poly_lut_build(tr->points, tr->nPoints, &lut);
        double T = lut.total / (tr->speedMS > 1e-6 ? tr->speedMS : 1e-6);
        poly_lut_free(&lut);
        return tr->loopMode == LOOP_PINGPONG ? T * 2 : T;
    }
    if (tr->type == TRK_ZIGZAG) {
        double scratch[3 * 128];
        PolyLUT lut;
        cam_zigzag_lut(tr, scratch, &lut);
        double T = lut.total / (tr->speedMS > 1e-6 ? tr->speedMS : 1e-6);
        poly_lut_free(&lut);
        return tr->loopMode == LOOP_PINGPONG ? T * 2 : T;
    }
    if (tr->type == TRK_SPIRAL) {
        double T = fabs((double)tr->turns) * 360.0 /
                   (tr->speedDegS > 1e-6 ? tr->speedDegS : 1e-6);
        return tr->loopMode == LOOP_PINGPONG ? T * 2 : T;
    }
    if (tr->type == TRK_FIGURE8) {
        double T = 360.0 / (tr->speedDegS > 1e-6 ? tr->speedDegS : 1e-6);
        return tr->loopMode == LOOP_PINGPONG ? T * 2 : T;
    }
    /* fixed */
    double T = 0;
    for (int ai = 0; ai < 2; ai++) {
        double sp = ai == 0 ? fabs(tr->yawSpeedDegS) : fabs(tr->pitchSpeedDegS);
        if (sp <= 0) continue;
        int bnd = ai == 0 ? (tr->yawBounds && tr->yawMaxDeg > tr->yawMinDeg)
                          : (tr->pitchBounds && tr->pitchMaxDeg > tr->pitchMinDeg);
        double span = bnd ? (ai == 0 ? tr->yawMaxDeg - tr->yawMinDeg
                                     : tr->pitchMaxDeg - tr->pitchMinDeg) : 360;
        double per = tr->loopMode == LOOP_PINGPONG ? 2 * span / sp : span / sp;
        if (per > T) T = per;
    }
    return T;
}

/* ==================================================================== */
/* FLEET-6 (W108) — the look-at orientation on the ENGINE's own         */
/* ratan2/LUT chain. The last remaining camera precision deviation      */
/* (WORKLOG:11068: "the camera view-rotation float-quat -> the ratan2/  */
/* LUT chain (the vcam already runs it; the camtrack look-at quat path  */
/* is the remaining float approximation)").                              */
/*                                                                       */
/* THE ENGINE LAW (silent-hill-decomp, read verbatim):                    */
/*   Vw_SetLookAtMatrix (src/bodyprog/view/vw_main.c:39-63, 0x80048AF4)  */
/*   — the engine's OWN lookAt(pos, lookAt) builder:                     */
/*     deltaX = Q12_TO_Q8(lookAt->vx - pos->vx);   (and y/z — the Q8     */
/*     grid, meters*256)                                                 */
/*     rot.vy = ratan2(deltaX, deltaZ);                                  */
/*     rot.vx = ratan2(-deltaY, Math_Vector2MagCalc(deltaX, deltaZ));    */
/*            == ratan2(-y, SquareRoot0(SQUARE(x) + SQUARE(z)))           */
/*               (math.h:174-175)                                         */
/*     rot.vz = 0;                                                       */
/*     Math_RotMatrixZxyNeg(&rot, &viewMat)  — the camera WORLD matrix.  */
/*   vwVectorToAngle (vw_calc.c:861-876, 0x8004A714) — the same law in    */
/*   vector form: ang->vx = ratan2(-vec->vy, SquareRoot0(x^2+z^2)),     */
/*   ang->vy = ratan2(vec->vx, vec->vz), ang->vz = 0; every engine look-  */
/*   offset feeds it Q8 ints (vcMakeOfsCamTgtAng, vc_main.c:2764-2775 —  */
/*   V51 C-F3: the decomp's actual name; the Q8 feed is real)           */
/*   2765-2775: offset = Q12_TO_Q8(watch_tgt - cam_pos)). The PoC's      */
/*   verbatim ports are sh1_vcam.c:421-441 (vw_angle_to_vector /         */
/*   vw_vector_to_angle) + vc_ratan2 (:169-174) — the latter two live AFTER  */
/*   this file in the unity TU (fog_poc.c include order: sh1_camera.c is  */
/*   #43, sh1_render.c #113, sh1_vcam.c #134 — the vc_ statics are NOT    */
/*   visible here), so the three-line law + the ratan2/sqrt/LUT          */
/*   primitives are re-implemented locally, prefixed clk_ to avoid the   */
/*   redefinition a unity build would otherwise hit.                     */
/*                                                                       */
/* THE ANGLE GRID: ratan2 truncates atan2 onto the 4096/turn circle     */
/* (1 q3_12 = 0.088 deg; the PoC policy — vc_ratan2, sh1_vcam.c:169-174, */
/* and r2_ratan2, sh1_playback_selfview.c:1049-1057: the signed [-2048,  */
/* 2047] wrap). The GTE RotMatrix consumes exactly these s16 angles, so */
/* the rendered camera differs from the old three.js float form          */
/* (removed V51 C-F1) by at most ~one grid step                          */
/* (0.088 deg incl. the s16 sine-LUT noise) — the AUTHENTIC quantization */
/* the real game's cameras live on.                                      */
/*                                                                       */
/* THE FRAME MAP: the camtrack works in glTF space; the engine frame is  */
/* glTF (x,y,z) -> engine (x,-y,-z) — the ripper's axis map, the SAME     */
/* flip every vcam/camdat/r2view site uses (sh1_vcam.c:2568 `VC_Q12F(-   */
/* harryGlb->y)`, :2592 "glTF map S = diag(1,-1,-1) (the ripper's (x,-y,*/
/* -z))"). The rotation comes back as the glTF camera MODEL quaternion   */
/* exactly like vcam_pose_from_matrix (sh1_vcam.c:2586-2642): the engine */
/* camera world matrix columns are X (right), Y (DOWN), Z (forward), and  */
/* the glTF camera axes are right = S*X, up = -(S*Y), back = -(S*Z) —     */
/* Shepperd (quat_from_basis, sh1_math.c — line cites here are drift-
 * fragile across concurrent PRs that edit sh1_math.c above the function
 * (e.g. #902's v3_dist block shifts it +6); the anchor is the function)
 * + quat_norm.                                                           */
/*                                                                       */
/* The JS twin (the authoring ground truth) is tools/camtrack.html's     */
/* engineLookAtQuat() — the SAME integer law (the JS builds the          */
/* bit-identical g_SineTable: round(4096*sin), verified against the      */
/* extracted src/sh_sine_table.h for all 5120 entries): the m9 stage     */
/* is identical by construction; the quat differs only by this side's    */
/* float32 quat_from_basis/quat_norm store class vs the JS's float64     */
/* form — LAW-ONLY parity 1.165e-7 over 10,426 samples (W108,            */
/* WORKLOG:11187; W198 re-measured 7.313e-8 — the law-only pass feeds    */
/* the C's own pos/lookAt stores to BOTH laws, so it cannot see the      */
/* eval-side feeds). The eval-side differences that pass hides: the      */
/* W139 float32 param/pos stores vs the JS's float64 JSON (declared      */
/* throughout) and — until W198 — the lookAt SUM itself, which ran the   */
/* float32 v3_add of the two float32 stores while the JS sums in         */
/* float64 (add3, camtrack.html:7494) and rounds once at the Q12 gate's  */
/* Math.fround (:9377); W198 made the 14 lookAt sites ride the twin's    */
/* f64 add3 (one cast at the store — see the evalTrack line-branch       */
/* note), eliminating that double-rounding class.                        */
/* ==================================================================== */

/* Q12_ANGLE_NORM_S (fixed_point.h:489) — the signed 12-bit wrap; the
 * unsigned-shift idiom keeps the exact bit pattern on every host (the
 * R2_ANGNORM rule, sh1_playback_selfview.c:983). */
static inline int32_t clk_ang_norm_s(int32_t a) {
    return (int32_t)((uint32_t)a << 20) >> 20;
}
/* ratan2 — the libgte primitive the decomp links in but ships no source
 * for (libgte.h:446 `extern long ratan2(long, long)`; SquareRoot0 is
 * libgte.h:429): the 12-bit angle of the direction (x, y) on the
 * 4096 circle. The PoC policy (vc_ratan2, sh1_vcam.c:169-174; r2_ratan2,
 * sh1_playback_selfview.c:1049-1057): atan2f computed on the integer
 * inputs, truncated toward zero onto the grid, returned SIGNED. */
static int32_t clk_ratan2(int64_t y, int64_t x) {
    if (x == 0 && y == 0) return 0;
    double a = atan2((double)y, (double)x);
    int32_t r = (int32_t)(a / (M_PI * 2.0) * 4096.0);   /* trunc toward 0 */
    return clk_ang_norm_s(r);
}
/* SquareRoot0 — the GTE unsigned floor sqrt (libgte; the PoC's vc_sqrt0,
 * sh1_vcam.c:163-169). Exact integer isqrt with the double-then-correct
 * loop, so the int64 sum is exact across the whole domain (the engine's
 * own u32 feed wraps past 2^31 on hostile |lookAt| > ~128 m per axis —
 * the W80-a1 documented residual class; in the engine's working range
 * both forms are value-identical). */
static uint64_t clk_sqrt0(uint64_t a) {
    if (!a) return 0;
    uint64_t r = (uint64_t)sqrt((double)a);
    while (r > 0 && r * r > a) r--;
    while ((r + 1) * (r + 1) <= a) r++;
    return r;
}
/* TO_FIXED(x, 12) = (s32)(x * 4096.0f) — truncation toward zero
 * (fixed_point.h:30-31; the vcam's VC_Q12F, sh1_vcam.c:40). x*4096 is
 * exact in float32 (a power of two), so the double product below is
 * bit-identical to the engine's float multiply; the saturated bounds
 * keep a hostile |v| (the W87-E2 hostile-camdat class) defined where the
 * raw cast is UB past INT_MAX (NaN reads 0 — the same determinism). */
static int32_t clk_q12(float v) {
    double p = (double)v * 4096.0;
    if (!(p >= -2147483648.0 && p <= 2147483647.0))
        return p > 0.0 ? 2147483647 : (p < 0.0 ? (int32_t)-2147483648 : 0);
    return (int32_t)p;
}
/* Math_RotMatrixZxyNeg (libkmath.s:360-382) — V51 C-F4: the port is     *
 * register-exact vs ZxyNeg, the function Vw_SetLookAtMatrix actually    *
 * calls (vw_main.c:39-63); ZxyNegGte is a different routine at :490-511.*
 * The port follows the PoC's verified sh1x_rot_matrix_zxy_neg,          *
 * sh1_render.c:2626-2660, which builds Ry(vy)*Rx(vx)*Rz(vz) row-major   *
 * from the verbatim g_SineTable lookups; re-implemented here because    *
 * sh1_render.c is included AFTER this file in the unity TU). The        *
 * kSineTable is the one extracted from the decomp's libkmath.s          *
 * (src/sh_sine_table.h, included first via sh1_platform.c:182). */
static void clk_rot_matrix_zxy_neg(const int rotQ12[3], int m9[9]) {
    const int nA = -rotQ12[0], nB = -rotQ12[1], nC = -rotQ12[2];
    /* ---- Math_RotMatrix0 ---- */
    const int aMask = nA & 0xFFF;
    const int S0 = kSineTable[aMask];
    const int idx1 = (nC + nB) & 0xFFF;
    const int S1 = kSineTable[idx1];
    const int C1 = kSineTable[idx1 + 0x400];
    const int idx2 = (nC - nB) & 0xFFF;
    const int S2 = kSineTable[idx2];
    const int C2 = kSineTable[idx2 + 0x400];
    const int P1 = (int)(((int64_t)S1 * (S0 + 4096)) >> 12);
    const int P2 = (int)(((int64_t)C1 * (S0 + 4096)) >> 12);
    const int P3 = (int)(((int64_t)-C2 * (S0 - 4096)) >> 12);
    const int P4 = (int)(((int64_t)S2 * (S0 - 4096)) >> 12);
    const int r0_t0 = S0;
    const int r0_t1 = (P1 + P4) / 2;   /* C trunc division = engine idiom */
    const int r0_t2 = (P3 + P2) / 2;
    const int r0_t3 = (P3 - P2) / 2;
    const int r0_t4 = (P1 - P4) / 2;
    /* ---- Math_RotMatrix1 ---- */
    const int cA = kSineTable[aMask + 0x400];        /* cos(vx)   */
    const int cC = kSineTable[(nC & 0xFFF) + 0x400]; /* cos(vz)   */
    const int sC = kSineTable[nC & 0xFFF];           /* sin(-vz)  */
    const int cB = kSineTable[(nB & 0xFFF) + 0x400]; /* cos(vy)   */
    const int sB = kSineTable[nB & 0xFFF];           /* sin(-vy)  */
    const int r1_t0 = (int)(((int64_t)cB * cA) >> 12);
    const int r1_t1 = (int)(((int64_t)(-sB) * cA) >> 12);
    const int r1_t2 = (int)(((int64_t)(-sC) * cA) >> 12);
    const int r1_t3 = (int)(((int64_t)cC * cA) >> 12);
    /* ---- store map (row-major M, v' = M*v) ---- */
    m9[0] = r0_t2; m9[1] = r0_t4; m9[2] = r1_t1;
    m9[3] = r1_t2; m9[4] = r1_t3; m9[5] = r0_t0;
    m9[6] = r0_t1; m9[7] = r0_t3; m9[8] = r1_t0;
}

/* clk_engine_lookat_quat — the ENGINE chain for one (pos, lookAt) pair.
 * The steps, exactly as the engine runs them:
 *   1. pos/lookAt to the ENGINE frame on the Q12 grid (TO_FIXED trunc):
 *        engine = (x, -y, -z) of the glTF metres (the vcam boot's own
 *        conversion, sh1_vcam.c:2568).
 *   2. delta = Q12_TO_Q8(target - eye)  (>>4, the Vw_SetLookAtMatrix
 *      feed) — the s32 wrap idiom keeps the engine's bit pattern defined.
 *   3. vwVectorToAngle: vx = ratan2(-dy, sqrt0(dx^2+dz^2)),
 *      vy = ratan2(dx, dz), vz = 0.
 *   4. Math_RotMatrixZxyNeg -> the camera world matrix (Q12 entries,
 *      s16 stores like the engine's MATRIX) — the function
 *      Vw_SetLookAtMatrix actually calls (vw_main.c:58; ZxyNegGte is a
 *      different routine, vw_main.c:85 — see the V51 C-F4 note above).
 *   5. the glTF camera model quat: columns right|up|back =
 *      (S*X | -(S*Y) | -(S*Z))/4096 -> Shepperd -> quat_norm (the
 *      vcam_pose_from_matrix route, sh1_vcam.c:2586-2642).            */
static Quat clk_engine_lookat_quat(v3 pos, v3 lookAt) {
    int32_t pQ12[3] = { clk_q12(pos.x),    clk_q12(-pos.y),    clk_q12(-pos.z) };
    int32_t tQ12[3] = { clk_q12(lookAt.x), clk_q12(-lookAt.y), clk_q12(-lookAt.z) };
    int32_t dQ8[3];
    for (int i = 0; i < 3; i++) {
        /* Q12_TO_Q8(delta) = the s32 difference >> 4 (Vw_SetLookAtMatrix:
         * deltaX = Q12_TO_Q8(lookAt - pos)); the uint32 mask reproduces
         * the engine's s32 wrap bit pattern without the UB. */
        int32_t d12 = (int32_t)(uint32_t)(
            (uint64_t)((int64_t)tQ12[i] - (int64_t)pQ12[i]) & 0xFFFFFFFFu);
        dQ8[i] = d12 >> 4;
    }
    /* vwVectorToAngle (vw_calc.c:861-876): vx = ratan2(-vy, sqrt(vx^2+vz^2)),
     * vy = ratan2(vx, vz), vz = 0 (the Square0 squares + SquareRoot0 mag,
     * computed in int64 — exact across the engine range and beyond). */
    uint64_t mag = clk_sqrt0((uint64_t)((int64_t)dQ8[0] * (int64_t)dQ8[0] +
                                        (int64_t)dQ8[2] * (int64_t)dQ8[2]));
    int rotQ12[3] = { (int)clk_ratan2(-(int64_t)dQ8[1], (int64_t)mag),
                      (int)clk_ratan2((int64_t)dQ8[0], (int64_t)dQ8[2]),
                      0 };
    int m9[9];
    clk_rot_matrix_zxy_neg(rotQ12, m9);
    for (int i = 0; i < 9; i++) m9[i] = (int16_t)m9[i];   /* the MATRIX s16 stores */
    /* the camera world matrix columns X|Y|Z (row-major m9) -> the glTF
     * camera axes right|up|back (vcam_pose_from_matrix:2600-2608). */
    v3 ax, ay, az;
    ax.x =  (float) ( m9[0] / 4096.0);  ax.y = (float)(-m9[3] / 4096.0);  ax.z = (float)(-m9[6] / 4096.0);
    ay.x = (float) (-m9[1] / 4096.0);   ay.y = (float) ( m9[4] / 4096.0); ay.z = (float) ( m9[7] / 4096.0);
    az.x = (float) (-m9[2] / 4096.0);   az.y = (float) ( m9[5] / 4096.0); az.z = (float) ( m9[8] / 4096.0);
    /* the Q12 sine-LUT basis is only approximately orthonormal (the s16
     * table rounding, the engine's own camera-matrix error) — the
     * Shepperd extract + quat_norm carries exactly that rotation. */
    return quat_from_basis(ax, ay, az); /* V51 C-F2: quat_from_basis already norms */
}

/* evTargetQuat(ev) — exact orientation the track defines */
static Quat cam_ev_target_quat(const TrackEv *ev, v3 pos) {
    if (ev->hasLookAt) {
        /* FLEET-6: the engine's own ratan2/LUT chain (see the block
         * comment above) — the angles land on the engine's 4096/turn
         * grid, the AUTHENTIC quantization. The non-lookAt euler branch
         * below stays the float quat_from_euler_yxz twin of the editor's
         * THREE.Euler('YXZ') (an authored euler, not an engine look-at:
         * the engine has no camtrack euler to quantize). */
        return clk_engine_lookat_quat(pos, ev->lookAt);
    }
    return quat_from_euler_yxz((float)(ev->pitch * CAM_DEG),
                               (float)(ev->yaw * CAM_DEG), 0.0f);
}

/* ---- the turn filter (tools/camtrack.html "turn" state) ---------------- */
typedef struct {
    int enabled;
    double rateDegS;         /* camdat: 160 */
    Quat q;                  /* turn.quat (current smoothed orientation) */
    int hasQ;                /* turn.quat != null */
    v3 prevPos;
    int hasPrev;
    const CamTrack *trackId; /* turn.trackId */
    /* v21 — lookMode 'lazy' inner state (camtrack v9/v10 turnLazyQuat):
     * the merged path-following + hold-direction mode keeps a SECOND
     * orientation that approaches the exact path-tangent target at
     * <= tr->lazyRateDegS and holds when aligned; the outer SMOOTH turn
     * filter then applies on top of it, exactly like the editor.        */
    Quat lazyQ;              /* turn.lazyQuat (the inner lazy quat)      */
    int lazyInit;            /* turn.lazyInit                            */
    double lazyAngPrev;      /* FOGPOC_LAZYDBG: previous angle-to-target */
} TurnFilter;

static void turn_init(TurnFilter *tf) {
    memset(tf, 0, sizeof(*tf));
    tf->enabled = 1;
    tf->rateDegS = 160.0;
    tf->q = quat_id();
}

/* turnStepLimited: rotate q toward target at <= rateDegS (deg/s) */
static Quat turn_step_limited(Quat q, Quat target, double dt, double rateDegS) {
    double ang = quat_angle_to(q, target);
    double maxStep = (rateDegS > 0 ? rateDegS : 0) * CAM_DEG * (dt > 0 ? dt : 0);
    if (ang > maxStep && ang > 1e-7)
        /* W229: the factor in double — the editor law passes
         * Math.min(maxStep / ang, 1) to slerp as a float64 number
         * (camtrack.html:9500); the old (float) cast truncated it at
         * the quat_slerp boundary (~6e-8 relative on t). */
        return quat_slerp(q, target, maxStep / ang < 1.0 ? maxStep / ang : 1.0);
    return target;
}

/* updateTrackCam(tr, dt) -> camera state for the frame.
 * The rendered camera: pipCam/quaternion.copy(turn.quat) — i.e. the SMOOTHED
 * orientation while playing; exact on jump / track switch / paused (dt=0).
 * Position is ALWAYS the exact track position.                          */
typedef struct {
    v3 pos;
    Quat q;
    float fovDeg;
    v3 forward;              /* -Z axis of q (unit look direction) */
    TrackEv ev;              /* raw track eval (for debugging/dumps) */
} CamPose;

static CamPose cam_update_track(TurnFilter *tf, const CamTrack *tr, double t,
                                double dt, float modelDiag) {
    CamPose cp;
    TrackEv ev = camtrack_eval(tr, t);
    cp.ev = ev;
    cp.pos = ev.pos;
    cp.fovDeg = ev.fovDeg;
    Quat target = cam_ev_target_quat(&ev, ev.pos);

    /* jumped = trackId !== tr.id || !prevPos || dist(prev, pos) > max(diag*0.5, 0.5) */
    double jumpThresh = modelDiag * 0.5;
    if (jumpThresh < 0.5) jumpThresh = 0.5;
    /* W139: the jump distance in double — dist3 is Math.hypot float64
     * (camtrack.html:7491) and the threshold is the uncast double
     * Math.max(diag*0.5, 0.5) of the turn-filter step (camtrack.html:
     * 9474-9475). The old v3_dist + (float)jumpThresh pair ran the
     * float32 sub/dot/sqrtf chain AND cast the threshold — two roundings
     * the JS never performs: a wrap displacement within ~1 ulp32 of the
     * threshold flipped `jumped` (C slews where JS snaps), the same
     * float32-vs-float64 class the angleTo/slerp pair of this very
     * function already runs in double (quat_dot64). The sqrt form is
     * the file's W132 hypot idiom (1 ulp); the float32 prevPos/ev.pos
     * stores stand (the accepted storage law). */
    double jdx = (double)tf->prevPos.x - (double)ev.pos.x;
    double jdy = (double)tf->prevPos.y - (double)ev.pos.y;
    double jdz = (double)tf->prevPos.z - (double)ev.pos.z;
    double jdist = sqrt(jdx * jdx + jdy * jdy + jdz * jdz);
    int jumped = (tf->trackId != tr) || !tf->hasPrev || jdist > jumpThresh;

    /* v21 — lookMode 'lazy' (the merged mode, camtrack v9/v10 verbatim):
     * the track's exact target IS the path tangent (camtrack_eval evaluates
     * 'lazy' exactly like 'path'); the PLAYBACK orientation approaches it
     * along the shortest arc at <= tr->lazyRateDegS (minimal camera angle
     * changes relative to the camera's forward vector) and HOLDS the heading
     * once aligned (the fixed-mode character). Turnarounds read as gentle
     * head turns and the heading turns BACK smoothly after a pingPong
     * reversal. The inner lazy quat integrates only while playing (dt > 0);
     * paused/scrubbed it freezes in place; seeks / track switches / big
     * position jumps resync it to the exact target. The outer SMOOTH turn
     * filter still applies on top, so the SMOOTH toggle and its rate keep
     * working exactly as before.                                              */
    if (tr->lookMode == LOOK_LAZY) {
        if (jumped || !tf->lazyInit) {
            tf->lazyQ = target;
            tf->lazyInit = 1;
        } else if (dt > 0) {
            tf->lazyQ = turn_step_limited(tf->lazyQ, target, dt,
                                           (double)tr->lazyRateDegS);
        } /* else: hold (frozen) */
        if (getenv("FOGPOC_LAZYDBG")) {
            double angNow = quat_angle_to(tf->lazyQ, target) / CAM_DEG;
            double angPrev = tf->lazyAngPrev >= 0.0 ? tf->lazyAngPrev : angNow;
            fprintf(stderr, "LAZY t=%.6f dt=%.6f angToTarget=%.3f deg "
                    "step=%.4f deg/tick (%.1f deg/s, limit %.1f)%s\n",
                    t, dt, angNow, angPrev - angNow,
                    (angPrev - angNow) / (dt > 1e-9 ? dt : 1e-9),
                    (double)tr->lazyRateDegS,
                    (jumped || !tf->hasQ) ? " [resync]" : "");
            tf->lazyAngPrev = angNow;
        }
        target = tf->lazyQ;   /* the outer filter chases the LAZY orientation */
    } else {
        tf->lazyInit = 0;
    }

    if (jumped) {
        tf->q = target;
    } else if (dt > 0 && tf->enabled) {
        tf->q = turn_step_limited(tf->q, target, dt, tf->rateDegS);
    } else {
        tf->q = target;                    /* paused / scrubbed: exact */
    }
    tf->hasQ = 1;
    tf->trackId = tr;
    tf->prevPos = ev.pos;
    tf->hasPrev = 1;

    cp.q = tf->q;
    v3 X, Y, Z;
    quat_axes(tf->q, &X, &Y, &Z);
    cp.forward = v3_scale(Z, -1.0f);       /* camera looks along -Z */
    return cp;
}

