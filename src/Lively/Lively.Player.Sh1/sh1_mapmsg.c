/* ==================================================================== */
/* sh1_mapmsg.c — W99: the Silent Hill 1 MAP-MESSAGE state machine       */
/* ==================================================================== */
/*
 * GROUND TRUTH (the game's own code, compiles 1:1 — every law below
 * cites the decompilation file:line it came from):
 *
 *   silent-hill-decomp/src/bodyprog/text/map_msg.c    (Gfx_MapMsg_Draw)
 *   silent-hill-decomp/src/bodyprog/text/text_draw.c (the control-code
 *        walk of Gfx_MapMsg_StringDraw + Gfx_StringPositionSet's law)
 *   silent-hill-decomp/include/bodyprog/text/map_msg.h (the constants)
 *   silent-hill-decomp/include/bodyprog/text/text_draw.h (the codes)
 *
 * WHAT THIS PORTS (the plain-message path — the cutscene drivers'
 * Event_DisplayMapMsg(false, MAP_MSG(n), ...) form; the selection
 * dialog path (~S2/~S3 menus) is out of scope: no controller):
 *
 *  THE FIRST-CALL INIT (map_msg.c:81-138, the isMsgStringSet==false
 *  case): mapMsgTimer = NO_VALUE; maxIdx = NO_VALUE; audioType = None;
 *  rolloutState = 0; displayLength = 0; displayLengthInc =
 *  ROLLOUT_ADVANCE = 2 (NTSC, map_msg.c:46-47); returns
 *  MapMsgState_Finish (= NO_VALUE = -1, map_msg.h:57) — which
 *  Event_DisplayMapMsg treats as <= Idle: NO state advance on the
 *  boot tick (events_util.c:185-193).
 *
 *  THE PER-TICK TRUE CASE (map_msg.c:81-268):
 *    displayLength += 2, clamped to MAP_MESSAGE_DISPLAY_ALL_LENGTH=400
 *    (map_msg.h:8-10); if (audioType != None && mapMsgTimer > 0)
 *    mapMsgTimer -= g_DeltaTimeRaw, clamped >= 0 (map_msg.c:155-160);
 *    the StringDraw walk (text_draw.c:224-331) — '~' control codes:
 *      ~J<n>(<sec>)  MAP_MSG_CODE_JUMP arms g_SysWork.mapMsgTimer =
 *                    Q12(sec) and g_MapMsg_AudioType = n+1 — ONLY while
 *                    mapMsgTimer == NO_VALUE (text_draw.c:802-841 — the
 *                    decimal parse of the parenthesized seconds, value
 *                    -= '0' - digit, Q12 at the decimal count);
 *      ~E            END — returnCode NO_VALUE, line walk stops
 *                    (text_draw.c:878-880);
 *      '\0'          Terminate (text_draw.c:887-889);
 *      ~N            newline (posY += 16, text_draw.c:312-315);
 *      ~D            display-all (displayLength = 400, :867);
 *      ~C<n>         color switch (STRING_COLORS[n], :866);
 *      ~M/~T         align modes (visual only, handled by the glyph
 *                    module's caller);
 *    every drawn glyph consumes 1 of displayLength; spaces/'_'/'\t' do
 *    NOT consume (text_draw.c:241-258). The walk reaching ~E or '\0'
 *    with the budget still >= the glyph count = the rollout complete;
 *    SelectionUpdate then reports menuSelection == NO_VALUE (the ~E form)
 *    or Terminate (the '\0' form, = 1) — EITHER sets rolloutState =
 *    NO_VALUE on the NEXT tick's curRolloutState read (map_msg.c:249-268
 *    `menuSelection != None && < YesOrNo` -> rolloutState = NO_VALUE).
 *
 *  THE END (map_msg.c:163-184, the curRolloutState == NO_VALUE branch,
 *  curMenuSelection == NO_VALUE == maxIdx): the FINISH fires when
 *    (audioType != None && mapMsgTimer == Q12(0.0f)) — the ~J timer
 *    counted down to zero (an audio-typed message: ~J0 sets type 1 —
 *    the UNSKIPPABLE bit (map_msg.h:5) gates the input path OFF, so the
 *    TIMER is the cutscene's end, not the user).
 *  FINISH: isMsgStringSet = false, displayLength = 0, return
 *  selectedEntryIdx + 1 = 1 (map_msg.c:268-277) — the ONLY return > Idle
 *  for a plain message: Event_DisplayMapMsg then advances the driver's
 *  state step (events_util.c:193-196). Note the one-tick lag: the FINISH
 *  branch reads the ROLLOUT state set by the PREVIOUS tick's walk.
 *
 *  THE DRAW (map_msg.c:150-153 + text_draw.c): the driver messages draw
 *  WHITE (Gfx_StringColorSet(StringColorId_White)=7, map_msg.c:151) at
 *  Gfx_StringPositionSet(SCREEN_WIDTH/8, (SCREEN_HEIGHT/3)*2) = (40,160)
 *  (map_msg.c:149 — top-left pixels of the 320x224 raster, the glyph
 *  module's documented position law), '\n'/~N lines pitch 16px down
 *  (text_draw.c:312-315), glyphs via the FONT16 atlas (sh1_glyph.c —
 *  the text_draw.c:224-331 default branch port).
 *
 * WHAT IS DELIBERATELY NOT PORTED (documented divergences):
 *  - the ~S selection menus + cancel/enter input paths (no controller);
 *  - the NTSCJ width/JP glyph system (the corpus is VER_USA);
 *  - the XA voice-stream branch (BgmStatusFlag_VoiceDialog + Sd_Audio*
 *    streaming — map_msg.c:100-118): the cutscene drivers' ~J0 form is
 *    the no-voice path; the mapMsgTimer law is identical either way;
 *  - Gfx_MapMsg_WidthsCompute's multi-line layout table (the ~N walk
 *    here re-derives the line split from the same '\n'/'~N' boundaries
 *    the engine's parser consumes — same lines, same order).
 * ==================================================================== */

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#include "sh1_glyph.h"

/* ---- the verbatim constants ---------------------------------------- */
#define MAPMSG_NO_VALUE              (-1)      /* NO_VALUE (shared.h)      */
#define MAPMSG_DISPLAY_ALL_LENGTH   400       /* map_msg.h:8 (NTSC)      */
#define MAPMSG_ROLLOUT_ADVANCE      2         /* map_msg.c:46 (NTSC)     */
#define MAPMSG_COLOR_WHITE          7         /* StringColorId_White     */
#define MAPMSG_POS_X                40        /* SCREEN_WIDTH/8          */
#define MAPMSG_POS_Y                160       /* (SCREEN_HEIGHT/3)*2     */
#define MAPMSG_LINE_PITCH           16        /* text_draw.c:312-315     */
#define MAPMSG_LINE_MAX             96       /* a message line's cap    */
/* V47 (W10-E F-N5): the engine's line cap is 9, not 8 — the draw walk
 * 'for (lineIdx = 0; lineIdx < FONT_12X16_LINE_COUNT_MAX;)' with
 * FONT_12X16_LINE_COUNT_MAX 9 (text_draw.h:30, NTSC). An 8-line cap
 * silently dropped a 9th line.                                       */
#define MAPMSG_MAX_LINES            9        /* FONT_12X16_LINE_COUNT_MAX */
#define MAPMSG_Q12(x)               ((int32_t)((x) * 4096.0 + 0.5))

/* the message instance state (the engine's statics, per active draw) */
typedef struct Sh1MapMsg {
    const char *text;        /* the raw string (control codes embedded)  */
    int32_t     timerQ12;    /* g_SysWork.mapMsgTimer (NO_VALUE = -1)   */
    int         audioType;   /* g_MapMsg_AudioType (0 = None)           */
    int         displayLength; /* the rollout glyph budget              */
    int         rolloutDone;  /* the prior tick's walk completed        */
    int         active;       /* isMsgStringSet                          */
    int         finished;     /* the FINISH latch                        */
} Sh1MapMsg;

/* the module's current message (one at a time — the engine's own
 * Gfx_MapMsg_Draw is a singleton over its statics) */
static Sh1MapMsg *g_mapMsg = NULL;

/* ---- the control-code walk (text_draw.c:224-331, the timing half) ----
 * Returns the glyph count the string's rollout must cover (the budget
 * consumed by one full walk), arms the ~J timer once, and splits the
 * string into NUL-terminated draw lines ('\n' / ~N boundaries — the
 * same split text_draw's walk makes, text_draw.c:312-315 + :878-882).
 *
 * linebuf/linemax: the caller's storage for the SPLIT, PLAIN lines
 * (control codes stripped, '_' preserved — the glyph module maps '_'
 * to the 6px space, text_draw.c:241-243); each line's leading '\t's
 * are dropped (text_draw.c:224-226: '\t' advances str with NO pen move
 * and NO budget consume). Returns the number of lines (>= 1).        */
static int mapmsg_walk(Sh1MapMsg *m, char linebuf[][MAPMSG_LINE_MAX],
                       int linemax, int *glyphCountOut, int *colorIdOut)
{
    int nlines = 0, glyphs = 0, color = MAPMSG_COLOR_WHITE;
    char *out = linebuf[0];
    size_t cap = MAPMSG_LINE_MAX - 1;
    linebuf[0][0] = 0;

    const char *s = m->text;
    while (*s) {
        unsigned char c = (unsigned char)*s;
        if (c == '\t' || c == ' ') {          /* no pen move, no consume  */
            s++;                              /* (text_draw.c:224-227,     */
            continue;                          /*  246-249; ' ' the same)  */
        }
        if (c == '_') {                        /* the message space: the    */
            if ((size_t)(out - linebuf[nlines]) < cap) *out++ = '_';
            s++;                              /* glyph module advances the */
            continue;                          /* pen 6px, NO budget       */
                                             /* consume (text_draw.c:      */
                                             /* 241-243 — posX += 6 only) */
        }
        if (c == '\n') {                      /* posY += 16 (text_draw.c:  */
            if (nlines + 1 < linemax) {        /*  312-315); the line walk  */
                *out = 0;                     /*  restarts at the next     */
                nlines++;                     /*  line (glyphIdx = 21 ->   */
                out = linebuf[nlines];        /*  new line, :878-882)      */
                *out = 0;
            } else {
                goto done;   /* the 9-line cap: the engine's walk ends  */
            }                /* (lineIdx == FONT_12X16_LINE_COUNT_MAX)  */
            s++;
            continue;
        }
        if (c == '~') {                       /* MAP_MSG_CODE_MARKER       */
            unsigned char code = (unsigned char)s[1];
            if (!code) break;                  /* truncated string: stop   */
            int arg = (s[2] >= '0' && s[2] <= '9') ? s[2] - '0' : 0;
            switch (code) {
            case 'J': {                       /* JUMP: arm the timer once  */
                s += 3;                        /* -> the '(' (text_draw.c:  */
                if (*s == '(') s++;            /* 802-841's str+=2 from the */
                                             /*  arg digit = past the '('  */
                if (m->timerQ12 == MAPMSG_NO_VALUE) {
                    int32_t value = 0, decimals = 0, hasDec = 0;
                    unsigned char d = (unsigned char)*s;
                    while (d && d != ')') {
                        if (d == '.') { hasDec = 1; }
                        else {
                            if (hasDec) decimals++;
                            value = value * 10;
                            value -= (int)(('0' - d));  /* value -= '0'-digit */
                        }
                        s++; d = (unsigned char)*s;
                    }
                    int32_t t = MAPMSG_Q12((double)value);
                    for (int i = 0; i < decimals; i++) t /= 10;
                    m->timerQ12 = t;
                    m->audioType = arg + 1;   /* g_MapMsg_AudioType = arg+1 */
                } else {                       /* already armed: skip the   */
                    while (*s && *s != ')' && *s != ' ' && *s != '\t') s++;
                    if (*s == ')') s++;
                }
                if (*s == ')') s++;
                break;
            }
            case 'E':                          /* END: the walk stops here  */
                s += 2; goto done;
            case 'N': {                        /* the ~N newline (text_draw */
                if (nlines + 1 < linemax) {    /* .c:878-882: glyphIdx=21, */
                    *out = 0;                 /*  posY += 16)              */
                    nlines++; out = linebuf[nlines]; *out = 0;
                } else {
                    goto done;   /* the 9-line cap: the walk ends here    */
                }
                s += 3;
                break;
            }
            case 'D':                          /* display-all: budget to 400 */
                m->displayLength = MAPMSG_DISPLAY_ALL_LENGTH;
                s += 3;
                break;
            case 'C':                          /* color switch (id 0..7)    */
                if (s[2] >= '0' && s[2] <= '7') color = s[2] - '0';
                s += 3;
                break;
            case 'M': case 'T':                /* align codes: visual only  */
                s += 3;
                break;
            default:                           /* unknown code: skip 3     */
                s += 3;
                break;
            }
            continue;
        }
        /* a drawn glyph: consumes 1 budget (text_draw.c:883-890).
         * V47 (W10-E F-N4): NO hard glyph-count wrap on the NTSC path —
         * the 21-glyph wrap the old comment cited (text_draw.c:1609)
         * lives in Gfx_StringDraw_JP inside #if VERSION_REGION_IS(NTSCJ)
         * (text_draw.c:1196+, the wrap at :1625). The NTSC
         * Gfx_MapMsg_StringDraw advances a line ONLY at ~N (text_draw
         * .c:788-810) / '\n', with the 9-line cap; a long line simply
         * runs wide (msg 15 renders ONE centered line in the engine,
         * not the 2-line split the JPN wrap made).                        */
        glyphs++;
        if ((size_t)(out - linebuf[nlines]) < cap) *out++ = (char)c;
        s++;
    }
done:
    *out = 0;
    if (glyphCountOut) *glyphCountOut = glyphs;
    if (colorIdOut)    *colorIdOut = color;
    return nlines + 1;
}

/* ---- the public API --------------------------------------------------- */

/** The first-call init (map_msg.c:81-138): starts a message draw. The
 *  engine's caller (Event_DisplayMapMsg) invokes Gfx_MapMsg_Draw once
 *  per game tick; the FIRST call only initializes and returns Finish
 *  (= -1, no state advance), the walk begins on the SECOND tick. The
 *  PoC mirrors the two-tick lead by starting the message one tick
 *  BEFORE its first tick advance (the driver calls start() on the
 *  state-entry tick, tick() from the next tick on).                  */
void sh1_mapmsg_start(Sh1MapMsg *m, const char *text)
{
    memset(m, 0, sizeof(*m));
    m->text = text;
    m->timerQ12 = MAPMSG_NO_VALUE;
    m->audioType = 0;
    m->displayLength = 0;
    m->rolloutDone = 0;
    m->active = 1;
    m->finished = 0;
    g_mapMsg = m;
}

/** One game tick of the true case (map_msg.c:140-268). Returns 1 on
 *  the tick the message FINISHES (the engine's > Idle return that
 *  advances the driver's state step), else 0. dt = the game delta
 *  (seconds; 1/30 in lockstep) — g_DeltaTimeRaw's role in the timer
 *  countdown (map_msg.c:155-160).                                           */
int sh1_mapmsg_tick(Sh1MapMsg *m, double dt)
{
    if (!m->active) return 0;
    if (m->finished) return 1;               /* the latch (one-shot)      */

    /* displayLength += displayLengthInc, clamped (map_msg.c:151-157) */
    m->displayLength += MAPMSG_ROLLOUT_ADVANCE;
    if (m->displayLength > MAPMSG_DISPLAY_ALL_LENGTH)
        m->displayLength = MAPMSG_DISPLAY_ALL_LENGTH;

    /* the timer countdown — only from the tick AFTER the ~J parse armed
     * it (the engine's order: the countdown check reads the audioType
     * the PREVIOUS tick's walk set; map_msg.c:155-160)               */
    if (m->audioType != 0 && m->timerQ12 > 0 && dt > 0.0) {
        m->timerQ12 -= (int32_t)(dt * 4096.0);
        if (m->timerQ12 < 0) m->timerQ12 = 0;
    }

    /* the walk: one shared re-parse per tick (the engine's StringDraw is
     * per-tick too — it re-reads the string every call)               */
    char lines[MAPMSG_MAX_LINES][MAPMSG_LINE_MAX];
    int glyphs = 0, color = MAPMSG_COLOR_WHITE;
    int nlines = mapmsg_walk(m, lines, MAPMSG_MAX_LINES, &glyphs, &color);

    /* the rollout completion (menuSelection != None && < YesOrNo ->
     * rolloutState = NO_VALUE, map_msg.c:262-267) — latched one tick
     * late exactly like the engine's NEXT-tick curRolloutState read.
     * V47 (W10-E F-N6): the latch needs budget STRICTLY GREATER than
     * the glyph count — the engine's walk early-returns when
     * displayLength <= 0 AFTER drawing a glyph (text_draw.c:964-975),
     * so the ~E/'\0' returnCode (-> rolloutState = NO_VALUE) fires only
     * when the budget survives the LAST glyph with a unit to spare.
     * The old >= form latched one budget unit (1/15 s) early.           */
    if (m->displayLength > glyphs) m->rolloutDone = 1;
    (void)nlines; (void)color;

    /* the FINISH (map_msg.c:163-184): rolloutState == NO_VALUE (set by
     * the PREVIOUS tick — the latch above), maxIdx == NO_VALUE == the
     * selection, and the ~J timer counted down to zero                */
    if (m->rolloutDone && m->audioType != 0 && m->timerQ12 <= 0) {
        m->finished = 1;                       /* FINISH_MAP_MSG          */
        m->active = 0;                         /* isMsgStringSet = false  */
        m->displayLength = 0;
        return 1;                              /* selectedEntryIdx + 1 = 1 */
    }
    return 0;                                  /* MapMsgState_Idle (0)     */
}

/** The draw (map_msg.c:146-153 + the glyph module): WHITE at (40,160),
 *  line pitch 16, per-line rollout budgets (the engine's single walk
 *  consumes the budget across the lines in order — spaces/'_' do not
 *  consume). Called by the UI layer (sh1_cutscene_ui_draw) AFTER the
 *  border + fade (the engine's own layering, text_draw.c:1154's note).
 *  Takes the raw raster pointer (w, h, rgb) — the glyph module's own
 *  bind API — so this TU stays free of the Frame type (defined later
 *  in the unity order, sh1_raster.c:8).                            */
void sh1_mapmsg_draw_fb(int w, int h, unsigned char *rgb)
{
    Sh1MapMsg *m = g_mapMsg;
    if (!m || !m->active || !m->text) return;
    char lines[MAPMSG_MAX_LINES][MAPMSG_LINE_MAX];
    int glyphs = 0, color = MAPMSG_COLOR_WHITE;
    /* W99-PR391 / V47 W10-E F-N1: the walk's RETURN is the loop bound —
     * rows >= nlines are UNINITIALIZED stack (the old `lines[i][0]` scan
     * read garbage rows as glyph lines: two identical solo runs differed
     * by 1020 px, and a garbage row could reach the glyph walk — the CI
     * segfault class; it also stopped at the first legitimately-EMPTY
     * row, hiding every line after it). Rows < nlines are all initialized
     * (an empty row draws nothing, the budget passes through). */
    int nlines = mapmsg_walk(m, lines, MAPMSG_MAX_LINES,
                             &glyphs, &color);
    sh1_glyph_target_set(w, h, rgb);   /* bind the glyph raster        */
    /* V47 (W10-E F-N3): the engine's POSITION LAW. The (40,160) the
     * driver passes (Gfx_StringPositionSet(SCREEN_WIDTH/8,
     * (SCREEN_HEIGHT/3)*2), map_msg.c:143) is OVERWRITTEN before any
     * glyph is drawn (text_draw.c): the default map-message position
     * (positionIdx 1, armed by Gfx_MapMsg_Reset — no ~L code exists in
     * any shipped map_msgs row) is
     *   vy = 76 - ((lineCount - 1) * 16)      (text_draw.c:719-721)
     * i.e. BOTTOM-ANCHORED at center-relative y=76 (screen 112+76=188,
     * the block stacking UP as lines are added), and
     *   vx = -(longestLineWidth >> 1)          (text_draw.c:745-748)
     * i.e. HORIZONTALLY CENTERED on the longest walked line's width
     * (the g_MapMsg_Widths accumulation: widths[] per glyph + 6 per
     * '_', text_draw.c:270-276 + :241-243). The old fixed (40,160)
     * top-left form put msg 15's y 28 px high and msg 16's x at 40 vs
     * the engine's ~105.                                                 */
    int longestW = 0;
    for (int i = 0; i < nlines; i++) {
        int wpx = 0;
        for (const char *p = lines[i]; *p; p++)
            wpx += sh1_glyph_char_advance((unsigned char)*p);
        if (wpx > longestW) longestW = wpx;
    }
    const int posX = 160 - (longestW >> 1);
    const int posY = 188 - (nlines - 1) * MAPMSG_LINE_PITCH;
    int budget = m->displayLength;
    for (int i = 0; i < nlines; i++) {
        /* this line's own budget-consuming glyph count — '_' is the 6px
         * space: pen advance but NO consume (text_draw.c:241-243)     */
        int lineGlyphs = 0;
        for (const char *p = lines[i]; *p; p++)
            if (*p != ' ' && *p != '\t' && *p != '_') lineGlyphs++;
        int draw = budget < 0 ? 0 : budget;
        if (lineGlyphs > 0 && draw > 0)
            sh1_glyph_string_draw(lines[i], draw, color,
                                  posX,
                                  posY + i * MAPMSG_LINE_PITCH, 0);
        budget -= lineGlyphs;
        if (budget < 0 && draw <= 0) break;
    }
}

/** Stop displaying (a disarm / a cutscene switch clears the singleton). */
void sh1_mapmsg_clear(void) { g_mapMsg = NULL; }

int  sh1_mapmsg_active(void) { return g_mapMsg && g_mapMsg->active; }
