#include "sh1_log.h" /* W155: the canonical log law */
/* ==================================================================== */
/* CAMDAT — the CamTrack Editor camera-track format (camdat.json)         */
/* verbatim model of camtrack.html's trackToJSON()/sanitizeTrack() fields,
 * EXCEPT the v13 per-track envDay/envNight pair (sanitizeTrack
 * camtrack.html:8615-8618, trackToJSON :8439-8440): both editor twins
 * round-trip it (CamtrackDoc.java:795-796) and the WALLPAPER HOST resolves
 * it pre-engine (Sh1WallpaperService v9.6: track envDay > model
 * env.dayEnv > ENV_DAY), but the engine has no day/night-phase consumer
 * -- the desktop engine ignores the pair by design (W232-B)            */
/* ==================================================================== */
enum { TRK_LINE = 0, TRK_CIRCLE = 1, TRK_CURVE = 2, TRK_FIXED = 3,
       TRK_POLYLINE = 4, TRK_SPIRAL = 5, TRK_ZIGZAG = 6, TRK_FIGURE8 = 7 };
enum { LOOP_ONCE = 0, LOOP_LOOP = 1, LOOP_PINGPONG = 2 };
enum { LOOK_PATH = 0, LOOK_POINT = 1, LOOK_FIXED = 2, LOOK_NORMAL = 3,
       LOOK_CENTER = 4, LOOK_LAZY = 5 };

typedef struct {
    int type;
    int enabled;
    float fovDeg;
    int loopMode;
    int lookMode;
    int normalDirection;         /* 0 forward, 1 backward */
    /* v21: lookMode 'lazy' (the camtrack v9+ merged path-following +
     * hold-direction mode): the playback orientation approaches the path
     * tangent at <= lazyRateDegS deg/s and HOLDS when aligned.          */
    float lazyRateDegS;
    /* line / curve */
    v3 start, end;
    float speedMS;
    /* circle */
    v3 center;
    float radiusX, radiusZ, startAngleDeg;
    int direction;               /* 0 cw, 1 ccw */
    float speedDegS;
    int arcBounds;
    float arcMinDeg, arcMaxDeg;
    /* curve / polyline (shared points[] store) */
    int nPoints;
    v3 points[64];
    /* spiral */
    float radiusStart, radiusEnd;
    float yStart, yEnd;
    float turns;
    /* zigzag */
    float sizeX, sizeZ;
    int lanes;
    /* figure8 */
    float semiX, semiZ;
    /* fixed */
    v3 position;
    float yawDeg, pitchDeg;
    float yawSpeedDegS, pitchSpeedDegS;
    int yawBounds, pitchBounds;
    float yawMinDeg, yawMaxDeg, pitchMinDeg, pitchMaxDeg;
    /* lookMode point */
    v3 lookAt;
    /* v31 (audit D-2): the PER-TRACK weatherTarget the camtrack editor
     * writes (trackToJSON's per-track tail trio, camtrack.html:8418/:8426/:8435
     * — line cites drift; the anchor is the function) — the engine ignored
     * it entirely. -1 = absent (no weather change); else 0..8, applied
     * through the SAME sharedFunc_800D0B18 sine cross-fade transition
     * the model-level env.weatherTarget boots, when this track becomes
     * the active one.                                                */
    int weatherTarget;
    /* W89-f (the §6.3 item 2 spec — the lost audit/w88 worldobjects.md;
     * surviving anchors camtrack.html:5848-5849 (the panel spec)
     * + :8426-8428/:8608-8609):
     * the PER-TRACK LENS FLARE (tracks[].lensFlare). Before this the
     * camdat schema had no per-track flare at all — only the model env
     * (models[].env.lensFlare, parsed at :660-665 below) and the IMPLICIT
     * fixCam inheritance (PR#328, sh1_main.c: the ACTIVE track's resolved
     * fixCam carries its room camera's own flare); an author could not
     * INTENTIONALLY author a per-track flare. -1 = absent (the fixCam
     * inheritance tier stands, exactly as before); else 0..5 (the
     * e_LensFlareType domain, view/enums.h:6-13: 0 Default, 1 Custom,
     * 2..5 Preset1..4). Engine tier ladder (highest first): the CLI
     * --lensflare > this per-track field > the model env lensFlare >
     * the PR#328 fixCam inheritance > the --vcam per-frame road read >
     * the engine default 0 — the weatherTarget v31 house style (the
     * track is more specific than the model env; the CLI beats every
     * authored camdat tier, the documented editor precedence).        */
    int lensFlare;
    /* v50 (W70): the per-track GAME fixed-camera reference — the index
     * into the booted GLB's SH1X.cameras.fixedAngles (the decomp
     * g_MapOverlayHdr.cameraPaths tables). Absent -> -1 (the authored
     * fields stand). Resolved by camdat_resolve_fixcams AFTER the scene
     * loads (the GLB must be parsed first): a fixed track with a valid
     * fixCam gets position <- eye, lookAt <- watch, lookMode <- point,
     * fovDeg <- the game fov (the PS1-exact 53.1301). The authored
     * values are the fallback when the GLB has no cameras block
     * (pre-v50 GLBs) or the index is out of range (warned, ignored). */
    int fixCam;
    char name[64];
} CamTrack;

typedef struct {
    CamTrack *tracks;
    int trackCount;
    int activeTrack;             /* first enabled track (play target) */
    int fogon;                   /* per-model flags riding with the GLB entry */
    int nighton;                 /* (camtrack.html: strict booleans, consumer-defined) */
    int flashlighton;
    char modelFile[256];
    /* ---- v13: the v2 camdat per-model env object (models[].env) --------
     * The camtrack_v2 editor's World & Weather panel writes the full world
     * selection alongside the legacy flags (which it DERIVES from it).
     * Present-field semantics mirror the editor's sanitizeEnv whitelist
     * EXACTLY (camtrack_v2 docToJSON -> sanitizeEnv):
     *   pair:[A,B]        both clamped 0..20, absent -> -1,-1
     *   weatherTarget     clamped -1..8, absent -> -1 (V53: -1 = no transition)
     *   bootWeather       clamped -1..6, absent -> -1 (-1 = map0 default)
     *   lensFlare         clamped 0..5, absent -> -1
     *   flashlightOn      STRICT boolean (JV_BOOL), absent -> -1
     *   psxWobble/dither/particles/engine: STRICT booleans, absent -> -1
     * Priority at boot: CLI flags > camdat env > camdat legacy flags >
     * engine defaults (the same precedence the editor documents: URL/CLI
     * overrides the saved selection).                                                */
    int hasEnv;                 /* >=1 whitelisted env field kept (the
                                 * twin's Object.keys(e).length law)      */
    int envPair0, envPair1;     /* -1,-1 absent; else 0..20              */
    int envWeatherTarget;       /* -1 absent; else 0..8 (D0B18 arg)      */
    int envBootWeather;         /* -1 absent/map0; else 0..6 recipe      */
    int envLensFlare;           /* -1 absent; else 0..5                  */
    int envFlashlightOn;        /* -1 absent; else 0/1                   */
    int envPsxWobble;           /* -1 absent; else 0/1 (0 = --modern)    */
    int envDither;              /* -1 absent; else 0/1                   */
    int envParticles;           /* -1 absent; else 0/1 (0 = --nosnow)    */
    int envEngine;              /* -1 absent; else 0/1 (0 = --nofog)     */
    int envAnimsDemo;           /* -1 absent; else 0/1 (1 = --anims-demo) */
    /* ---- T7 (v35): the USER PROGRAMMABLE LIGHT (models[].light) --------
     * The camtrack editor's LIGHT panel block — the authored 6-DOF light
     * that emulates Harry's flashlight (position AND aim independent of
     * the camera; disable-able; never fires in day modes — the verbatim
     * Spot-mode/unavailable gates):
     *   on: strict boolean (absent -> -1, the env flashlightOn/camdat
     *       flashlighton resolution stands)
     *   follow: "camera" (the Harry anchor: offset/rot in the camera
     *       frame) | "world" (a free-world pose: pos + a world-fixed rot)
     *   pos[3]: meters, world space (follow "world")
     *   rot[3]: pitch,yaw,roll DEGREES (the aim — the angle distinction;
     *       the verbatim default -15,0,0; roll carries no engine term)
     *   offset[3]: camera-local meters (follow "camera")
     *   ahead: meters forward along the beam                                   */
    int hasLight;               /* >=1 whitelisted light field kept (the
                                 * twin's Object.keys(l).length law)     */
    int lightOn;                /* -1 absent; else 0/1 */
    int lightFollow;            /* 0 = camera (default), 1 = world */
    float lightPos[3];          /* world meters */
    float lightRot[3];          /* pitch,yaw,roll degs */
    int hasLightRot;            /* rot authored in the camdat */
    float lightOffset[3];       /* camera-local meters (glTF axes) */
    int hasLightOffset;         /* offset authored in the camdat */
    float lightAhead;           /* meters along the beam (>= 0) */
    /* v49 (task 3): the LINE light — the camtrack editor twin's travel
     * surface (models[].light mode "line": start->end at speedMS with
     * loopMode; the camtrack lightWorldPos math mirrored 1:1)          */
    int   lightLine;            /* 1 = mode line (or start/end/speedMS auto) */
    float lightLineStart[3];     /* world meters */
    float lightLineEnd[3];      /* world meters */
    float lightLineSpeedMS;     /* m/s (speedMS; >0 arms the travel) */
    int   lightLineLoop;        /* 0 loop, 1 once, 2 pingPong */
} Camdat;

static int camdat_parse_loop(const char *s, int def) {
    if (s && !strcmp(s, "loop")) return LOOP_LOOP;
    if (s && !strcmp(s, "once")) return LOOP_ONCE;
    if (s && !strcmp(s, "pingPong")) return LOOP_PINGPONG;
    return def;
}
static int camdat_parse_type(const char *s) {
    if (s && !strcmp(s, "line")) return TRK_LINE;
    if (s && !strcmp(s, "circle")) return TRK_CIRCLE;
    if (s && !strcmp(s, "curve")) return TRK_CURVE;
    if (s && !strcmp(s, "fixed")) return TRK_FIXED;
    if (s && !strcmp(s, "polyline")) return TRK_POLYLINE;
    if (s && !strcmp(s, "spiral")) return TRK_SPIRAL;
    if (s && !strcmp(s, "zigzag")) return TRK_ZIGZAG;
    if (s && !strcmp(s, "figure8")) return TRK_FIGURE8;
    return -1;
}

/* camtrack.html sanitizeTrack: lookMode = pick(raw.lookMode, [per-type list], def)
 * — a value NOT in the type's list falls back to the type default.         */
static int camdat_parse_look_typed(const char *s, int type) {
    int def;
    int allowCenter;
    switch (type) {
    case TRK_LINE:      def = LOOK_PATH;   allowCenter = 0; break; /* [path,lazy,point,fixed,normal] */
    case TRK_CIRCLE:    def = LOOK_CENTER; allowCenter = 1; break; /* [center,point,path,lazy,fixed,normal] */
    case TRK_CURVE:     def = LOOK_PATH;   allowCenter = 0; break; /* [path,lazy,point,fixed,normal] */
    case TRK_POLYLINE:  def = LOOK_PATH;   allowCenter = 0; break; /* [path,lazy,point,fixed,normal] */
    case TRK_SPIRAL:    def = LOOK_CENTER; allowCenter = 1; break; /* [center,point,path,lazy,fixed,normal] */
    case TRK_ZIGZAG:    def = LOOK_PATH;   allowCenter = 1; break; /* [path,lazy,center,point,fixed,normal] */
    case TRK_FIGURE8:   def = LOOK_CENTER; allowCenter = 1; break; /* [center,point,path,lazy,fixed,normal] */
    default:            def = LOOK_PATH;   allowCenter = 0; break; /* fixed: lookMode IS
                                                                     * parsed like every type (V45 F-1) — but INERT:
                                                                     * the fixed evaluator ignores it (cf. :822/:944) */
    }
    if (s) {
        if (!strcmp(s, "path")) return LOOK_PATH;
        if (!strcmp(s, "lazy")) return LOOK_LAZY;   /* v21: camtrack v9+ merged mode */
        if (!strcmp(s, "point")) return LOOK_POINT;
        if (!strcmp(s, "fixed")) return LOOK_FIXED;
        if (!strcmp(s, "normal")) return LOOK_NORMAL;
        if (allowCenter && !strcmp(s, "center")) return LOOK_CENTER;
    }
    return def;
}

/* camtrack.html: loopMode default =
 * (line|polyline|spiral|zigzag) ? 'pingPong' : 'loop'                      */
static int camdat_loop_default(int type) {
    return (type == TRK_LINE || type == TRK_POLYLINE ||
            type == TRK_SPIRAL || type == TRK_ZIGZAG) ? LOOP_PINGPONG : LOOP_LOOP;
}

/* track type name (camtrack.html type strings) */
static const char *camtrack_type_name(int type) {
    switch (type) {
    case TRK_LINE: return "line";
    case TRK_CIRCLE: return "circle";
    case TRK_CURVE: return "curve";
    case TRK_FIXED: return "fixed";
    case TRK_POLYLINE: return "polyline";
    case TRK_SPIRAL: return "spiral";
    case TRK_ZIGZAG: return "zigzag";
    case TRK_FIGURE8: return "figure8";
    default: return "?";
    }
}
static const char *camtrack_look_name(int look) {
    switch (look) {
    case LOOK_PATH: return "path";
    case LOOK_LAZY: return "lazy";   /* v21: the camtrack v9+ merged look mode */
    case LOOK_POINT: return "point";
    case LOOK_FIXED: return "fixed";
    case LOOK_NORMAL: return "normal";
    case LOOK_CENTER: return "center";
    default: return "?";
    }
}

/* V45 (H1-F1): the W87-H non-finite-counts-as-absent gates for the
 * camdat MEASUREMENT fields — the camtrack twin's fin()/vec3() element
 * rules (camtrack.html:8531 `fin(v,def) = (typeof v === 'number' &&
 * isFinite(v)) ? v : def` and the W87-H note at :8526-8530: a non-finite
 * counts as ABSENT, the field's own default). The C mini parser accepts
 * the e/E charset (sh1_json.c) and strtod("1e999") = inf as JV_NUM, so
 * the old plain jnum gates kept it: "speedMS": 1e999 -> inf speed
 * camera, "arcMinDeg": -1e999 -> -inf bounds with arcBounds=TRUE — while
 * the twin dropped the field (its own default). The W86-d fixCam /
 * W89-C weatherTarget / W89-f lensFlare isFinite gates already closed
 * exactly this class for the int fields; these are the float measurement
 * fields the twin fin()s (speedMS/speedDegS/radii/startAngleDeg/
 * yStart/yEnd/yaw/pitch/sizes/semis/bounds + the vec3 element
 * rule: a non-finite element falls to the junk slot 0, the twin's
 * vec3 el() at :8513). Well-formed camdats never carry one (JSON
 * cannot represent a non-finite; the editor never exports one).
 * W195 (audit BUG-2) correction: the old note said "identical
 * mapping for every finite value" — FALSE at the float-overflow
 * boundary. A JSON-finite double outside float's range (e.g. 1e300)
 * passed isfinite on both sides but hit the raw (float) demotion as
 * C11 6.3.1.5 UB (the host cvtsd2ss gave inf: a hostile circle
 * speedDegS 1e300 NaNs the pose below, while the twin keeps 1e300
 * finite in double and evaluates a finite, if wild, pose). Every
 * double->float demotion in this file now routes through jd2f
 * (sh1_json.c:471-475, the W189-F law: in-range bit-identical, past
 * 2^128-2^103 -> +/-inf = the host result every validated build
 * produced; the same fix class as sh1_sh1x_ot.c:597-609). NOTE the
 * fields the twin keeps on plain num() (fovDeg/lazyRateDegS/lanes/
 * turns — the W87-H two-sided clamps, e.g. :8653 clamp(num(raw.turns,
 * 1.25),0.05,20), tame inf identically on both sides) demote through
 * jd2f too: parity holds. */
static double jnumfin(const JValue *obj, const char *key, double def) {
    const JValue *v = jget(obj, key);
    return (v && v->type == JV_NUM && isfinite(v->num)) ? v->num : def;
}
/* the twin's vec3() with the W87-H element rule: number+finite ->
 * itself, true -> 1, everything else (string/false/null/non-finite
 * number) -> the junk slot 0. */
static int jvec3fin(const JValue *obj, const char *key, float out[3]) {
    const JValue *a = jarr(obj, key);
    if (jcount(a) < 3) return 0;
    for (int i = 0; i < 3; i++) {
        const JValue *e = jat(a, i);
        out[i] = (e && ((e->type == JV_NUM && isfinite(e->num)) ||
                        e->type == JV_BOOL)) ? jd2f(e->num) : 0.0f;
    }
    return 1;
}

/* sanitizeTrack() defaults from camtrack.html */
static int camdat_load_track(const JValue *raw, CamTrack *t) {
    int type = camdat_parse_type(jstr(raw, "type", NULL));
    if (type < 0) return 0;
    memset(t, 0, sizeof(*t));
    t->type = type;
    t->enabled = jbool(raw, "enabled", 1);
    t->fovDeg = jd2f(jnum(raw, "fovDeg", 60.0));
    if (t->fovDeg < 5) t->fovDeg = 5;
    if (t->fovDeg > 140) t->fovDeg = 140;
    t->loopMode = camdat_parse_loop(jstr(raw, "loopMode", NULL),
                                    camdat_loop_default(type));
    t->lookMode = camdat_parse_look_typed(jstr(raw, "lookMode", NULL), type);
    /* v21: lazyRateDegS — camtrack v9/v10 sanitizeTrack clamps to [1,720]
     * with default 25 (makeTrack's v9.1 default fix).                    */
    t->lazyRateDegS = jd2f(jnum(raw, "lazyRateDegS", 25.0));
    if (t->lazyRateDegS < 1.0f) t->lazyRateDegS = 1.0f;
    if (t->lazyRateDegS > 720.0f) t->lazyRateDegS = 720.0f;
    t->normalDirection = !strcmp(jstr(raw, "normalDirection", "forward"), "backward") ? 1 : 0;
    /* name cap divergence (V45 B-4/F-9): name[64] keeps up to 63 BYTES
     * (a multi-byte UTF-8 name truncates earlier than 63 characters
     * and possibly MID-SEQUENCE, leaving an invalid UTF-8 tail byte in
     * t->name — consumed only by display/warning strings);
     * the camtrack editor twin clips at 60 (sanitizeTrack
     * raw.name.slice(0, 60), camtrack.html:8588; input maxLength 60) —
     * a hand-edited 61-63-char name survives this parse but truncates
     * on any editor import/re-export. Display-only: --track N selection
     * is index-based (the --track parse below), never by name. */
    snprintf(t->name, sizeof(t->name), "%s", jstr(raw, "name", ""));
    /* v31 (audit D-2): the per-track weatherTarget (the camtrack editor's
     * trackToJSON writes it; sanitizeTrack clamps 0..8 like the model-level
     * env one). Absent (or non-number) -> -1: no weather transition.
     * W89-C (the W87-H REAL-BUT-UNFIXED-1 engine fix, the W86-d fixCam
     * class): the editor twin's gate is present + typeof number + isFinite
     * (camtrack.html:8600-8601
     * `tr.weatherTarget = raw.weatherTarget != null &&
     *    typeof raw.weatherTarget === 'number' && isFinite(raw.weatherTarget)
     *    ? Math.max(-1, Math.min(8, raw.weatherTarget | 0)) : null`) — a
     * hand-edited "weatherTarget": 1e999 (JSON -> strtod inf, JV_NUM) is
     * DROPPED there (the track inherits models[].env.weatherTarget) while
     * the old JV_NUM-only gate took it: jint32(inf) = js_toint32(inf) = 0
     * (the ECMA-262 ToInt32 rule, sh1_json.c:396-405) clamped to 0, so the
     * engine armed a D0B18(0) transition-to-NONE against the SAME file the
     * editor previews with the inherited env weather. Drop the non-finite
     * exactly like the fixCam isFinite rule below (well-formed camdats
     * never carry it; finite values map identically). NOTE: the ENV-level
     * weatherTarget has NO isFinite on EITHER side (the editor's
     * sanitizeEnv num() gate is typeof-number only, camtrack.html:8491;
     * both coerce inf to 0) — parity holds there; the track-level field
     * is the only divergent one.                                        */
    t->weatherTarget = -1;
    if (jget(raw, "weatherTarget") &&
        jget(raw, "weatherTarget")->type == JV_NUM &&
        isfinite(jget(raw, "weatherTarget")->num)) {
        int v = jint32(raw, "weatherTarget", -1);
        /* V53: -1 = no transition (the absent semantics, kept for a
         * present -1 too — the same rule as the env-level field)     */
        if (v < -1) v = -1;
        if (v > 8) v = 8;                          /* clamp -1..8 */
        t->weatherTarget = v;
    }
    /* W89-f: the per-track lens flare — the parse mirrors the model env
     * one VERBATIM (the :660-665 form: JV_NUM gate, clamp 0..5, absent
     * -> -1). W89-f amendment (VerE/VerI, the w89-c weatherTarget class):
     * the JS twin's sanitizer requires isFinite (camtrack.html:8608-8609)
     * — a hostile non-finite lensFlare (JSON 1e999 -> strtod inf) must read
     * as ABSENT here too (the old JV_NUM-only gate took it: js_toint32(inf)
     * = 0 clamped to 0 = Default, against the same file the editor drops).
     * The env-level lensFlare (:660-665) stays JV_NUM on BOTH sides (the
     * B-4 domain note) — parity holds there, as with weatherTarget env. */
    t->lensFlare = -1;
    if (jget(raw, "lensFlare") && jget(raw, "lensFlare")->type == JV_NUM &&
        isfinite(jget(raw, "lensFlare")->num)) {
        int v = jint32(raw, "lensFlare", -1);
        if (v < 0) v = 0;
        if (v > 5) v = 5;                          /* clamp 0..5 */
        t->lensFlare = v;
    }
    /* v50 (W70): the per-track fixCam reference (see the CamTrack field
     * comment; sanitizeTrack-twin: present + number -> int, absent -> -1;
     * the range check happens at RESOLUTION against the booted GLB).
     * W86-d (the consumer audit): the "number" gate is the JS TWIN's
     * exact rule (camtrack.html sanitizeTrack): present + typeof number
     * + isFinite — a non-finite value (JSON 1e999 -> strtod inf) never
     * counts as present there (isFinite drops it; the track never
     * exports it). The old JV_NUM gate took it: js_toint32(inf) = 0
     * (the ECMA-262 ToInt32 rule), so a HAND-WRITTEN hostile camdat
     * with fixCam 1e999 resolved to CAMERA 0 on the C while the editor
     * twin dropped the reference — a twin divergence in exactly the
     * hostile class. Drop it here too (absent -> authored fields
     * stand). Well-formed camdats never carry it; index stability is
     * untouched (finite indices map identically). */
    t->fixCam = -1;
    if (jget(raw, "fixCam") && jget(raw, "fixCam")->type == JV_NUM &&
        isfinite(jget(raw, "fixCam")->num)) {
        int fc = jint32(raw, "fixCam", -1);
        if (fc < -1) fc = -1;
        if (fc > 999) fc = 999;                    /* absurd -> warned later */
        t->fixCam = fc;
    }

    float def3[3] = {0, 1, 0};
    if (type == TRK_LINE) {
        float st[3], en[3];
        if (!jvec3fin(raw, "start", st)) memcpy(st, def3, sizeof(st));
        if (!jvec3fin(raw, "end", en)) { en[0] = 1; en[1] = 1; en[2] = 0; }
        t->start = (v3){st[0], st[1], st[2]};
        t->end = (v3){en[0], en[1], en[2]};
        t->speedMS = jd2f(jnumfin(raw, "speedMS", 1.0));
        if (t->speedMS < 0.001f) t->speedMS = 0.001f;
        if (!jvec3fin(raw, "lookAt", st)) memcpy(st, def3, sizeof(st));
        t->lookAt = (v3){st[0], st[1], st[2]};
        t->yawDeg = jd2f(jnumfin(raw, "yawDeg", 0.0));
        t->pitchDeg = jd2f(jnumfin(raw, "pitchDeg", 0.0));
    } else if (type == TRK_CIRCLE) {
        float c[3];
        if (!jvec3fin(raw, "center", c)) memcpy(c, def3, sizeof(c));
        t->center = (v3){c[0], c[1], c[2]};
        t->radiusX = jd2f(jnumfin(raw, "radiusX", 1.0));
        t->radiusZ = jd2f(jnumfin(raw, "radiusZ", t->radiusX));
        if (t->radiusX < 0.01f) t->radiusX = 0.01f;
        if (t->radiusZ < 0.01f) t->radiusZ = 0.01f;
        t->startAngleDeg = jd2f(jnumfin(raw, "startAngleDeg", 0.0));
        t->direction = !strcmp(jstr(raw, "direction", "cw"), "ccw") ? 1 : 0;
        t->speedDegS = jd2f(jnumfin(raw, "speedDegS", 6.0));
        /* v41 audit (B-1): camtrack.html sanitizeTrack clamps the circle
         * speedDegS to >= 0.001 (Math.max(fin(raw.speedDegS, 6), 0.001),
         * camtrack.html:8642) — the spiral/figure8 parses below already
         * mirror their editor clamps; the missing circle clamp made a
         * hand-authored -6 spin 6 deg/s here but near-freeze in the editor
         * preview (and the editor's export silently rewrote -6 -> 0.001).
         * Same one-line normalization as the siblings = lockstep on both
         * sides of the import. */
        if (t->speedDegS < 0.001f) t->speedDegS = 0.001f;
        /* camtrack.html sanitizeTrack RECONSTRUCTS the bounds flag (the JSON
         * format itself stores only arcMinDeg/arcMaxDeg — trackToJSON never
         * writes an "arcBounds" field):
         *   arcBounds = raw.arcMinDeg != null && raw.arcMaxDeg != null &&
         *               num(raw.arcMaxDeg, 1) > num(raw.arcMinDeg, 0)
         * v48 audit (A18-1): the JS `!= null` gate rejects an EXPLICIT JSON
         * null too (camtrack.html:8643; the Java twin CamtrackDoc.java:1666-1668
         * `if (mn == null || mx == null) return false;` likewise), but the C
         * presence gate jget()!=NULL passes a JV_NULL node through — so
         * {"arcMinDeg": null, "arcMaxDeg": null} parsed as arcBounds=TRUE
         * with the -90/90 defaults (bounded/ricochet) here while the editor
         * and the Java twin give false (free rotation). A key must be present
         * AND non-null to count. */
        t->arcBounds = jget(raw, "arcMinDeg") != NULL && jget(raw, "arcMinDeg")->type != JV_NULL &&
                       jget(raw, "arcMaxDeg") != NULL && jget(raw, "arcMaxDeg")->type != JV_NULL &&
                       jnumfin(raw, "arcMaxDeg", 1.0) > jnumfin(raw, "arcMinDeg", 0.0);
        t->arcMinDeg = jd2f(jnumfin(raw, "arcMinDeg", -90.0));
        t->arcMaxDeg = jd2f(jnumfin(raw, "arcMaxDeg", 90.0));
        /* makeTrack default: circle lookAt = center */
        if (!jvec3fin(raw, "lookAt", c)) t->lookAt = t->center;
        else t->lookAt = (v3){c[0], c[1], c[2]};
        t->yawDeg = jd2f(jnumfin(raw, "yawDeg", 0.0));
        t->pitchDeg = jd2f(jnumfin(raw, "pitchDeg", 0.0));
    } else if (type == TRK_CURVE || type == TRK_POLYLINE) {
        const JValue *pts = jarr(raw, "points");
        int n = jcount(pts);
        if (n < 2) return 0;             /* both need at least 2 anchors */
        if (n > 64) n = 64;
        t->nPoints = n;
        for (int i = 0; i < n; i++) {
            const JValue *pt = jat(pts, i);   /* each point is a [x,y,z] array */
            float p[3] = {0, 1, 0};
            if (pt && pt->type == JV_ARR && pt->count >= 3) {
                /* the twin's vec3 element rule (W87-H): a non-finite
                 * element falls to the junk slot 0 (camtrack.html
                 * :8513 el()) — the same jvec3fin rule as the
                 * start/end/center fields above. */
                for (int e = 0; e < 3; e++) {
                    const JValue *el = jat(pt, e);
                    p[e] = (el && ((el->type == JV_NUM && isfinite(el->num)) ||
                                   el->type == JV_BOOL)) ? jd2f(el->num) : 0.0f;
                }
            }
            t->points[i] = (v3){p[0], p[1], p[2]};
        }
        t->speedMS = jd2f(jnumfin(raw, "speedMS", 1.0));
        if (t->speedMS < 0.001f) t->speedMS = 0.001f;
        /* sanitizeTrack default: lookAt = [0,1,0] (curve/polyline default) */
        if (!jvec3fin(raw, "lookAt", def3)) {}
        t->lookAt = (v3){def3[0], def3[1], def3[2]};
        t->yawDeg = jd2f(jnumfin(raw, "yawDeg", 0.0));
        t->pitchDeg = jd2f(jnumfin(raw, "pitchDeg", 0.0));
    } else if (type == TRK_SPIRAL) {
        float c[3];
        if (!jvec3fin(raw, "center", c)) memcpy(c, def3, sizeof(c));
        t->center = (v3){c[0], c[1], c[2]};
        t->radiusStart = jd2f(jnumfin(raw, "radiusStart", 2.5));
        if (t->radiusStart < 0.02f) t->radiusStart = 0.02f;
        t->radiusEnd = jd2f(jnumfin(raw, "radiusEnd", 1.0));
        if (t->radiusEnd < 0.02f) t->radiusEnd = 0.02f;
        t->yStart = jd2f(jnumfin(raw, "yStart", 0.0));
        t->yEnd = jd2f(jnumfin(raw, "yEnd", 0.0));
        t->startAngleDeg = jd2f(jnumfin(raw, "startAngleDeg", 0.0));
        t->direction = !strcmp(jstr(raw, "direction", "cw"), "ccw") ? 1 : 0;
        /* REIMPLEMENT of PR #349: `turns` stays on plain num()+clamp —
         * the twin's own rule (camtrack.html:8717 clamp(num(raw.turns,
         * 1.25), 0.05, 20)): a hostile 1e999 falls to the CLAMP's 20 cap
         * on both twins; the jnumfin form fell to the 1.25 default (a
         * NEW engine-vs-twin divergence in exactly the hostile class the
         * PR closes) */
        t->turns = jd2f(jnum(raw, "turns", 1.25));
        if (t->turns < 0.05f) t->turns = 0.05f;    /* clamp(num,0.05,20) */
        if (t->turns > 20.0f) t->turns = 20.0f;
        t->speedDegS = jd2f(jnumfin(raw, "speedDegS", 15.0));
        if (t->speedDegS < 0.001f) t->speedDegS = 0.001f;
        /* lookAt default = center (like circle) */
        if (!jvec3fin(raw, "lookAt", c)) t->lookAt = t->center;
        else t->lookAt = (v3){c[0], c[1], c[2]};
        t->yawDeg = jd2f(jnumfin(raw, "yawDeg", 0.0));
        t->pitchDeg = jd2f(jnumfin(raw, "pitchDeg", 0.0));
    } else if (type == TRK_ZIGZAG) {
        float c[3];
        if (!jvec3fin(raw, "center", c)) memcpy(c, def3, sizeof(c));
        t->center = (v3){c[0], c[1], c[2]};
        t->sizeX = jd2f(jnumfin(raw, "sizeX", 4.0));
        if (t->sizeX < 0.05f) t->sizeX = 0.05f;
        t->sizeZ = jd2f(jnumfin(raw, "sizeZ", 3.0));
        if (t->sizeZ < 0.05f) t->sizeZ = 0.05f;
        {   /* lanes = clamp(Math.round(num(raw.lanes,3)) || 2, 2, 64)
             * (camtrack.html:8734). W87-E2: the round result must be
             * clamped IN DOUBLE before the int cast — the twin never
             * narrows first (clamp() runs on Math.round's number). A
             * hostile non-finite/huge lanes (1e999 -> strtod inf via the
             * parser's e/E charset; 1e10 > INT_MAX) hit the (int) cast as
             * formal UB (C11 6.3.1.4 — the same class the v40 E-F1 / w62-B
             * F3 --cam fixes closed): x86 reads the integer-indefinite
             * INT_MIN, which the low clamp turned into 2 LANES, while the
             * JS twin clamps Infinity to 64 — a twin divergence in the
             * hostile class, next to the W86-d fixCam isFinite fix above.
             * clamp-before-cast: identical for every in-range value (the
             * round-half-away form), 2/64 for the out-of-range edges.  */
            double lv = jnum(raw, "lanes", 3.0);
            double lr = lv >= 0 ? lv + 0.5 : lv - 0.5;  /* Math.round */
            int lanes;
            if (!(lr >= 2.0))      lanes = 2;   /* round<2 / 0 (|| 2) / NaN */
            else if (lr >= 64.0)   lanes = 64;  /* +inf / huge (the hi clamp) */
            else                   lanes = (int)lr;   /* in range: no UB */
            t->lanes = lanes;
        }
        t->speedMS = jd2f(jnumfin(raw, "speedMS", 1.0));
        if (t->speedMS < 0.001f) t->speedMS = 0.001f;
        if (!jvec3fin(raw, "lookAt", def3)) {}
        t->lookAt = (v3){def3[0], def3[1], def3[2]};
        t->yawDeg = jd2f(jnumfin(raw, "yawDeg", 0.0));
        t->pitchDeg = jd2f(jnumfin(raw, "pitchDeg", 0.0));
    } else if (type == TRK_FIGURE8) {
        float c[3];
        if (!jvec3fin(raw, "center", c)) memcpy(c, def3, sizeof(c));
        t->center = (v3){c[0], c[1], c[2]};
        t->semiX = jd2f(jnumfin(raw, "semiX", 2.0));
        if (t->semiX < 0.02f) t->semiX = 0.02f;
        t->semiZ = jd2f(jnumfin(raw, "semiZ", 1.5));
        if (t->semiZ < 0.02f) t->semiZ = 0.02f;
        t->startAngleDeg = jd2f(jnumfin(raw, "startAngleDeg", 0.0));
        t->direction = !strcmp(jstr(raw, "direction", "cw"), "ccw") ? 1 : 0;
        t->speedDegS = jd2f(jnumfin(raw, "speedDegS", 12.0));
        if (t->speedDegS < 0.001f) t->speedDegS = 0.001f;
        if (!jvec3fin(raw, "lookAt", c)) t->lookAt = t->center;
        else t->lookAt = (v3){c[0], c[1], c[2]};
        t->yawDeg = jd2f(jnumfin(raw, "yawDeg", 0.0));
        t->pitchDeg = jd2f(jnumfin(raw, "pitchDeg", 0.0));
    } else { /* fixed */
        float p[3];
        if (!jvec3fin(raw, "position", p)) { p[0] = 1; p[1] = 1; p[2] = 0; }
        t->position = (v3){p[0], p[1], p[2]};
        t->yawDeg = jd2f(jnumfin(raw, "yawDeg", 0.0));
        t->pitchDeg = jd2f(jnumfin(raw, "pitchDeg", 0.0));
        t->yawSpeedDegS = jd2f(jnumfin(raw, "yawSpeedDegS", 0.0));
        t->pitchSpeedDegS = jd2f(jnumfin(raw, "pitchSpeedDegS", 0.0));
        /* sanitizeTrack reconstruction (same rule as the circle arc):
         *   yawBounds = raw.yawMinDeg != null && raw.yawMaxDeg != null &&
         *               num(raw.yawMaxDeg, 1) > num(raw.yawMinDeg, 0)
         * v48 audit (A18-1): the JS `!= null` gate (camtrack.html:8790) also
         * rejects an explicit JSON null — see the arcBounds note above. */
        t->yawBounds = jget(raw, "yawMinDeg") != NULL && jget(raw, "yawMinDeg")->type != JV_NULL &&
                       jget(raw, "yawMaxDeg") != NULL && jget(raw, "yawMaxDeg")->type != JV_NULL &&
                       jnumfin(raw, "yawMaxDeg", 1.0) > jnumfin(raw, "yawMinDeg", 0.0);
        /* camtrack.html:8792 — same `!= null` semantics for the pitch pair. */
        t->pitchBounds = jget(raw, "pitchMinDeg") != NULL && jget(raw, "pitchMinDeg")->type != JV_NULL &&
                         jget(raw, "pitchMaxDeg") != NULL && jget(raw, "pitchMaxDeg")->type != JV_NULL &&
                         jnumfin(raw, "pitchMaxDeg", 1.0) > jnumfin(raw, "pitchMinDeg", 0.0);
        t->yawMinDeg = jd2f(jnumfin(raw, "yawMinDeg", -45.0));
        t->yawMaxDeg = jd2f(jnumfin(raw, "yawMaxDeg", 45.0));
        t->pitchMinDeg = jd2f(jnumfin(raw, "pitchMinDeg", -10.0));
        t->pitchMaxDeg = jd2f(jnumfin(raw, "pitchMaxDeg", 10.0));
    }
    return 1;
}

static int camdat_load(Camdat *cd, const char *path, const char *glbName) {
    memset(cd, 0, sizeof(*cd));
    cd->activeTrack = -1;
    cd->envPair0 = cd->envPair1 = -1;
    cd->envWeatherTarget = -1;
    cd->envBootWeather = -1;
    cd->envLensFlare = -1;
    cd->envFlashlightOn = -1;
    cd->envPsxWobble = -1;
    cd->envDither = -1;
    cd->envParticles = -1;
    cd->envEngine = -1;
    cd->envAnimsDemo = -1;
    long len = 0;
    uint8_t *data = read_whole_file(path, &len);
    if (!data) {
        LOG_ERR("cannot open camdat %s\n", path);
        return 0;
    }
    JValue *root = json_parse((const char *)data, (size_t)len);
    free(data);
    if (!root) {
        LOG_ERR("camdat %s: JSON parse error\n", path);
        return 0;
    }
    const char *baseName = glbName;
    const char *slash = strrchr(glbName ? glbName : "", '/');
#ifdef _WIN32
    { const char *bs = strrchr(glbName ? glbName : "", '\\'); if (bs && (!slash || bs > slash)) slash = bs; }
#endif
    if (slash) baseName = slash + 1;

    const JValue *models = jarr(root, "models");
    int nModels = jcount(models);
    const JValue *model = NULL;
    for (int i = 0; i < nModels; i++) {
        const JValue *m = jat(models, i);
        const char *f = jstr(m, "file", "");
        const char *fb = strrchr(f, '/');
        /* V51 B-F5: the W108 both-separator companion (latent: hand-edited
         * camdat.json backslash file values) */
#ifdef _WIN32
        { const char *bs = strrchr(f, '\\'); if (bs && (!fb || bs > fb)) fb = bs; }
#endif
        if (!fb) fb = f; else fb++;
        if (!strcmp(fb, baseName)) { model = m; break; }
        if (!model) model = m;                     /* fallback: first model */
    }
    if (!model) { jfree(root); return 0; }
    cd->fogon = jbool(model, "fogon", 0);
    /* camtrack.html per-model strict booleans (consumer-defined semantics) */
    cd->nighton = jbool(model, "nighton", 0);
    cd->flashlighton = jbool(model, "flashlighton", 0);
    snprintf(cd->modelFile, sizeof(cd->modelFile), "%s", jstr(model, "file", ""));

    /* ---- v13: the v2 per-model env object (models[].env) — parsed with
     * the camtrack_v2 editor's sanitizeEnv() semantics verbatim (strict
     * booleans, per-field clamps, per-field presence). The editor writes
     * it via docToJSON -> sanitizeEnv; see camtrack_v2's export code.
     * W195 (audit BUG-1): PRESENCE is the twin's own law, not bare
     * JV_OBJ-ness — sanitizeEnv keeps the block only when at least one
     * whitelisted field validates (camtrack.html:8500
     * `return Object.keys(e).length ? e : null;`; docToJSON :8458 then
     * exports env:null for an empty/unknown-keys object). The old
     * `hasEnv = 1` on ANY JV_OBJ armed an "env":{} that the twin drops.  */
    {
        const JValue *env = jget(model, "env");
        if (env && env->type == JV_OBJ) {
            int envPresent = 0;   /* Object.keys(e).length — the twin's gate */
            const JValue *pair = jarr(env, "pair");
            /* v43 (audit E-04-1): camtrack.html sanitizeEnv is STRICT
             * length===2 (camtrack.html:8476-8477: Array.isArray(raw.pair)
             * && raw.pair.length === 2) — a 3+-element pair is DROPPED
             * (falls back to the consumer default) by the editor; the old
             * >= 2 KEPT the first two and the two sides booted different
             * env presets for the same hand-edited file. */
            if (pair && pair->count == 2 &&
                jat(pair, 0) && jat(pair, 0)->type == JV_NUM &&
                jat(pair, 1) && jat(pair, 1)->type == JV_NUM) {
                int p0 = js_toint32(jat(pair, 0)->num);
                int p1 = js_toint32(jat(pair, 1)->num);
                /* sanitizeEnv: Math.max(0, Math.min(20, v | 0)) */
                if (p0 < 0) p0 = 0;
                if (p0 > 20) p0 = 20;
                if (p1 < 0) p1 = 0;
                if (p1 > 20) p1 = 20;
                cd->envPair0 = p0;
                cd->envPair1 = p1;
                envPresent = 1;
            }
            if (jget(env, "weatherTarget") && jget(env, "weatherTarget")->type == JV_NUM) {
                int v = jint32(env, "weatherTarget", -1);
                /* V53: -1 stays -1 — "nothing authored" (no runtime
                 * D0B18 transition armed at boot; the camtrack editor's
                 * v53 sh1xEnvDefaults now exports -1 for un-authored
                 * weather, and the room's ORIGINAL recipe rides in
                 * bootWeather). The old coerce-to-0 armed a spurious
                 * transition-to-none on every env-bearing camdat. */
                if (v < -1) v = -1;
                if (v > 8) v = 8;                          /* clamp -1..8 */
                cd->envWeatherTarget = v;
                envPresent = 1;
            }
            if (jget(env, "bootWeather") && jget(env, "bootWeather")->type == JV_NUM) {
                int v = jint32(env, "bootWeather", -1);
                if (v < -1) v = -1;
                if (v > 6) v = 6;                          /* clamp -1..6 */
                cd->envBootWeather = v;
                envPresent = 1;
            }
            if (jget(env, "lensFlare") && jget(env, "lensFlare")->type == JV_NUM) {
                int v = jint32(env, "lensFlare", -1);
                if (v < 0) v = 0;
                if (v > 5) v = 5;                          /* clamp 0..5 */
                cd->envLensFlare = v;
                envPresent = 1;
            }
            /* strict booleans — jbool() returns def when not JV_BOOL;
             * a kept boolean (>= 0) counts toward the twin's presence law */
            cd->envFlashlightOn = jbool(env, "flashlightOn", -1);
            cd->envPsxWobble    = jbool(env, "psxWobble", -1);
            cd->envDither       = jbool(env, "dither", -1);
            cd->envParticles    = jbool(env, "particles", -1);
            cd->envEngine       = jbool(env, "engine", -1);
            if (cd->envFlashlightOn >= 0) envPresent = 1;
            if (cd->envPsxWobble >= 0) envPresent = 1;
            if (cd->envDither >= 0) envPresent = 1;
            if (cd->envParticles >= 0) envPresent = 1;
            if (cd->envEngine >= 0) envPresent = 1;
            /* v32.2: animsDemo — the demo-gated drivers (cutscene/event-
             * driven: carousel, elevators, stone, bin, belt, door swing,
             * waterfall, fence) play per scene. STRICT boolean; absent
             * leaves the CLI default (0). The wallpaper's special-case
             * scenes set it; the PoC CLI keeps --anims-demo precedence. */
            cd->envAnimsDemo    = jbool(env, "animsDemo", -1);
            if (cd->envAnimsDemo >= 0) envPresent = 1;
            /* the twin's whitelist also carries dayEnv/nightEnv
             * (camtrack.html:8487-8488, typeof-number only) — the C folds
             * neither value (no consumer), but PRESENCE must match the
             * twin's law or the boot report would deny an env the editor
             * exports. */
            if (jget(env, "dayEnv") &&
                jget(env, "dayEnv")->type == JV_NUM) envPresent = 1;
            if (jget(env, "nightEnv") &&
                jget(env, "nightEnv")->type == JV_NUM) envPresent = 1;
            cd->hasEnv = envPresent;
        }
    }

    /* ---- T7 (v35): models[].light — the USER PROGRAMMABLE LIGHT ----
     * (the camtrack editor's LIGHT panel: the 6-DOF authored flashlight —
     * position AND aim independent of the camera, disable-able, never
     * firing in day modes via the verbatim Spot gates). Strict types and
     * per-field presence, matching the editor's sanitizeLight whitelist:
     * every field optional; "follow" defaults to the camera anchor.
     * W195 (audit BUG-1): PRESENCE is the twin's own law, not bare
     * JV_OBJ-ness — sanitizeLight keeps the block only when at least one
     * whitelisted field validates (camtrack.html:8562
     * `return Object.keys(l).length ? l : null;`; docToJSON :8459 then
     * exports light:null for an empty/unknown-keys object). The old
     * `hasLight = 1` on ANY JV_OBJ armed a bare "light":{} — live A/B on
     * DRU0100 --vcam: g_userLightMode 2 ("CAMERA+AHEAD"), 1.06% of pixels
     * changed vs the same file without the key (the sh1_main.c:6851
     * fold sees "a light block" where the twin exports none).            */
    {
        const JValue *lt = jget(model, "light");
        if (lt && lt->type == JV_OBJ) {
            int ltPresent = 0;   /* Object.keys(l).length — the twin's gate */
            cd->lightOn = jbool(lt, "on", -1);
            if (cd->lightOn >= 0) ltPresent = 1;   /* typeof boolean */
            const char *follow = jstr(lt, "follow", "camera");
            cd->lightFollow = (follow && !strcmp(follow, "world")) ? 1 : 0;
            {   /* the twin keeps follow only for 'world'|'camera'
                 * (camtrack.html:8539) — a kept value counts for presence */
                const JValue *fw = jget(lt, "follow");
                if (fw && fw->type == JV_STR &&
                    (!strcmp(fw->str, "world") || !strcmp(fw->str, "camera")))
                    ltPresent = 1;
            }
            {   /* the twin keeps mode for 'fixed'|'rotate'|'line'
                 * (camtrack.html:8542) — the C folds only 'line' (the
                 * travel detect below), but presence is the twin's law */
                const JValue *md = jget(lt, "mode");
                if (md && md->type == JV_STR &&
                    (!strcmp(md->str, "fixed") || !strcmp(md->str, "rotate") ||
                     !strcmp(md->str, "line")))
                    ltPresent = 1;
            }
            {   /* loopMode 'loop'|'pingPong'|'once' (camtrack.html:8558)
                 * — folded only when the line arms, but present for the
                 * twin whenever the string matches */
                const JValue *lpm = jget(lt, "loopMode");
                if (lpm && lpm->type == JV_STR &&
                    (!strcmp(lpm->str, "loop") || !strcmp(lpm->str, "pingPong") ||
                     !strcmp(lpm->str, "once")))
                    ltPresent = 1;
            }
            const JValue *lp = jarr(lt, "pos");
            /* V45 (H1-F1): the twin's sanitizeLight element gate — every
             * element typeof number && isFinite (camtrack.html:8548
             * raw.pos.slice(0,3).every(x => typeof x === 'number' &&
             * isFinite(x))) — a non-finite element (JSON 1e999 ->
             * strtod inf) drops the field there; the old all-JV_NUM gate
             * kept (float)inf here. Same rule for rot/offset/start/end
             * below (the twin's same every() gate). */
            if (lp && lp->count >= 3 &&
                jat(lp, 0)->type == JV_NUM && isfinite(jat(lp, 0)->num) &&
                jat(lp, 1)->type == JV_NUM && isfinite(jat(lp, 1)->num) &&
                jat(lp, 2)->type == JV_NUM && isfinite(jat(lp, 2)->num)) {
                cd->lightPos[0] = jd2f(jat(lp, 0)->num);
                cd->lightPos[1] = jd2f(jat(lp, 1)->num);
                cd->lightPos[2] = jd2f(jat(lp, 2)->num);
                ltPresent = 1;
            }
            const JValue *lr = jarr(lt, "rot");
            if (lr && lr->count >= 3 &&
                jat(lr, 0)->type == JV_NUM && isfinite(jat(lr, 0)->num) &&
                jat(lr, 1)->type == JV_NUM && isfinite(jat(lr, 1)->num) &&
                jat(lr, 2)->type == JV_NUM && isfinite(jat(lr, 2)->num)) {
                cd->hasLightRot = 1;
                cd->lightRot[0] = jd2f(jat(lr, 0)->num);
                cd->lightRot[1] = jd2f(jat(lr, 1)->num);
                cd->lightRot[2] = jd2f(jat(lr, 2)->num);
                ltPresent = 1;
            }
            const JValue *lo = jarr(lt, "offset");
            if (lo && lo->count >= 3 &&
                jat(lo, 0)->type == JV_NUM && isfinite(jat(lo, 0)->num) &&
                jat(lo, 1)->type == JV_NUM && isfinite(jat(lo, 1)->num) &&
                jat(lo, 2)->type == JV_NUM && isfinite(jat(lo, 2)->num)) {
                cd->hasLightOffset = 1;
                cd->lightOffset[0] = jd2f(jat(lo, 0)->num);
                cd->lightOffset[1] = jd2f(jat(lo, 1)->num);
                cd->lightOffset[2] = jd2f(jat(lo, 2)->num);
                ltPresent = 1;
            }
            /* ahead: the twin keeps any finite number (clamped >= 0,
             * camtrack.html:8561) — the same JV_NUM+isfinite gate jnumfin
             * applies, so a kept value is exactly a non-default read */
            cd->lightAhead = jd2f(jnumfin(lt, "ahead", 0.0));
            if (cd->lightAhead < 0.0f) cd->lightAhead = 0.0f;
            if (jget(lt, "ahead") && jget(lt, "ahead")->type == JV_NUM &&
                isfinite(jget(lt, "ahead")->num)) ltPresent = 1;
            /* v49 (task 3): the LINE light — the camtrack editor twin's
             * travel surface (mode "line", or the start/end/speedMS>0
             * auto-detect exactly like camtrack.html:18027 (lightModeOf; the same
             * test rides lightWorldPos :18045)). The
             * camtrack lightWorldPos math (dur = len/speedMS; loop /
             * once / pingPong) is mirrored by sh_user_light_world_pos.  */
            {
                const JValue *lst = jarr(lt, "start");
                const JValue *len2 = jarr(lt, "end");
                int hasStart = (lst && lst->count >= 3 &&
                    jat(lst, 0)->type == JV_NUM && isfinite(jat(lst, 0)->num) &&
                    jat(lst, 1)->type == JV_NUM && isfinite(jat(lst, 1)->num) &&
                    jat(lst, 2)->type == JV_NUM && isfinite(jat(lst, 2)->num));
                int hasEnd = (len2 && len2->count >= 3 &&
                    jat(len2, 0)->type == JV_NUM && isfinite(jat(len2, 0)->num) &&
                    jat(len2, 1)->type == JV_NUM && isfinite(jat(len2, 1)->num) &&
                    jat(len2, 2)->type == JV_NUM && isfinite(jat(len2, 2)->num));
                double lineSpeed = jnumfin(lt, "speedMS", 0.0);
                /* the twin keeps speedMS only when finite AND > 0
                 * (camtrack.html:8556) — the same rule as the presence
                 * gate; the stored value is unchanged (the travel's own
                 * >0 test re-applies it below) */
                if (lineSpeed > 0.0) ltPresent = 1;
                /* v49-audit (A2-6 completion, task 2-A): the travel's eval
                 * floor belongs in the DOUBLE domain, BEFORE the jd2f
                 * demotion. The twin keeps a sub-float speed verbatim
                 * (sanitizeLight: finite && > 0, NO floor —
                 * camtrack.html:8556-8557), arms the travel on
                 * `+l.speedMS > 0` (lightWorldPos, camtrack.html:18045)
                 * and only THEN floors the denominator —
                 * dur = len / Math.max(1e-6, +l.speedMS)
                 * (camtrack.html:18051) — so a legal JSON double like
                 * 1e-300 arms a GLACIALLY-CRAWLING line there. The C
                 * demoted it to exactly +0.0f (jd2f's in-range cast:
                 * 1e-300 is below half the smallest denormal), and the
                 * float-domain `> 0.0f` gates then killed the line —
                 * the auto-detect gate below (the lightLineSpeedMS test)
                 * and the consumer's own test (sh1_env.c:972) — leaving
                 * the A2-6 float floor (sh1_env.c:976-977) UNREACHABLE
                 * for +0.0f: a static light at the authored pos where
                 * the twin crawls. Apply the twin's own floor HERE, in
                 * the domain the twin applies it: every speed in
                 * (0,1e-6] then evaluates dur = len/1e-6 on both sides;
                 * the presence semantics above (the double-domain test,
                 * before this line) are untouched, normal speeds > 1e-6
                 * pass through unchanged, and the "stored value is
                 * unchanged" note above is amended for exactly this
                 * (0,1e-6] class. */
                if (lineSpeed > 0.0 && lineSpeed < 1e-6) lineSpeed = 1e-6;
                cd->lightLineSpeedMS = jd2f(lineSpeed);
                if (hasStart) {
                    cd->lightLineStart[0] = jd2f(jat(lst, 0)->num);
                    cd->lightLineStart[1] = jd2f(jat(lst, 1)->num);
                    cd->lightLineStart[2] = jd2f(jat(lst, 2)->num);
                    ltPresent = 1;
                }
                if (hasEnd) {
                    cd->lightLineEnd[0] = jd2f(jat(len2, 0)->num);
                    cd->lightLineEnd[1] = jd2f(jat(len2, 1)->num);
                    cd->lightLineEnd[2] = jd2f(jat(len2, 2)->num);
                    ltPresent = 1;
                }
                const char *lm2 = jstr(lt, "mode", NULL);
                /* v49-audit (A2-1): the twin arms the travel ONLY for
                 * follow:'world' (camtrack lightModeOf :16938-16945 — any
                 * non-world follow is the legacy camera anchor; the JS
                 * carrier's camera branch never calls lightWorldPos).
                 * The ungated parse armed camera-follow lights too and
                 * the boot fold then overrode the camera anchor. */
                if (cd->lightFollow != 1) {
                    cd->lightLine = 0;
                } else if (lm2 && !strcmp(lm2, "line")) {
                    cd->lightLine = 1;
                } else if (hasStart && hasEnd && cd->lightLineSpeedMS > 0.0f) {
                    cd->lightLine = 1;    /* the camtrack auto-detect twin */
                }
                if (cd->lightLine && hasStart && hasEnd) {
                    const char *llm = jstr(lt, "loopMode", NULL);
                    if (llm && !strcmp(llm, "once")) cd->lightLineLoop = 1;
                    else if (llm && !strcmp(llm, "pingPong")) cd->lightLineLoop = 2;
                    else cd->lightLineLoop = 0;   /* loop (the twin default) */
                } else {
                    cd->lightLine = 0;    /* incomplete line data: not a line */
                }
            }
            cd->hasLight = ltPresent;
        }
    }

    const JValue *tracks = jarr(model, "tracks");
    int n = jcount(tracks);
    if (n <= 0) { jfree(root); return 0; }
    cd->tracks = (CamTrack *)calloc((size_t)n, sizeof(CamTrack));
    if (!cd->tracks) { jfree(root); return 0; } /* OOM: reject-not-crash (camdat_refuse's own :927 gate) */
    for (int i = 0; i < n; i++) {
        CamTrack t;
        if (!camdat_load_track(jat(tracks, i), &t)) continue;
        cd->tracks[cd->trackCount++] = t;
    }
    jfree(root);
    /* task 2-A (the reject-path leak): EVERY track dropped — a hostile
     * tracks[] whose every entry fails camdat_load_track (e.g.
     * [{"type":"dms"},{"type":"curve","points":[[0,1,0]]}] — an
     * unknown type; a <2-anchor curve) leaves trackCount 0 / activeTrack
     * -1, and the final `return cd->activeTrack >= 0` below hands the
     * caller a REFUSAL with cd->tracks still holding the calloc'd
     * block. The sole caller (sh1_main.c:6213-6217) returns 1 on this
     * false WITHOUT camdat_free — the block leaked (freed only by
     * the OS at exit; LeakSanitizer: "Direct leak of n*sizeof(CamTrack)
     * bytes in camdat_load :885" on the all-dropped boot). The other
     * two reject paths above (:884 n<=0, :886 OOM) predate this
     * clean — they exit before the calloc. Free the empty array here,
     * refuse-not-crash: the caller's reject branch reads nothing but
     * the false return (the :578 memset guarantees trackCount 0 on
     * entry, so this test never sees garbage), and cd->tracks == NULL
     * keeps camdat_free (free(NULL) is safe, the plain free at its own
     * head) harmless for any future caller. */
    if (cd->trackCount == 0) {
        free(cd->tracks);
        cd->tracks = NULL;
        return 0;
    }
    /* playTarget(): the first enabled track (editor: the selected one) */
    for (int i = 0; i < cd->trackCount; i++) {
        if (cd->tracks[i].enabled) { cd->activeTrack = i; break; }
    }
    if (cd->activeTrack < 0 && cd->trackCount > 0) cd->activeTrack = 0;
    return cd->activeTrack >= 0;
}

/* v50 (W70): resolve the per-track fixCam references against the BOOTED
 * GLB's SH1X.cameras.fixedAngles (the game's own fixed cameras, the
 * decomp g_MapOverlayHdr.cameraPaths tables). Called by the boot paths
 * right after the scene AND the camdat are loaded (sh1_main.c — after
 * the active-track bookkeeping, before the track pointer is taken, so
 * every track is patched in place). A
 * fixed track with a valid fixCam gets position <- eye, lookAt <- watch,
 * lookMode <- point, yaw/pitch <- the game angle, fovDeg <- the game fov
 * (53.1301, the loader's own
 * 5..140 clamp kept on the resolved value). Invalid references (no
 * cameras block on the GLB / index out of range / fixCam on a non-fixed
 * track) are WARNED and left as authored — the authored fields are the
 * portable fallback (the camtrack editor exports both: the concrete
 * camera AND the fixCam index).
 * W72: the yaw/pitch write IS the aim. The fixed-type evaluator is
 * yaw/pitch-only (camtrack_eval's fixed branch never reads lookMode/
 * lookAt — sh1_camera.c; the JS twin's evalTrack is identical), so the
 * lookAt/lookMode writes alone never move the camera's aim (the W70
 * gap: a resolved track sat at the game EYE with the AUTHORED aim).
 * The euler written below reproduces the float three.js lookAt form —
 * the fixed evaluator's own aim (V51 C-F1: the --cam/--fixcam CLI now
 * boots the ENGINE chain, clk_engine_lookat_quat) — at the quaternion
 * level (verified on the corpus cameras; the degenerate eye==watch
 * resolves to the identity via the (eye - watch) atan2 argument form
 * — see the note at the write).                                       */
static void camdat_resolve_fixcams(Camdat *cd, const Sh1x *sx) {
    if (!cd || !cd->tracks) return;
    for (int i = 0; i < cd->trackCount; i++) {
        CamTrack *t = &cd->tracks[i];
        if (t->fixCam < 0) continue;
        if (!sx || !sx->hasCameras) {
            LOG_WARN("camdat track %d '%s': fixCam %d ignored — "
                    "the booted GLB has no SH1X.cameras block (authored "
                    "fields stand)\n", i, t->name, t->fixCam);
            t->fixCam = -1;
            continue;
        }
        if (t->type != TRK_FIXED) {
            LOG_WARN("camdat track %d '%s': fixCam %d ignored — "
                    "fixCam is a FIXED-track reference (this track is %s; "
                    "authored fields stand)\n", i, t->name, t->fixCam,
                    camtrack_type_name(t->type));
            t->fixCam = -1;
            continue;
        }
        if (t->fixCam >= sx->camFixCount) {
            /* W86-d: "room camera(s)" (was "fixed camera(s)") — the W79
             * split carries the chase previews in the same concatenated
             * list, so the count is the whole room's camera list, not
             * just its true fixed angles. */
            LOG_WARN("camdat track %d '%s': fixCam %d out of range — "
                    "the GLB has %d room camera(s) (authored fields "
                    "stand)\n", i, t->name, t->fixCam, sx->camFixCount);
            t->fixCam = -1;
            continue;
        }
        const Sh1xCam *fc = &sx->camFixed[t->fixCam];
        t->position = (v3){fc->eye[0], fc->eye[1], fc->eye[2]};
        t->lookAt = (v3){fc->watch[0], fc->watch[1], fc->watch[2]};
        t->lookMode = LOOK_POINT;   /* forward compatibility: the
                                     * fixed evaluator consumes the
                                     * euler below, not the lookAt
                                     * (see the W72 note above) */
        {
            /* W72: the game ANGLE — the atan2 arguments below are
             * written in the (eye - watch) form: mathematically the same
             * as atan2(-dx,-dz), but the degenerate eye==watch case
             * resolves to atan2(+0,+0) = 0 (the identity, matching
             * the float lookAt's -Z fallback, removed V51 C-F1) instead
             * of atan2(-0,-0)
             * = -pi (a 180-degree flip). pitch =
             * atan2(dy,hypot(dx,dz)); exactly-vertical aims match in
             * direction (the roll differs from three.js's perturbation
             * fallback) — neither case occurs in the corpus
             * (0/120). The same convention as the editor's makeTrack
             * center default and the JS twin's addGameCamTrack. */
            float gdx = fc->watch[0] - fc->eye[0];
            float gdy = fc->watch[1] - fc->eye[1];
            float gdz = fc->watch[2] - fc->eye[2];
            t->yawDeg = atan2f(fc->eye[0] - fc->watch[0],
                               fc->eye[2] - fc->watch[2]) *
                        (180.0f / (float)M_PI);
            t->pitchDeg = atan2f(gdy, sqrtf(gdx * gdx + gdz * gdz)) *
                          (180.0f / (float)M_PI);
        }
        t->fovDeg = fc->fovDeg;
        if (t->fovDeg < 5) t->fovDeg = 5;        /* the loader clamp kept */
        if (t->fovDeg > 140) t->fovDeg = 140;
        LOG_INFO("camdat track %d '%s': fixCam %d <- game camera (zone %d, "
               "eye %.2f,%.2f,%.2f fov %.4f)%s\n", i, t->name, t->fixCam,
               fc->zone, fc->eye[0], fc->eye[1], fc->eye[2], t->fovDeg,
               /* W86-d: the preview class rides the resolve line too —
                * a track authored from a zone-camera PREVIEW (the
                * camtrack panel names them "(moving preview)") resolves
                * at playback to the same representative spot; say so
                * (print-only; the resolved camera is unchanged). */
               fc->isFixAng ? "" : " [MOVING-camera preview]");
    }
}

/* W114-AU1 (demanded again): the WRONG-WORLD REFUSAL. An auto-discovered
 * camdat whose model is NOT the booted GLB is refused ENTIRELY — never fly
 * a camera track authored for another world. The engine's own camera law:
 * the camera data belongs to the BOOTED map overlay — vcInitCamera hands
 * the camera system the room's OWN table (vcInitVCSystem(map_overlay_ptr->
 * cameraPaths), decomp src/bodyprog/view/vc_util.c:25) and every map header
 * embeds its own per-map table (`.cameraPaths = { #include "camera_paths.h"
 * }`, decomp src/maps/map7_s01/header.c:189-190 — the 43-table census,
 * tools/gen_camera_table.py); there is NO engine path that flies another
 * room's camera data in this room, so the PoC must not fly the
 * auto-discovered camdat's mismatched track either (the trap: the track's
 * authored-world coordinates point at empty space around the booted room —
 * the black-void frame).
 * The refusal REPLACES the loaded wrong-world camdat IN PLACE with ONE
 * synthetic FIXED track holding the caller's best-effort fallback view, so
 * EVERY consumer of the ACTIVE track (camdat_resolve_fixcams' per-track
 * fixCam, the W89-f lensFlare tier, the v31 weatherTarget, the --vcam
 * Harry boot pose, the playback evaluator, the --cam-dump audit) reads the
 * placeholder — never the other world's authored data — and the
 * model-level blocks (the v2 env object, the legacy fogon/nighton/
 * flashlighton flags, the T7 light) are refused to their absent
 * sentinels. cd->modelFile is KEPT for the caller's refusal report (the
 * report names what was refused).
 * W195 (audit BUG-3): the old implementation CALLOC'd the placeholder and
 * returned EARLY on failure — an OOM at that ~1.1 KB calloc left the
 * WRONG-WORLD camdat fully loaded (the tracks flyable, the env/light
 * blocks armed), silently contradicting the contract above: the boot
 * log still printed the REFUSED warnings (the caller prints them
 * regardless) while the wrong-world track flew. The replacement is now
 * IN PLACE and ALLOCATION-FREE, so the refusal can no longer fail at
 * all: camdat_refuse is only ever called after a SUCCESSFUL camdat_load
 * (sh1_main.c:6208; the loader's own OOM path :793-794 rejects the file
 * instead), so cd->tracks is always a live >=1-track array here — wipe
 * it and rewrite slot 0 as the placeholder. (The audit's suggested
 * free+NULL/trackCount=0/activeTrack=-1 variant would CRASH the OOM
 * boot instead: sh1_main.c:6281 takes &cd.tracks[cd.activeTrack]
 * unconditionally and :7058/:7061 hand the pointer to the playback /
 * snow_init, whose snow_ground_build dereferences trk->type at
 * sh1_snow.c:249 — a NULL array with activeTrack -1 segfaults. In-place
 * keeps the boot alive with the placeholder, exactly like the success
 * path, and still guarantees no wrong-world byte survives.)           */
static void camdat_refuse(Camdat *cd, v3 eye, v3 target, float fovDeg) {
    if (!cd->tracks || cd->trackCount < 1)
        return;   /* unreachable per the caller (see above) — nothing
                   * wrong-world can be loaded in this state            */
    memset(cd->tracks, 0,
           sizeof(CamTrack) * (size_t)cd->trackCount);   /* the wrong-world tracks */
    cd->trackCount = 1;
    cd->activeTrack = 0;
    CamTrack *t = &cd->tracks[0];
    t->type = TRK_FIXED;
    t->enabled = 1;
    t->lookMode = LOOK_POINT;     /* the resolve path's own write (forward-
                                   * compat twin; the fixed evaluator below
                                   * consumes the euler, not the lookAt)   */
    t->position = eye;
    t->lookAt = target;
    /* the fixed evaluator is yaw/pitch-only (camtrack_eval's fixed branch,
     * sh1_camera.c — the W72 note at camdat_resolve_fixcams above), so the
     * euler IS the aim: the same (eye - watch) atan2 convention the
     * resolve path writes for a resolved fixCam.                         */
    {
        float gdx = target.x - eye.x, gdy = target.y - eye.y, gdz = target.z - eye.z;
        t->yawDeg = atan2f(eye.x - target.x, eye.z - target.z) *
                    (180.0f / (float)M_PI);
        t->pitchDeg = atan2f(gdy, sqrtf(gdx * gdx + gdz * gdz)) *
                      (180.0f / (float)M_PI);
    }
    t->fovDeg = fovDeg;
    if (t->fovDeg < 5) t->fovDeg = 5;          /* the loader clamp kept */
    if (t->fovDeg > 140) t->fovDeg = 140;
    t->loopMode = LOOP_ONCE;
    t->fixCam = -1;         /* no game-camera reference (the tier sees absent) */
    t->weatherTarget = -1;  /* no wrong-world weather transition (the v31 tier) */
    t->lensFlare = -1;      /* no wrong-world per-track flare (the W89-f tier)  */
    snprintf(t->name, sizeof(t->name), "REFUSED (wrong-world camdat)");
    /* the model-level blocks -> their absent sentinels (the loader's own
     * boot values, camdat_load's init half) — the wrong world's env/light
     * never folds anywhere                                                   */
    cd->fogon = 0; cd->nighton = 0; cd->flashlighton = 0;
    cd->hasEnv = 0;
    cd->envPair0 = cd->envPair1 = -1;
    cd->envWeatherTarget = -1;
    cd->envBootWeather = -1;
    cd->envLensFlare = -1;
    cd->envFlashlightOn = -1;
    cd->envPsxWobble = -1;
    cd->envDither = -1;
    cd->envParticles = -1;
    cd->envEngine = -1;
    cd->envAnimsDemo = -1;
    cd->hasLight = 0;
    cd->lightOn = -1;
    cd->lightFollow = 0;
    cd->hasLightRot = 0;
    cd->hasLightOffset = 0;
    cd->lightAhead = 0.0f;
    cd->lightLine = 0;
    cd->lightLineSpeedMS = 0.0f;
    cd->lightLineLoop = 0;
}

static void camdat_free(Camdat *cd) {
    free(cd->tracks);
    memset(cd, 0, sizeof(*cd));
}

