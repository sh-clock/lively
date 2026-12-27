/* ==================================================================== */
/* MINI JSON PARSER (for the glTF chunk + camdat.json)                    */
/* ==================================================================== */
typedef enum { JV_NULL, JV_BOOL, JV_NUM, JV_STR, JV_ARR, JV_OBJ } JType;

typedef struct JValue JValue;
struct JValue {
    JType type;
    double num;
    int boolean;
    char *str;                 /* JV_STR (unescaped, NUL-terminated) */
    char *key;                 /* JV_OBJ/ARR element key (NULL in arrays) */
    JValue **items;            /* JV_ARR/JV_OBJ children */
    int count;
    int cap;
};

typedef struct {
    const char *s;
    size_t len, pos;
    int depth;
    JValue *root;
    int failed;
} JParser;

static JValue *jnew(JType t) {
    JValue *v = (JValue *)calloc(1, sizeof(JValue));
    /* W176 (the W137-B remain): the OOM law the number path already
     * carries (:252-258) extended to every allocator — refuse with
     * failed=1, never deref NULL. The callers below all check. */
    if (!v) return NULL;
    v->type = t;
    return v;
}
static void jfree(JValue *v) {
    if (!v) return;
    for (int i = 0; i < v->count; i++) jfree(v->items[i]);
    free(v->items);
    free(v->str);
    free(v->key);
    free(v);
}
/* W176: returns 0 on allocation failure (the caller frees its owned
 * key/child and unwinds with p->failed=1); the old void form assigned
 * straight through a failed realloc (a NULL items write + the old
 * buffer leaked). The temp pointer keeps the old array intact on
 * failure, per the realloc contract. */
static int jpush(JValue *arr, char *key, JValue *child) {
    if (arr->count >= arr->cap) {
        int ncap = arr->cap ? arr->cap * 2 : 8;
        JValue **grown = (JValue **)realloc(arr->items,
                                            sizeof(JValue *) * (size_t)ncap);
        if (!grown) return 0;
        arr->items = grown;
        arr->cap   = ncap;
    }
    arr->items[arr->count] = child;
    if (key) child->key = key;
    arr->count++;
    return 1;
}

static void jskip_ws(JParser *p) {
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p->pos++;
        else break;
    }
}
static JValue *jparse_value(JParser *p);

static char *jparse_string_raw(JParser *p) {
    if (p->pos >= p->len || p->s[p->pos] != '"') { p->failed = 1; return NULL; }
    p->pos++;
    size_t cap = 32, n = 0;
    char *out = (char *)malloc(cap);
    if (!out) { p->failed = 1; return NULL; }   /* W176: the OOM law */
    /* W111 (perf): the escape-free run fast path. The GLB JSON chunk
     * carries megabytes of base64 payload strings (rawTex pixels, ANM
     * raw, audio) with NO escapes; scanning ahead to the closing quote or
     * the first backslash and bulk-copying the verbatim run is byte- and
     * position-identical to the per-char loop below for escape-free runs
     * (same bytes appended, same p->pos on entry to the remainder), and
     * strings WITH an escape fall into the original loop at the backslash
     * — the slow path is the original code, untouched. */
    {
        size_t q = p->pos;
        /* W120: a raw control byte (U+0000-U+001F) is not a
         * JSONStringCharacter — stop the escape-free run at it so the
         * per-char loop below rejects it (the shared check). */
        while (q < p->len && p->s[q] != '"' && p->s[q] != '\\'
               && (unsigned char)p->s[q] >= 0x20) q++;
        size_t run = q - p->pos;
        if (run) {
            while (n + run + 1 > cap) cap = cap * 2 + 4;
            char *grown = (char *)realloc(out, cap);
            if (!grown) { p->failed = 1; free(out); return NULL; }
            out = grown;
            memcpy(out + n, p->s + p->pos, run);
            n += run;
            p->pos = q;
        }
    }
    while (p->pos < p->len && p->s[p->pos] != '"') {
        char c = p->s[p->pos++];
        /* W120: the raw control byte is not a JSONStringCharacter
         * (ECMA-262 excludes U+0000-U+001F; JSON.parse throws and the
         * Java twin rejects — CamtrackJson.java:280-281); only the
         * ESCAPED forms (\n, \t, \uXXXX...) reach the output. */
        if ((unsigned char)c < 0x20) { p->failed = 1; free(out); return NULL; }
        if (c == '\\' && p->pos < p->len) {
            char e = p->s[p->pos++];
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case '/': c = '/';  break;
            case '"': c = '"';  break;
            case '\\': c = '\\'; break;
            case 'u': {
                if (p->pos + 4 > p->len) { p->failed = 1; free(out); return NULL; }
                unsigned cp = 0;
                for (int i = 0; i < 4; i++) {
                    char h = p->s[p->pos++];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                    else { p->failed = 1; free(out); return NULL; }
                }
                /* W120: \u0000 is rejected — the char* data model cannot
                 * represent it (the NUL truncates every strcmp/jstr/jget
                 * read): a hostile 'f\u0000x' key shadowed the genuine
                 * 'f' key at jget (a first-wins violation between
                 * DISTINCT ECMA keys — JSON.parse keeps them distinct).
                 * The Java twin RETAINS the NUL (Java strings can); the
                 * C model cannot, so the reject is the accurate law. */
                if (cp == 0) { p->failed = 1; free(out); return NULL; }
                /* encode UTF-8 (surrogates: keep raw — glTF/camdat are ASCII) */
                if (n + 4 >= cap) {
                    cap = cap * 2 + 4;
                    char *grown = (char *)realloc(out, cap);
                    if (!grown) { p->failed = 1; free(out); return NULL; }
                    out = grown;
                }
                if (cp < 0x80) out[n++] = (char)cp;
                else if (cp < 0x800) {
                    out[n++] = (char)(0xC0 | (cp >> 6));
                    out[n++] = (char)(0x80 | (cp & 0x3F));
                } else {
                    out[n++] = (char)(0xE0 | (cp >> 12));
                    out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    out[n++] = (char)(0x80 | (cp & 0x3F));
                }
                continue;
            }
            default: p->failed = 1; free(out); return NULL;
            }
        }
        if (n + 1 >= cap) {
            cap *= 2;
            char *grown = (char *)realloc(out, cap);
            if (!grown) { p->failed = 1; free(out); return NULL; }
            out = grown;
        }
        out[n++] = c;
    }
    if (p->pos >= p->len) { p->failed = 1; free(out); return NULL; }
    p->pos++;  /* closing quote */
    out[n] = 0;
    return out;
}

/* W120: the ECMA-262 JSONNumber production, validated over the scanned
 * token — -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?  (every other
 * form is a SyntaxError under JSON.parse; see the number scanner's own
 * comment). Returns 1 when the token is a legal JSONNumber. */
static int json_number_valid(const char *s, size_t n) {
    size_t i = 0;
    if (i < n && s[i] == '-') i++;
    if (i >= n || s[i] < '0' || s[i] > '9') return 0;
    if (s[i] == '0') {
        i++;
    } else {
        while (i < n && s[i] >= '0' && s[i] <= '9') i++;
    }
    if (i < n && s[i] == '.') {
        i++;
        if (i >= n || s[i] < '0' || s[i] > '9') return 0;
        while (i < n && s[i] >= '0' && s[i] <= '9') i++;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        if (i < n && (s[i] == '+' || s[i] == '-')) i++;
        if (i >= n || s[i] < '0' || s[i] > '9') return 0;
        while (i < n && s[i] >= '0' && s[i] <= '9') i++;
    }
    return i == n;
}

static JValue *jparse_value(JParser *p) {
    if (p->failed || p->depth > 64) { p->failed = 1; return NULL; }
    jskip_ws(p);
    if (p->pos >= p->len) { p->failed = 1; return NULL; }
    char c = p->s[p->pos];
    if (c == '{') {
        p->pos++; p->depth++;
        JValue *o = jnew(JV_OBJ);
        if (!o) { p->failed = 1; return NULL; }   /* W176: the OOM law */
        jskip_ws(p);
        if (p->pos < p->len && p->s[p->pos] == '}') { p->pos++; p->depth--; return o; }
        for (;;) {
            jskip_ws(p);
            char *key = jparse_string_raw(p);
            if (p->failed) { jfree(o); return NULL; }
            jskip_ws(p);
            if (p->pos >= p->len || p->s[p->pos] != ':') { free(key); jfree(o); p->failed = 1; return NULL; }
            p->pos++;
            JValue *child = jparse_value(p);
            if (p->failed) { free(key); jfree(o); return NULL; }
            /* W176: the OOM law — free the owned key + child subtree,
             * then unwind with failed=1 (no leak, no NULL deref). */
            if (!jpush(o, key, child)) {
                free(key); jfree(child); jfree(o);
                p->failed = 1; return NULL;
            }
            jskip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }
            if (p->pos < p->len && p->s[p->pos] == '}') { p->pos++; p->depth--; return o; }
            p->failed = 1; jfree(o); return NULL;
        }
    }
    if (c == '[') {
        p->pos++; p->depth++;
        JValue *a = jnew(JV_ARR);
        if (!a) { p->failed = 1; return NULL; }   /* W176: the OOM law */
        jskip_ws(p);
        if (p->pos < p->len && p->s[p->pos] == ']') { p->pos++; p->depth--; return a; }
        for (;;) {
            JValue *child = jparse_value(p);
            if (p->failed) { jfree(a); return NULL; }
            /* W176: the OOM law — same unwind as the object loop. */
            if (!jpush(a, NULL, child)) {
                jfree(child); jfree(a);
                p->failed = 1; return NULL;
            }
            jskip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }
            if (p->pos < p->len && p->s[p->pos] == ']') { p->pos++; p->depth--; return a; }
            p->failed = 1; jfree(a); return NULL;
        }
    }
    if (c == '"') {
        char *s = jparse_string_raw(p);
        if (p->failed) return NULL;
        JValue *v = jnew(JV_STR);
        if (!v) { free(s); p->failed = 1; return NULL; }   /* W176 */
        v->str = s;
        return v;
    }
    if (c == 't' && p->pos + 4 <= p->len && !strncmp(p->s + p->pos, "true", 4)) {
        p->pos += 4;
        JValue *v = jnew(JV_BOOL);
        if (!v) { p->failed = 1; return NULL; }   /* W176 */
        v->boolean = 1; v->num = 1; return v;
    }
    if (c == 'f' && p->pos + 5 <= p->len && !strncmp(p->s + p->pos, "false", 5)) {
        p->pos += 5;
        JValue *v = jnew(JV_BOOL);
        if (!v) { p->failed = 1; return NULL; }   /* W176 */
        v->boolean = 0; return v;
    }
    if (c == 'n' && p->pos + 4 <= p->len && !strncmp(p->s + p->pos, "null", 4)) {
        p->pos += 4;
        JValue *v = jnew(JV_NULL);
        if (!v) { p->failed = 1; }                 /* W176 */
        return v;
    }
    /* number */
    {
        /* W120 (the unbounded token law): ECMA-262 JSONNumber has no
         * length cap — the old 63-char stack buffer SILENTLY TRUNCATED
         * a longer token (a 71-digit literal parsed to 1e+62 at top
         * level instead of 1e+70, and failed the in-container ','/'}'
         * check as a phantom parse error; JSON.parse and the Java twin
         * read the whole token). The stack buffer covers every real
         * payload; the heap fallback grows for the hostile tail. */
        char small[64];
        char *buf = small;
        size_t cap = sizeof small, n = 0;
        while (p->pos < p->len) {
            char d = p->s[p->pos];
            if ((d >= '0' && d <= '9') || d == '-' || d == '+' || d == '.' ||
                d == 'e' || d == 'E') {
                if (n + 1 >= cap) {
                    cap = cap * 2;
                    char *grown = (char *)realloc(buf == small ? NULL : buf, cap);
                    if (!grown) { if (buf != small) free(buf); p->failed = 1; return NULL; }
                    if (buf == small) { memcpy(grown, small, n); }
                    buf = grown;
                }
                buf[n++] = d; p->pos++;
            } else break;
        }
        if (n == 0) { p->failed = 1; return NULL; }
        buf[n] = 0;
        /* W120 (the strict-parse law): the ECMA-262 JSONNumber production
         *   -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
         * The old charset+strtod-prefix scan accepted '+1', '-', '--1',
         * '.5', '01', '1.', '1e', '1e+', 'e1' with FABRICATED values
         * (strtod's prefix: [-] -> 0, [.5] -> 0.5, [1e] -> 1, [e1] -> 0)
         * where JSON.parse throws SyntaxError and the Java twin validates
         * the grammar digit-by-digit (CamtrackJson.java:288-346) — a
         * corrupt payload field silently booted with a garbage value
         * instead of rejecting the file (the hostile-GLB law). */
        if (!json_number_valid(buf, n)) {
            if (buf != small) free(buf);
            p->failed = 1; return NULL;
        }
        JValue *v = jnew(JV_NUM);
        if (!v) { if (buf != small) free(buf); p->failed = 1; return NULL; }
        v->num = strtod(buf, NULL);
        if (buf != small) free(buf);
        return v;
    }
}

static JValue *json_parse(const char *text, size_t len) {
    JParser p;
    p.s = text; p.len = len; p.pos = 0; p.depth = 0; p.failed = 0;
    JValue *v = jparse_value(&p);
    if (p.failed) { jfree(v); return NULL; }
    /* W120 (the trailing-content law): ECMA-262 JSONText permits ONLY
     * JSONWhitespace after the root value — 'A B' concatenations and
     * any trailing garbage are a SyntaxError under JSON.parse, and the
     * Java twin refuses ('trailing content', CamtrackJson.java:79-84).
     * The old form silently loaded document A and DROPPED the tail —
     * a hand-merged camdat booted the wrong file. The corpus is safe:
     * every GLB JSON chunk and camdat carries a whitespace-only tail
     * (verified: 120 GLBs + 5 jsons, the glTF space-padding law). */
    jskip_ws(&p);
    if (p.pos != p.len) { jfree(v); return NULL; }
    return v;
}

/* accessors */
/* W137: duplicate keys keep the FIRST entry — jget returns the earliest
 * match and jpush appends both (ECMA JSON.parse is last-wins). Ripper-
 * emitted files carry no duplicate keys; a hand-edited/hand-merged file
 * reaches this and gets the first entry. */
static const JValue *jget(const JValue *obj, const char *key) {
    if (!obj || obj->type != JV_OBJ) return NULL;
    for (int i = 0; i < obj->count; i++)
        if (obj->items[i]->key && !strcmp(obj->items[i]->key, key))
            return obj->items[i];
    return NULL;
}
static const JValue *jarr(const JValue *obj, const char *key) {
    const JValue *v = jget(obj, key);
    return (v && v->type == JV_ARR) ? v : NULL;
}
static const JValue *jat(const JValue *arr, int i) {
    if (!arr || arr->type != JV_ARR || i < 0 || i >= arr->count) return NULL;
    return arr->items[i];
}
static int jcount(const JValue *arr) {
    return (arr && arr->type == JV_ARR) ? arr->count : 0;
}
static double jnum(const JValue *obj, const char *key, double def) {
    const JValue *v = jget(obj, key);
    return (v && v->type == JV_NUM) ? v->num : def;
}
/* v6 (W63): defined double->int32 for JSON fields — (int) of an
 * out-of-range/NaN double is UB (C11 6.3.1.4; the same class juint's
 * v31.4 note below documents), and a hostile GLB JSON chunk can carry
 * 1e999 (strtod -> inf; the mini parser's charset keeps e/E). Every
 * jint/jintb field (SH1X chunkX/minX/env field16-17, waterZones enabled,
 * tv clut, glTF bufferView/byteLength/indices, ...) is engine-internal
 * host-side data — no console ground truth exists for JSON parsing, so
 * the defined behavior replicates the practical x86-64 cvttsd2si result
 * EXACTLY (the "integer indefinite" INT_MIN for EVERY non-fitting
 * value; trunc toward zero in range): byte-identical to every validated
 * build for all inputs, on any conformant host. */
static int jd2i(double d) {
    if (!(d > -2147483649.0 && d < 2147483648.0)) return INT_MIN;
    return (int)d;   /* in range: truncate toward zero (defined) */
}
static int jint(const JValue *obj, const char *key, int def) {
    const JValue *v = jget(obj, key);
    return (v && v->type == JV_NUM) ? jd2i(v->num) : def;
}
static unsigned juint(const JValue *obj, const char *key, unsigned def) {
    /* v31.4 (17-FIX1): UNSIGNED JSON fields — the tvNoise LCG constants
     * exceed INT_MAX (0xA547B39E = 2772939678, 0x892D719C, 0xC65A4B97);
     * jint's `(int)v->num` is an out-of-range double->int conversion
     * (UB — this build yields INT_MIN 0x80000000 for ALL THREE), which
     * degenerated the whole LCG into the fixed point 70000000/80000000:
     * every TV noise draw returned 0, so all state-2/3 durations used
     * the SAME (0>>5)+base and the (LCG%17)*10 jumps never varied. The
     * double->long long->unsigned chain is defined for the full u32
     * range (and negatives wrap modulo 2^32 like the engine).
     * w64-s2: the v31.4 chain still had the i64 hole (w3's PR #286
     * residual): a hostile GLB JSON field outside the i64 range
     * (1e999 -> strtod inf; |d| >= 2^63) makes `(long long)d` UB
     * (C11 6.3.1.4 — UBSAN float-cast-overflow on the juint cast,
     * reproduced on SPU0401 with lcgA=1e999). jd2i's doctrine applies: no console
     * ground truth exists for host-side JSON parsing — replicate the
     * practical x86-64 cvttsd2si result EXACTLY: the i64 "integer
     * indefinite" 0x8000000000000000, whose low-32 (the (unsigned)
     * truncation) is 0. In-range values (incl. negative wrap) are
     * unchanged — byte-identical on every validated build.           */
    const JValue *v = jget(obj, key);
    if (!(v && v->type == JV_NUM)) return def;
    double d = v->num;
    if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0))
        return 0;               /* out of i64 / NaN -> the x86 low-32 = 0 */
    return (unsigned)(long long)d;
}
static int jintb(const JValue *obj, const char *key, int def) {
    /* v27: SH1X fields accept JSON booleans too (isExterior/enabled/
     * alternate are emitted as true/false by the ripper; jint's strict
     * JV_NUM test silently took the default for them) */
    const JValue *v = jget(obj, key);
    return (v && (v->type == JV_NUM || v->type == JV_BOOL)) ? jd2i(v->num) : def;
}
/* w63 (f2, ex-W62-B "camdat env clamping"): JS ToInt32 — the `v | 0` of
 * the camtrack editor's sanitizeEnv/sanitizeTrack clamps (camtrack.html:
 * 8405/8542-8544: Math.max(0, Math.min(20, raw.pair[0] | 0)) etc). The C
 * mirror used to feed the raw JV_NUM double to `(int)`: a JSON 1e999
 * parses via strtod to inf (the mini parser's charset keeps e/E —
 * jparse_value), and (int)inf is OUT OF RANGE for the cast — UBSAN
 * float-cast-overflow (sh1_camdat.c:632-633 pair cast, :320/:339/:361
 * jint32), and where
 * the x86-64 cvttsd2si yields INT_MIN the -1..8/-1..6 clamps landed on
 * -1 where the editor's ToInt32(inf)=0 lands on 0 — the same hand-edited
 * file booted different weather in the editor preview and the engine
 * (probed: pair [1e999,0] wt 1e999 -> engine {-1,-1... -1} vs editor
 * {0,0... 0}). This is the defined ECMA-262 conversion: non-finite -> 0;
 * finite in int32 -> trunc; finite out of int32 -> wrap mod 2^32 — then
 * the field clamps behave exactly like the editor for EVERY number. */
static int js_toint32(double v) {
    double t;
    if (!isfinite(v)) return 0;                 /* ToInt32(NaN/Inf) = 0 */
    t = trunc(v);
    if (t >= -2147483648.0 && t <= 2147483647.0) return (int)t;
    t = fmod(t, 4294967296.0);                   /* wrap into [0, 2^32) */
    if (t < 0) t += 4294967296.0;
    if (t >= 2147483648.0) t -= 4294967296.0;    /* ...then to int32    */
    return (int)t;
}
/* jint's editor-parity twin: JV_NUM-gated js_toint32 — the sanitizeEnv/
 * sanitizeTrack-mirror fields only (the ordinary jint stays raw for the
 * engine-internal GLB fields, whose out-of-domain contract is "ignore"). */
static int jint32(const JValue *obj, const char *key, int def) {
    const JValue *v = jget(obj, key);
    return (v && v->type == JV_NUM) ? js_toint32(v->num) : def;
}
/* W189-F: the FLOAT twin of jd2i's law — defined double->float demotion
 * for JSON fields (the (float) twin of the 6.3.1.4 cast class: C11
 * 6.3.1.5 leaves a FINITE double outside float's range undefined — the
 * hostile "baseColorFactor":[1e39] — while 1e999->inf and NaN pass
 * through Annex F like the parser's own jvec3). No console ground truth
 * exists for JSON parsing (the jd2i doctrine): replicate the host
 * cvtsd2ss round-to-nearest result EXACTLY — the overflow threshold is
 * 2^128-2^103 (half an ulp above FLT_MAX, 0x1.ffffffp+127), at or past
 * which every validated build's raw (float) gave +/-inf; strictly below
 * it the raw cast is already defined (exact or rounds). In-range values
 * are unchanged bit-for-bit. */
static float jd2f(double d) {
    if (isnan(d)) return (float)d;    /* Annex F: the NaN passthrough */
    if (d >= 3.4028235677973366e+38) return INFINITY;
    if (d <= -3.4028235677973366e+38) return -INFINITY;
    return (float)d;   /* in range: exact or rounds (defined) */
}
static const char *jstr(const JValue *obj, const char *key, const char *def) {
    const JValue *v = jget(obj, key);
    return (v && v->type == JV_STR) ? v->str : def;
}
static int jbool(const JValue *obj, const char *key, int def) {
    const JValue *v = jget(obj, key);
    return (v && v->type == JV_BOOL) ? v->boolean : def;
}
/* vec3 array-of-numbers reader -> v3 {x,y,z} */
static int jvec3(const JValue *obj, const char *key, float out[3]) {
    const JValue *a = jarr(obj, key);
    if (jcount(a) < 3) return 0;
    out[0] = (float)jat(a, 0)->num;
    out[1] = (float)jat(a, 1)->num;
    out[2] = (float)jat(a, 2)->num;
    return 1;
}

