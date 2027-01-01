/* ==================================================================== */
/* MATH — v3 / mat4 (three.js conventions) + quaternion (camdat camera)   */
/* ==================================================================== */
typedef struct { float x, y, z; } v3;
static v3 v3_sub(v3 a, v3 b) { v3 r = {a.x - b.x, a.y - b.y, a.z - b.z}; return r; }
static v3 v3_add(v3 a, v3 b) { v3 r = {a.x + b.x, a.y + b.y, a.z + b.z}; return r; }
static v3 v3_scale(v3 a, float s) { v3 r = {a.x * s, a.y * s, a.z * s}; return r; }
static float v3_dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
/* W139: cam_normal_from_tangent now runs its cross chain in double (the
 * JS's cross3, camtrack.html:7523), so this float32 twin has no caller
 * in the unity build — kept for the v3 API's completeness (the same
 * __attribute__((unused)) pattern as sh1_drool.c's drool_init /
 * drool_sync_live block — W229: re-anchored from the old :664-665
 * line cite, drift-prone under edit). */
__attribute__((unused))
static v3 v3_cross(v3 a, v3 b) {
    v3 r = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return r;
}
static float v3_len(v3 a) { return sqrtf(v3_dot(a, a)); }
static v3 v3_norm(v3 a) {
    float l = v3_len(a);
    if (l > 1e-9f) return v3_scale(a, 1.0f / l);
    v3 d = {0.0f, 0.0f, -1.0f}; /* normSafe default (camtrack convention) */
    return d;
}
/* W184: the TurnFilter jump test now runs its distance in double (the
 * JS's dist3, camtrack.html:7519, Math.hypot — sh1_camera.c's W139 law),
 * so this float32 twin has no caller in the unity build — kept for the
 * v3 API's completeness (the same __attribute__((unused)) pattern as
 * v3_cross above). */
__attribute__((unused))
static float v3_dist(v3 a, v3 b) { return v3_len(v3_sub(a, b)); }

/* column-major 4x4 like glTF/three.js: m[c*4+r] */
typedef struct { float m[16]; } mat4;

static mat4 mat4_identity(void) {
    mat4 r; memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}
static mat4 mat4_mul(const mat4 *a, const mat4 *b) { /* a*b, column-major */
    mat4 r;
    for (int c = 0; c < 4; c++)
        for (int rr = 0; rr < 4; rr++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a->m[k * 4 + rr] * b->m[c * 4 + k];
            r.m[c * 4 + rr] = s;
        }
    return r;
}

/* ---- quaternion (three.js semantics) --------------------------------- */
typedef struct { float x, y, z, w; } Quat;
static Quat quat_id(void) { Quat q = {0, 0, 0, 1}; return q; }
/* W142: the dot in double — the JS law computes it in float64 on both
 * sides: three.js r170 Quaternion.js (the port target — the r170 blob
 * is embedded as the base64 `three` data:-URL importmap entry,
 * camtrack.html:15; not line-addressable inside the encoded blob)
 *   dot():    return this._x * v._x + this._y * v._y + this._z * v._z
 *             + this._w * v._w;                 (float64 numbers)
 *   slerp:    let cosHalfTheta = w * qb._w + x * qb._x + y * qb._y
 *             + z * qb._z;                      (float64 — W191: this
 *             W-FIRST accumulate is inlined at quat_slerp's own call
 *             site below; quat_dot64 models dot()/the norm laws only)
 * and camtrack.html's quat-norm law (:9458-9459, inlined in the basis->quat
 * tail of engineLookAtQuat — the file has no quatNorm function) Math.sqrt's
 * the float64 accumulate. The float32 accumulate rounds to exactly 1.0f for
 * pairs closer than ~4.9e-4 rad (2*acos(1 - 2^-25) — the round-to-nearest
 * midpoint), its rounding noise extending the zeroing to ~8.4e-4 (the W142
 * dead zone), zeroing quat_angle_to and early-returning quat_slerp where the
 * JS interpolates (the W139 float32-vs-float64 class). */
static double quat_dot64(Quat a, Quat b) {
    return (double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z + (double)a.w * b.w;
}
static Quat quat_neg(Quat q) {
    Quat r = {-q.x, -q.y, -q.z, -q.w};
    return r;
}
static Quat quat_norm(Quat q) {
    /* W142: the JS quat-norm law verbatim (camtrack.html:9458-9459 —
     * inlined in the basis->quat tail of engineLookAtQuat, not a
     * named function):
     *   const l = Math.sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
     *   if (l > 1e-12) { q[0] /= l; q[1] /= l; q[2] /= l; q[3] /= l; }
     * the length and the divide in double, the 1e-12 guard as-is (NOT
     * three.js normalize()'s l === 0 — the camtrack quat-norm law is
     * the operative reference); the float store is the C struct's own. */
    double l = sqrt(quat_dot64(q, q));
    if (l > 1e-12) {
        q.x = (float)(q.x / l);
        q.y = (float)(q.y / l);
        q.z = (float)(q.z / l);
        q.w = (float)(q.w / l);
    }
    return q;
}
/* Hamilton product a*b (three.js Quaternion.multiply order) */
static Quat quat_mul(Quat a, Quat b) {
    Quat r;
    r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    return r;
}
static double quat_angle_to(Quat a, Quat b) {
    /* three.js: 2 * acos(clamp(|dot|, -1, 1)) */
    double d = quat_dot64(a, b);
    if (d > 1.0) d = 1.0;
    if (d < -1.0) d = -1.0;
    return 2.0 * acos(fabs(d));
}
/* three.js Quaternion.slerp: this=qA rotates toward qB by t. W191: r170's
 * slerp does NOT call dot() — it INLINES the W-FIRST accumulation
 * (s = this._w, n = this._x, i = this._y, r = this._z; a = s*t._w +
 * n*t._x + i*t._y + r*t._z, left-assoc), a DIFFERENT float64 sum from
 * dot()'s xyzw order (quat_dot64 above models dot()/the camtrack norm
 * law, stays xyzw) — the verbatim form restored for fidelity.
 * W229: the remaining float32 boundaries restored — (1) the factor t
 * is a DOUBLE (the editor law computes Math.min(maxStep / ang, 1) in
 * float64 and passes it straight into slerp, camtrack.html:9500; the
 * old float parameter truncated it at the API boundary, ~6e-8 rel);
 * (2) the endpoint guards are r170's EXACT equalities (slerp(t,e){
 * if(0===e)return this;if(1===e)return this.copy(t);} — the old <=/>=
 * clamps diverge on out-of-range t, unreachable from the sole
 * caller but not the verbatim form); (3) the EPSILON lerp branch's
 * blend runs in float64, meeting the float32 store only at the
 * struct boundary (r170: const t=1-e; this._w=t*s+e*this._w,... ,
 * this.normalize() — all float64 JS numbers; the old form blended
 * into the float32 struct fields first). */
static Quat quat_slerp(Quat a, Quat b, double t) {
    if (t == 0.0) return a;
    if (t == 1.0) return b;
    double cosHalf = (double)a.w * b.w + (double)a.x * b.x
                   + (double)a.y * b.y + (double)a.z * b.z;
    Quat target = b;
    if (cosHalf < 0) {
        target = quat_neg(b);
        cosHalf = -cosHalf;
    }
    if (cosHalf >= 1.0) return a; /* identical */
    double sqrSinHalf = 1.0 - cosHalf * cosHalf;
    /* three.js r170: the lerp branch fires at o <= Number.EPSILON
     * (= DBL_EPSILON = 2.220446049250313e-16), not 1e-12 (V46 O1-a);
     * unreachable in the caller domain (ang > 1e-7). W215: the tail
     * is r170's this.normalize() twin — the dot()-order length in
     * double, 0 === l -> {0,0,0,1}, reciprocal multiply, NOT quat_norm. */
    if (sqrSinHalf <= 2.2204460492503131e-16) {
        /* W229: the blend in double — r170's const t=1-e;
         * this._w=t*s+e*this._w,... runs on float64 numbers and
         * this.normalize() reads them float64; the float32 store is
         * the struct boundary only (the old form blended into the
         * float32 struct fields first). */
        double s = 1.0 - t;
        double bx = s * a.x + t * target.x;
        double by = s * a.y + t * target.y;
        double bz = s * a.z + t * target.z;
        double bw = s * a.w + t * target.w;
        /* the W215 tail on the doubles: normalize() = the xyzw-order
         * length() in double, 0 === l -> {0,0,0,1}, the reciprocal
         * multiply (NOT quat_norm) */
        double l = sqrt(bx * bx + by * by + bz * bz + bw * bw);
        Quat r;
        if (l == 0.0) { r.x = r.y = r.z = 0.0f; r.w = 1.0f; return r; }
        double inv = 1.0 / l;
        r.x = (float)(bx * inv); r.y = (float)(by * inv);
        r.z = (float)(bz * inv); r.w = (float)(bw * inv);
        return r;
    }
    double sinHalf = sqrt(sqrSinHalf);
    double halfTheta = atan2(sinHalf, cosHalf);
    double ratioA = sin((1.0 - t) * halfTheta) / sinHalf;
    double ratioB = sin(t * halfTheta) / sinHalf;
    Quat r;
    r.x = (float)((double)a.x * ratioA + (double)target.x * ratioB);
    r.y = (float)((double)a.y * ratioA + (double)target.y * ratioB);
    r.z = (float)((double)a.z * ratioA + (double)target.z * ratioB);
    r.w = (float)((double)a.w * ratioA + (double)target.w * ratioB);
    return r;
}

/* V46 K1-F3: the Shepperd basis->quat conversion. */
static Quat quat_from_basis(v3 x, v3 y, v3 z);

/* rotation matrix with columns x|y|z -> quaternion (Shepperd) — factored
 * out (V46 K1-F3): the r2view noised-basis pose needs the conversion on
 * a directly-supplied basis. */
static Quat quat_from_basis(v3 x, v3 y, v3 z) {
    float m00 = x.x, m10 = x.y, m20 = x.z;   /* column 0 */
    float m01 = y.x, m11 = y.y, m21 = y.z;   /* column 1 */
    float m02 = z.x, m12 = z.y, m22 = z.z;   /* column 2 */
    float tr = m00 + m11 + m22;
    Quat q;
    if (tr > 0.0f) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (m21 - m12) / s;
        q.y = (m02 - m20) / s;
        q.z = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q.w = (m21 - m12) / s;
        q.x = 0.25f * s;
        q.y = (m01 + m10) / s;
        q.z = (m02 + m20) / s;
    } else if (m11 > m22) {
        float s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q.w = (m02 - m20) / s;
        q.x = (m01 + m10) / s;
        q.y = 0.25f * s;
        q.z = (m12 + m21) / s;
    } else {
        float s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q.w = (m10 - m01) / s;
        q.x = (m02 + m20) / s;
        q.y = (m12 + m21) / s;
        q.z = 0.25f * s;
    }
    return quat_norm(q);
}

/* three.js Euler order 'YXZ' (angles in radians): q = qY * qX * qZ */
static Quat quat_from_euler_yxz(float pitchRad, float yawRad, float rollRad) {
    Quat qy; /* around Y */
    qy.w = cosf(yawRad * 0.5f);  qy.x = 0.0f;
    qy.y = sinf(yawRad * 0.5f);  qy.z = 0.0f;
    Quat qx; /* around X */
    qx.w = cosf(pitchRad * 0.5f); qx.x = sinf(pitchRad * 0.5f);
    qx.y = 0.0f;                  qx.z = 0.0f;
    Quat qz; /* around Z */
    qz.w = cosf(rollRad * 0.5f); qz.x = 0.0f; qz.y = 0.0f;
    qz.z = sinf(rollRad * 0.5f);
    return quat_mul(qy, quat_mul(qx, qz));
}

/* camera-basis axes from a camera MODEL quaternion (columns of the
 * rotation matrix); the camera looks along -Z. */
static void quat_axes(Quat q, v3 *outX, v3 *outY, v3 *outZ) {
    float x = q.x, y = q.y, z = q.z, w = q.w;
    outX->x = 1 - 2 * (y * y + z * z); outX->y = 2 * (x * y + w * z); outX->z = 2 * (x * z - w * y);
    outY->x = 2 * (x * y - w * z);     outY->y = 1 - 2 * (x * x + z * z); outY->z = 2 * (y * z + w * x);
    outZ->x = 2 * (x * z + w * y);     outZ->y = 2 * (y * z - w * x);     outZ->z = 1 - 2 * (x * x + y * y);
}

/* view matrix (matrixWorldInverse) from camera pos + model quaternion:
 * view = R^T * T(-pos) — rotation ROWS = camera basis axes (X, Y, Z),
 * translation component c = -dot(axis_c, pos)                              */
static mat4 mat4_view_from_quat(v3 pos, Quat q) {
    v3 X, Y, Z;
    quat_axes(q, &X, &Y, &Z);
    mat4 r;
    r.m[0] = X.x; r.m[4] = X.y; r.m[8]  = X.z; r.m[12] = -v3_dot(X, pos);
    r.m[1] = Y.x; r.m[5] = Y.y; r.m[9]  = Y.z; r.m[13] = -v3_dot(Y, pos);
    r.m[2] = Z.x; r.m[6] = Z.y; r.m[10] = Z.z; r.m[14] = -v3_dot(Z, pos);
    r.m[3] = 0;   r.m[7] = 0;   r.m[11] = 0;   r.m[15] = 1.0f;
    return r;
}

/* three.js PerspectiveCamera.updateProjectionMatrix — the element
 * formulas exact (verified element-for-element against the decoded
 * r170 blob's makePerspective WebGL branch: o[0]=f/aspect, o[5]=f,
 * o[10]=(zf+zn)/(zn-zf), o[11]=-1, o[14]=(2*zf*zn)/(zn-zf),
 * column-major); the numerics are the float32 TWIN of r170's float64
 * chain (Math.tan in float64, r170 deriving f via near*tan(fov/2)
 * then the frustum ratios — same values in equal precision; the
 * float32 tanf chain here diverges ~1e-7 rel. W229: the old bare
 * "— exact" over-claimed bit-exactness). */
static mat4 mat4_perspective(float fovYDeg, float aspect, float zn, float zf) {
    float f = 1.0f / tanf(fovYDeg * (float)M_PI / 180.0f / 2.0f);
    mat4 r; memset(&r, 0, sizeof(r));
    r.m[0]  = f / aspect;
    r.m[5]  = f;
    r.m[10] = (zf + zn) / (zn - zf);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * zf * zn) / (zn - zf);
    return r;
}

