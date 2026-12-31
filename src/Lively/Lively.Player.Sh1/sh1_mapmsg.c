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
 *  THE FIRST-CALL INIT (map_msg.c:81-120, the isMsgStringSet==false
 *  case): mapMsgTimer = NO_VALUE; maxIdx = NO_VALUE; audioType = None;
 *  rolloutState = 0; displayLength = 0; displayLengthInc =
 *  ROLLOUT_ADVANCE = 2 (NTSC, map_msg.c:46-47); returns
 *  MapMsgState_Finish (= NO_VALUE = -1, map_msg.h:58) — which
 *  Event_DisplayMapMsg treats as <= Idle: NO state advance on the
 *  boot tick (events_util.c:185-193).
 *
 *  THE PER-TICK TRUE CASE (map_msg.c:122-301):
 *    displayLength += 2, clamped to MAP_MESSAGE_DISPLAY_ALL_LENGTH=400
 *    (map_msg.h:8-10); if (audioType != None && mapMsgTimer > 0)
 *    mapMsgTimer -= g_DeltaTimeRaw, clamped >= 0 (map_msg.c:159-163);
 *    the StringDraw walk (text_draw.c:735-961) — '~' control codes:
 *      ~J<n>(<sec>)  MAP_MSG_CODE_JUMP arms g_SysWork.mapMsgTimer =
 *                    Q12(sec) and g_MapMsg_AudioType = n+1 — ONLY while
 *                    mapMsgTimer == NO_VALUE (text_draw.c:802-841 — the
 *                    decimal parse of the parenthesized seconds, value
 *                    -= '0' - digit, Q12 at the decimal count);
 *      ~E            END — returnCode NO_VALUE, line walk stops
 *                    (text_draw.c:870-873);
 *      '\0'          Terminate (text_draw.c:889-892);
 *      ~N            newline (glyphPosY += 16, the walk's ~N case,
 *                    text_draw.c:772-794 — :793 the pitch law);
 *      ~L<n>         MAP_MSG_CODE_LINE_POSITION — positionIdx = n
 *                    (text_draw.c:539-541 widths / :763-765 draw — the
 *                    anchor switch at :697-718; 4 = the riddle rows);
 *      ~D            display-all (displayLength = 400, :866-868);
 *      ~C<n>         color switch (STRING_COLORS[n], :861-863 — the
 *                    W103-C mid-walk PEN switch, W103-C re-cited);
 *      ~M/~T         align modes — NOT PORTED (W103-C REAL-BUT-
 *                    UNFIXED: no shipped driver row carries either;
 *                    the MAP corpus's 8 ~M rows are never rendered by
 *                    a PoC path — see the walk's own case comment);
 *    every drawn glyph consumes 1 of displayLength; spaces/'_'/'\t' do
 *    NOT consume (text_draw.c:752-761 + :896). The walk reaching ~E or '\0'
 *    with the budget STRICTLY GREATER than the glyph count = the rollout
 *    complete — after each drawn glyph the walk early-returns when
 *    displayLength <= 0 (text_draw.c:951-958), so at budget == glyph count
 *    the walk returns None mid-string and map_msg.c:297 never latches;
 *    SelectionUpdate then reports menuSelection == NO_VALUE (the ~E form)
 *    or Terminate (the '\0' form, = 1) — EITHER sets rolloutState =
 *    NO_VALUE on the NEXT tick's curRolloutState read (map_msg.c:294-300
 *    `menuSelection != None && < YesOrNo` -> rolloutState = NO_VALUE).
 *
 *  THE END (map_msg.c:165-285, the curRolloutState == NO_VALUE branch,
 *  curMenuSelection == NO_VALUE == maxIdx): the FINISH fires when
 *    (audioType != None && mapMsgTimer == Q12(0.0f)) — the ~J timer
 *    counted down to zero (an audio-typed message: ~J0 sets type 1 —
 *    the UNSKIPPABLE bit (map_msg.h:4) gates the input path OFF, so the
 *    TIMER is the cutscene's end, not the user).
 *  FINISH: isMsgStringSet = false, displayLength = 0, return
 *  selectedEntryIdx + 1 = 1 (map_msg.c:303-317) — the ONLY return > Idle
 *  for a plain message: Event_DisplayMapMsg then advances the driver's
 *  state step (events_util.c:195-198). Note the one-tick lag: the FINISH
 *  branch reads the ROLLOUT state set by the PREVIOUS tick's walk.
 *
 *  THE DRAW (map_msg.c:141-144+295 + text_draw.c): the driver messages draw
 *  WHITE (Gfx_StringColorSet(StringColorId_White)=7, map_msg.c:141) at
 *  Gfx_MapMsg_StringDraw's (40,160) base (Gfx_StringPositionSet(
 *  SCREEN_WIDTH/8, (SCREEN_HEIGHT/3)*2), map_msg.c:144 — top-left pixels
 *  of the 320x224 raster, the glyph module's documented position law)
 *  — a base that is OVERWRITTEN before any glyph is drawn (text_draw.c:
 *  729 the vx re-center on the longest line; the anchor switch :697-718
 *  the vy, keyed on g_MapMsg_ActiveLine.positionIdx — the full POSITION
 *  LAW note at the draw itself, sh1_mapmsg_draw_fb's V47 (W10-E F-N3) +
 *  W102 A7-F2 block),
 *  ~N lines pitch 16px down
 *  (text_draw.c:793, the ~N case; a raw '\n' is a default-case glyph),
 *  glyphs via the FONT16 atlas (sh1_glyph.c —
 *  the text_draw.c:894-959 default branch port).
 *
 * WHAT IS DELIBERATELY NOT PORTED (documented divergences):
 *  - the ~S selection menus + cancel/enter input paths (no controller);
 *  - the per-call gas-weapon wind-down (map_msg.c:71-72:
 *    gasWeaponPowerTimer = 0 + Game_GasWeaponSfxUpdate(WindDown)) and
 *    Game_TimerUpdate() on the audioType-None rollout state
 *    (map_msg.c:170) — W141-V1b F6: neither touches the message law;
 *  - the NTSCJ width/JP glyph system (the corpus is VER_USA);
 *  - Gfx_MapMsg_WidthsCompute's multi-line layout table (the ~N walk
 *    here re-derives the line split following the engine's ~N
 *    boundaries ONLY — lines advance solely at ~N (the widths pass's
 *    j++, text_draw.c:530-533; the draw pass's lineIdx++/:793 pitch,
 *    :772-794); the engine NEVER splits at a raw '\n': the widths pass
 *    IGNORES '\t'/'\n'/' ' with no WidthIdx advance (text_draw.c:505-
 *    511) and the draw pass has NO '\n' case — it falls to the default
 *    glyph branch (:894-896, displayLength--) — the PoC's W119
 *    placeholder unit; same lines, same order).
 *
 * W181-S2: THE XA-LOAD HOLD — the voice-stream branch of map_msg.c:122-
 * 139 IS PORTED NOW (the "not ported" note above is superseded): a voice
 * page (the Event_DisplayMapMsgWithAudio form — the walk's message row,
 * the engine's BgmStatusFlag_VoiceDialog, events_util.c:568) holds its
 * rollout + its ~J countdown while the XA line loads. See the hold block
 * at the head of sh1_mapmsg_tick for the full law.
 * ==================================================================== */

#include "sh1_log.h" /* W155: the canonical log law */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#include "sh1_glyph.h"
#include "sh1_audio_sfx.h"  /* W181-S2: the Sd_AudioStreamingCheck twin —
                              * the unity order defines it in sh1_audio.c
                              * BEFORE this TU section (fog_poc.c:27/:54);
                              * the standalone mapmsg harnesses stub it */

/* ---- the verbatim constants ---------------------------------------- */
#define MAPMSG_NO_VALUE              (-1)      /* NO_VALUE (shared.h)      */
#define MAPMSG_DISPLAY_ALL_LENGTH   400       /* map_msg.h:8 (NTSC)      */
#define MAPMSG_ROLLOUT_ADVANCE      2         /* map_msg.c:46 (NTSC)     */
#define MAPMSG_COLOR_WHITE          7         /* StringColorId_White     */
#define MAPMSG_POS_X                40        /* SCREEN_WIDTH/8          */
#define MAPMSG_POS_Y                160       /* (SCREEN_HEIGHT/3)*2     */
#define MAPMSG_LINE_PITCH           16        /* text_draw.c:793 (~N)    */
#define MAPMSG_LINE_MAX             96       /* a message line's cap    */
/* V47 (W10-E F-N5): the engine's line cap is 9, not 8 — the draw walk
 * 'for (lineIdx = 0; lineIdx < FONT_12X16_LINE_COUNT_MAX;)' with
 * FONT_12X16_LINE_COUNT_MAX 9 (text_draw.h:30, NTSC). An 8-line cap
 * silently dropped a 9th line.                                       */
#define MAPMSG_MAX_LINES            9        /* FONT_12X16_LINE_COUNT_MAX */
/* W141-V1b F8: the +0.5 is identical to the decomp's truncating Q12(x)
 * = (s32)((x) * (1 << 12)) (fixed_point.h:30-31/:311-312) for every
 * input here — the ~J parse passes the INTEGER digit accumulator
 * (text_draw.c:797-824: `digit = 0` at :799, `digit *= 10; digit -= '0'
 * - c` at :823-824; the decimals divide out after the Q12, :831-835),
 * and n*4096 is exact in double. */
#define MAPMSG_Q12(x)               ((int32_t)((x) * 4096.0 + 0.5))

/* W134-A9 (A4 root cause A — THE CRASH FIX): the chain's own bound.
 * The engine's V54 law chains the Terminate-form successors
 * (g_MapMsg_CurrentIdx++, map_msg.c:229-283) with NO length cap of its
 * own; the PORT's caller sizes it: sh1_dms.c's page extraction built
 * chain[SH1_DMS_SEM_PAGES - 1] = 63 successor pointers (the marshal at
 * sh1_dms.c:8221-8227, SH1_DMS_SEM_PAGES 64 defined at sh1_dms.c:774 —
 * the W127 "F4 the 8-page extraction
 * cap" fix raised the extractor to 64 pages WITHOUT raising the 8-slot
 * consumer). The corpus's live data (tools/driver_semantics.json)
 * proves 11 msg rows carry 10-15 pages (AQSH1 23/29/36, CAFE 14,
 * HIDDEN1 3 (15!), HP1F03 18, HSPTL6 5, POOL1 26, SIP 21/23/25) —
 * every one of them wrote 2-7 pointers PAST the [8] array's end (the
 * Sh1MapMsg tail: chainN/chainIdx/half + the adjacent module
 * statics) — the "some cutscenes ... the app crashes" family. The fix:
 * the chain grows to the caller's own page cap (64 slots — one MORE
 * than the max 63 successors the caller can pass), set_chain BOUNDS
 * at it, and the compile-time guard below pins the law. */
#define MAPMSG_CHAIN_MAX            64
/* the assert-style guard: 63 successors MUST fit (a negative array
 * size fails the build if anyone ever shrinks the bound back) */
typedef char mapmsg_chain_fits_63_successors[
    (MAPMSG_CHAIN_MAX >= 63) ? 1 : -1];

/* the message instance state (the engine's statics, per active draw) */
typedef struct Sh1MapMsg {
    const char *text;        /* the raw string (control codes embedded)  */
    int32_t     timerQ12;    /* g_SysWork.mapMsgTimer (NO_VALUE = -1)   */
    int         audioType;   /* g_MapMsg_AudioType (0 = None)           */
    int         displayLength; /* the rollout glyph budget              */
    int         rolloutDone;  /* the prior tick's walk completed        */
    int         dGlyphs;      /* W141-V1b F3: -1 = no ~D; else the glyph
                               * count BEFORE the first ~D — the ~D floods
                               * only the walk-LOCAL displayLength
                               * (text_draw.c:866-868); the static keeps
                               * its +2 (map_msg.c:154/157), so the rollout
                               * completes when the static covers the pre-
                               * ~D glyphs (all shipped ~D rows are head-
                               * positioned: dGlyphs 0, identical)    */
    int         posIdx;       /* W117: g_MapMsg_ActiveLine.positionIdx —
                               * 1 at Gfx_MapMsg_Reset (text_draw.c:992-
                               * 997, called ONLY at init — map_msg.c:93,
                               * NOT on the V54 chain advance); a ~L
                               * write persists across chained messages
                               * (a ~J-less, ~L-less successor INHERITS
                               * the predecessor's anchor; the old per-
                               * walk reset-to-1 diverged)              */
    int         active;       /* isMsgStringSet                          */
    int         voiceDialog;  /* W181-S2: g_SysWork.bgmStatusFlags &
                               * BgmStatusFlag_VoiceDialog — set by the
                               * WithAudio display caller (events_util.c:
                               * 568; the engine clears it at the MainLoop
                               * top, game_main.c:196, and the driver's
                               * re-running case body re-arms it every
                               * live-page tick — a per-message property
                               * here: the walk's row carries the form,
                               * sh1_dms.c's message INIT writes it)     */
    int         loadAudio;    /* W181-S2: the engine's own static loadAudio
                               * (map_msg.c:60/:118/:127/:138/:273/:282/
                               * :314): TRUE from the page INIT (and the
                               * chain/skip advance + the VoiceDialog
                               * FINISH), cleared at the FIRST XaLoad-
                               * Pending tick (:127) or any no-VoiceDialog
                               * tick (:138) — the page's lead hold window
                               * (see the hold block at the tick head)   */
    int         pageXaId;     /* W222: the XA voiceline id THIS page's own
                               * start fires — the driver's audioCmd the
                               * page INIT / chain advance dispatches
                               * (events_util.c:577 — the u8-cursor fire
                               * one line per page start; the port's twin
                               * is sh1_dms.c's sem_fire_next, which
                               * writes this field at every fire). The
                               * page-gate arm's payload CLAMP reads it
                               * (see the case 'J' arm, W222): the ~J
                               * seconds ride UP to the line's registered
                               * payload length — CUTSCENE_LOADER_DESIGN.md
                               * §6 item 9's "the page gate clamped to the
                               * XA payload's decoded length" (the
                               * voiceline-skip fix). 0 = no line for this
                               * page (plain rows, the read-past past the
                               * array, the ~J2 videotape class whose single
                               * stream spans pages with no per-page fire)
                               * — the arm keeps the authored ~J seconds
                               * alone, the ENGINE's own law (M1). The
                               * engine itself never gates on the payload
                               * (map_msg.c:159-163 counts the authored ~J
                               * alone; the stream's own audioLength+32
                               * VBlank auto-stop is sd_call.c:935's
                               * PARALLEL clock, :1785-1797 — the page never
                               * reads it); the clamp is the port's own
                               * design mandate against an extraction that
                               * under-reports ~J vs the payload. */
    int         freshText;    /* W141-V1b F7: 1 = the text changed (start/
                               * chain/input-advance) and NO tick has
                               * walked it yet — the engine's init tick
                               * (map_msg.c:120) and chain tick (:283)
                               * return BEFORE the :295 draw: nothing is
                               * drawn and NO ~J is armed on that frame
                               * (a draw-side ~D flood drew the text one
                               * frame early; a draw-side ~J arm started
                               * the countdown one tick early); the
                               * first display tick's walk clears it    */
    int         finished;     /* the FINISH latch                        */
    int         endForm;      /* V54: how the LAST walk ended — 0 = ~E
                               * (END, text_draw.c:870-873) or a
                               * budget-cut walk; 1 = '\0' (Terminate,
                               * text_draw.c:889-892 — map_msg.c:229-283
                               * CHAINS these on timer expiry instead
                               * of finishing); 2 = the 9-~N cap (W141-
                               * V1b F2: returnCode stays None so map_
                               * msg.c:294-300 never latches — the
                               * message never auto-completes; the
                               * anchor still uses WidthIdx = lines+1,
                               * text_draw.c:530-533)             */
    const char *chain[MAPMSG_CHAIN_MAX];  /* V54 + W134-A9: the engine's
                               * g_MapMsg_CurrentIdx+1 successors (the
                               * overlay table's next rows) — consumed one
                               * per Terminate; sized at the caller's own
                               * 63-successor bound (see the fix banner
                               * above — the old [8] overflowed the
                               * struct tail on the 10-15-page rows) */
    int         chainN;      /* the chain length                        */
    int         chainIdx;    /* the next chain slot                     */
    int         chainIdle;   /* W187-A F2: the Idle-class chain advance —
                               * 1 = the last chain advance went into a ~J2
                               * (VoiceStream) successor: map_msg.c:271-275
                               * returns Idle (loadAudio=false, NO SD_Call(19)
                               * stop, NO next-audioCmd fire — the single XA
                               * stream keeps playing, the videotape class,
                               * map_msg.h:71); the CALLER consults it on
                               * both the tick path (sh1_dms.c's chainIdx
                               * observation) and the input path
                               * (sh1_mapmsg_input_advance's return 1 —
                               * the CHAINED case; W200-F1's return 2
                               * hold never reaches the chain handling)   */
    int         half;        /* W103-C: g_SysWork.enableHalfHeightGlyphs
                               * (text_draw.c:880-881) — a LATCH armed by
                               * ~H anywhere in the message (the engine's
                               * WidthsCompute walks the whole string at
                               * INIT, map_msg.c:98 -> text_draw.c:557-
                               * 558, so ~H arms the whole message from
                               * tick 1); cleared ONLY at the INIT
                               * (Gfx_MapMsg_Reset, text_draw.c:992-999)
                               * and the FINISH (map_msg.c:309) — the V54
                               * chain advance does NOT clear it (the
                               * engine's own quirk: a ~H predecessor's
                               * successor keeps half-height glyphs)     */
} Sh1MapMsg;

/* the module's current message (one at a time — the engine's own
 * Gfx_MapMsg_Draw is a singleton over its statics) */
static Sh1MapMsg *g_mapMsg = NULL;

/* ---- the control-code walk (text_draw.c:735-961, the timing half) ----
 * Returns the glyph count the string's rollout must cover (the budget
 * consumed by one full walk), arms the ~J timer once, and splits the
 * string into NUL-terminated draw lines (~N boundaries — the same
 * split text_draw's walk makes, text_draw.c:530-533 + :772-794; a
 * stray '\n' is NOT a split — see the widths law at the loop head).
 *
 * linebuf/linemax: the caller's storage for the SPLIT, PLAIN lines
 * (control codes stripped, '_' preserved — the glyph module maps '_'
 * to the 6px space, text_draw.c:241-243); each line's leading '\t's
 * are dropped (the mapmsg walk's own free-skip case, text_draw.c:
 * 757-761: ' '/'\t' advances mapMsg with NO pen move and NO budget
 * consume — Gfx_StringDraw's plain '\t' is the if-chain fall-through,
 * :230-331 with strCpy++ at :330, the same no-op law). posIdxOut
 * receives the walk's final
 * g_MapMsg_ActiveLine.positionIdx (the ~L codes' law below). Returns
 * the number of lines (>= 1). */
/* W187-A F2: the chain advance's successor-side ~J2 test — the engine
 * runs Gfx_MapMsg_WidthsCompute over the SUCCESSOR at the chain advance
 * (map_msg.c:248), whose ~J case sets g_MapMsg_AudioType =
 * MapMsgAudioType_VoiceStream when posIdx == 2 (text_draw.c:543-547)
 * — the widths-pass walk THROUGH the arg to the next ' '/'\t'
 * (:550-553), then the switch-tail mapMsg++ (:562). This scan mirrors
 * that pass's ~-code arithmetic AND its terminations exactly: the
 * loop head's j < FONT_12X16_LINE_COUNT_MAX cap (nine ~N's exit the
 * walk — the ~N case's j++ at :531), ~E's j = LINE_COUNT_MAX
 * (:535-537), marker+code+arg+tail for the plain codes, and the
 * walk-to-space/tab for ~J — the drive-by test the engine performs
 * before the :271 VoiceStream branch. */
static int mapmsg_j2_scan(const char *p)
{
    int lineCount = 0;                     /* the widths pass's j            */
    while (*p) {
        if (*p == '~') {
            unsigned char code = (unsigned char)p[1];
            int posIdx = (unsigned char)p[2] - '0';
            if (code == 'E') return 0;     /* j = LINE_COUNT_MAX — the walk ends */
            if (code == 'N') {
                if (++lineCount >= 9) return 0;   /* the j < 9 loop cap     */
            }
            if (code == 'J') {
                if (posIdx == 2) return 1; /* VoiceStream (text_draw.c:543-545) */
                p += 2;                   /* p at the arg byte               */
                while (posIdx != ' ' && posIdx != '\t') {
                    if (!*++p) return 0;   /* the defensive NUL guard (the
                                           * engine walks the ROM string)  */
                    posIdx = (unsigned char)*p;
                }
                if (*p) p++;               /* the switch-tail mapMsg++       */
            } else {
                p += 3;                   /* marker+code+arg + the tail ++   */
            }
            continue;
        }
        p++;
    }
    return 0;
}

static int mapmsg_walk(Sh1MapMsg *m, char linebuf[][MAPMSG_LINE_MAX],
                       unsigned char linecol[][MAPMSG_LINE_MAX],
                       int linemax, int *glyphCountOut, int *colorIdOut,
                       int *posIdxOut)
{
    int nlines = 0, glyphs = 0, color = MAPMSG_COLOR_WHITE;
    /* W117: the engine's g_MapMsg_ActiveLine.positionIdx is STATE —
     * 1 only at Gfx_MapMsg_Reset (the INIT case, map_msg.c:93 /
     * text_draw.c:992-997; the V54 chain advance never resets it); the
     * widths pass re-reads ~L per compute (text_draw.c:539-541) and a
     * write persists until the next INIT. Start from the state and
     * store back (the old per-walk reset-to-1 dropped a chained
     * successor's inherited anchor). */
    int posIdx = m->posIdx;
    char *out = linebuf[0];
    size_t cap = MAPMSG_LINE_MAX - 1;
    linebuf[0][0] = 0;

    const char *s = m->text;
    m->endForm = 0;           /* V54: set to 1 if the walk ends at '\0'    */
    m->dGlyphs = -1;          /* W141-V1b F3: re-derived per walk (no ~D)  */
    while (*s) {
        unsigned char c = (unsigned char)*s;
        if (c == '\t' || c == ' ') {
            s++;                              /* the free skips — the      */
            continue;                        /* DRAW pass's own skip set  */
        }                                     /* (text_draw.c:757-760:    */
                                              /* ' '/'\t' only).          */
        if (c == '\n') {
            /* W119 (the budget-pass audit): the BUDGET derives from the
             * DRAW pass (Gfx_MapMsg_StringDraw 0x8004AF18, the NTSC #
             * else branch), whose switch has NO '\n' case — a raw '\n'
             * falls to default: displayLength-- (text_draw.c:896). The
             * old W102 A7-F3 walk followed the WIDTHS pass's skip set
             * (text_draw.c:505-512 "Ignore tabs, newlines, and spaces")
             * for the budget too — the wrong pass: the rollout latched
             * ONE TICK EARLY for every message carrying a raw '\n'
             * (the shipped corpus carries them widely — map_msgs.inc
             * #18/#21/#25/#26/#30...). The engine also DRAWS a garbage
             * atlas sprite for it (idx = '\n'-'\\'' = -29); we consume
             * the budget but draw nothing — the layout stays the widths
             * law (no line split, no width).
             *
             * W187-A F1: the budget unit is spent in the DRAW path too
             * — the engine's default case spends it in the SAME stream
             * position (between the glyphs it precedes), so the visible
             * rollout must not run ahead by the '\n' count. The walk
             * now writes the raw '\n' into the line buffer as a
             * placeholder UNIT (the draw treats it as: 1 budget spent,
             * nothing drawn, no pen move — the OOB
             * FONT_12X16_GLYPH_WIDTHS[-29] byte is unknowable, the
             * documented no-width stand-in). */
            if ((size_t)(out - linebuf[nlines]) < cap) {
                if (linecol) linecol[nlines][out - linebuf[nlines]] = (unsigned char)color;
                *out++ = '\n';
            }
            glyphs++;
            s++;
            continue;
        }
        if (c == '_') {                        /* the message space: the    */
            if ((size_t)(out - linebuf[nlines]) < cap) {
                if (linecol) linecol[nlines][out - linebuf[nlines]] = (unsigned char)color;
                *out++ = '_';
            }
            s++;                              /* glyph module advances the */
            continue;                          /* pen 6px, NO budget       */
                                             /* consume (text_draw.c:      */
                                             /* 241-243 — posX += 6 only) */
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
                    /* W187-A F3: the arm tail eats TWO bytes past the ')'
                     * — mapMsg = mapMsg + 1 (:838) THEN the switch-tail
                     * mapMsg++ (:885). The byte after ')' is consumed
                     * unconditionally: the '\n'-tail "~Jd(d.d)\n\t" class
                     * — 5 VER_USA rows (map2_s00.c:43-44, map1_s02.c:61-63)
                     * + the NTSCJ row map1_s02.c:102 — never presents that
                     * '\n' to the W119 unit case, and a bare glyph there is
                     * EATEN (the engine's own quirk — no shipped row has
                     * one: the W200 machine census — every string literal
                     * under silent-hill-decomp/src/maps (recursive, the
                     * 223 .c files), classified by the byte after the ')'
                     * — is 1462 forms = 1444
                     * '\t' + 12 ' ' + 6 '\n'; the PoC's own data carries
                     * the same 1462 — tools/driver_semantics.json
                     * msgs[].pages 718 (716 '\t' + 2 ' ') + tools/
                     * map_data_table.json mapMessages 744 (735 '\t' +
                     * 5 '\n' + 4 ' ', the VER_USA five)). */
                    if (*s == ')') s++;
                    if (*s) s++;    /* the defensive NUL guard (the engine
                                    * walks the ROM string past its end) */
                } else {
                    /* W187-A F3: the engine's armed branch walks THROUGH
                     * the arg to the next ' '/'\t' (text_draw.c:843-846:
                     * while (arg != ' ' && arg != '\t') arg = *++mapMsg),
                     * then the switch-tail mapMsg++ (:885) — the whole
                     * "~Jd(d.d)\n" form is consumed: the post-')' '\n'
                     * never reaches the W119 unit case (the old form
                     * stopped at ')' and spent it). */
                    while (*s && *s != ' ' && *s != '\t') s++;
                    if (*s) s++;    /* the switch-tail mapMsg++ */
                }
                break;
            }
            case 'E':                          /* END: the walk stops here  */
                s += 2; goto done;
            case 'N': {                        /* the ~N newline — the walk's */
                if (nlines + 1 < linemax) {    /* glyphPosY += 16, text_draw  */
                    *out = 0;                 /* .c:772-794 (the :793 law)  */
                    nlines++; out = linebuf[nlines]; *out = 0;
                    /* W103-C: the walk color PERSISTS across the ~N (the
                     * engine's local `color` var — text_draw.c:772-794 has
                     * no reset at the newline), but each line's draw walk
                     * starts at the tick's White — re-emit the current
                     * color as the line-head marker so the successor line
                     * inherits it (map_msg.c:141 re-arms White per tick,
                     * :861-863 switches mid-walk).                       */
                    /* color persists across ~N (text_draw.c:772-794) via
                     * linecol[][]; do not emit raw 0x01..0x07 bytes into
                     * linebuf (byte 0x01 is sx-- in Gfx_StringDraw,
                     * text_draw.c:251-253, and ~C0 is unrepresentable as a
                     * C-string byte). */
                } else {
                    /* W141-V1b F2: the 9-~N cap — the engine's draw
                     * walk exits its for-loop with returnCode still
                     * None (text_draw.c:735 + :772-794), which map_msg.c
                     * :294-300 does NOT latch: endForm 2 suppresses the
                     * rollout latch (the engine's own dead end); the
                     * anchor uses WidthIdx = lines+1 (:530-533). */
                    m->endForm = 2;
                    goto done;   /* the 9-line cap: the walk ends here    */
                }
                s += 3;
                break;
            }
            case 'D':                          /* display-all: the walk-LOCAL
                                                 * budget floods to 400 (the
                                                 * engine's displayLength
                                                 * PARAMETER, text_draw.c:866-
                                                 * 868 — NOT the static:
                                                 * map_msg.c:154/157 keeps the
                                                 * +2 progression; the draw
                                                 * side floods from dGlyphs on
                                                 * — see sh1_mapmsg_draw_fb)  */
                if (m->dGlyphs < 0) m->dGlyphs = glyphs;
                s += 3;
                break;
            case 'C': {                      /* color switch (id 0..7) — the
                                             * W103-C mid-string law: the engine
                                             * switches the PEN color MID-WALK
                                             * (text_draw.c:861-863 `color =
                                             * STRING_COLORS[arg]`), so glyphs
                                             * after the ~C draw in the new
                                             * color and glyphs before it keep
                                             * the old one.  The port emits the
                                             * engine's OWN in-line color bytes
                                             * (1..7 — Gfx_StringDraw's `charCode
                                             * > 0 && charCode <= 7` switch,
                                             * text_draw.c:318-321, already
                                             * ported in sh1_glyph_string_draw)
                                             * into the line; ~C0 (Gold) is
                                             * byte 0 — Gfx_StringDraw's own
                                             * terminator — unrepresentable in
                                             * the engine's byte format too (the
                                             * corpus never carries ~C0).     */
                if (s[2] >= '0' && s[2] <= '7') {
                    /* Gfx_MapMsg_StringDraw sets color directly
                     * (text_draw.c:861-863: color = STRING_COLORS[arg])
                     * instead of smuggling raw 1..7 bytes into
                     * Gfx_StringDraw (where 0x01 executes posX--,
                     * text_draw.c:251-253, and 0x00 terminates). */
                    color = s[2] - '0';
                }
                s += 3;
                break;
            }
            case 'H':                       /* HALF-HEIGHT: arm the latch  */
                m->half = 1;                 /* text_draw.c:880-881 — see the
                                             * struct field's own law banner */
                s += 3;
                break;
            case 'L': {                      /* MAP_MSG_CODE_LINE_POSITION */
                /* the engine stores the RAW byte: posIdx = *++mapMsg-'0'
                 * into u8 positionIdx (text_draw.c:539-541/:763-765) — a
                 * non-digit lands >4 (e.g. ' ' -> 240) and the draw's
                 * switch then matches NO case (vy keeps the caller's own
                 * 48 -> screen 160); verbatim here, same default below */
                posIdx = (int)(unsigned char)(s[2] - '0');
                s += 3;
                break;
            }
            case 'M': case 'T':  /* align codes ~M (re-center the line on
                                    * its own width, text_draw.c:850-853) /
                                    * ~T (x = -120 = screen 40, :855-858):
                                    * NOT PORTED (W103-C REAL-BUT-UNFIXED).
                                    * The rendered driver corpus carries
                                    * neither (tools/driver_semantics.json:
                                    * codes C/D/E/J/N only, scanned); the
                                    * MAP corpus DOES carry ~M (8 rows of
                                    * the ~L4 riddle family, tools/
                                    * map_data_table.json) but no PoC path
                                    * renders mapMessages; the lines keep
                                    * the longest-line centering          */
                s += 3;
                break;
            default:                           /* unknown code: skip 3     */
                s += 3;
                break;
            }
            continue;
        }
        /* a drawn glyph: consumes 1 budget (text_draw.c:894-896).
         * V47 (W10-E F-N4): NO hard glyph-count wrap on the NTSC path —
         * the 21-glyph wrap the old comment cited lives in the NTSCJ-
         * only code: the JP Gfx_MapMsg_StringDraw (0x8004B6F4,
         * text_draw.c:1504+, per-line wrap at :1609) and
         * Gfx_StringDraw_JP (:1801+, wrap at :1842). The NTSC
         * Gfx_MapMsg_StringDraw advances a line ONLY at ~N (text_draw
         * .c:788-810) / '\n', with the 9-line cap; a long line simply
         * runs wide (msg 15 renders ONE centered line in the engine,
         * not the 2-line split the JPN wrap made).                        */
        glyphs++;
        if ((size_t)(out - linebuf[nlines]) < cap) {
            if (linecol) linecol[nlines][out - linebuf[nlines]] = (unsigned char)color;
            *out++ = (char)c;
        }
        s++;
    }
    /* V54 (W141-V1b F1): the check lives BEFORE the done: label so the
     * ~E goto (:286-287) and the 9-line cap goto (:304-306) SKIP it —
     * the natural while-loop exit is the ONLY Terminate form
     * (text_draw.c:889-892 returns MapMsgReturnCode_Terminate = 1 ->
     * map_msg.c's CHAIN branch). The old post-label `if (!*s)` read the
     * byte AFTER a string-final "~E": a walk ending at ~E (the END form,
     * text_draw.c:870-873 returns NO_VALUE regardless of what follows)
     * was misclassified as Terminate and chained instead of finishing. */
    if (!*s) m->endForm = 1;
done:
    *out = 0;
    if (glyphCountOut) *glyphCountOut = glyphs;
    if (colorIdOut)    *colorIdOut = color;
    m->posIdx = posIdx;          /* the ~L writes persist (W117)      */
    if (posIdxOut)     *posIdxOut = posIdx;
    return nlines + 1;
}

/* ---- the public API --------------------------------------------------- */

/** The first-call init (map_msg.c:81-120): starts a message draw. The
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
    m->loadAudio = 1;       /* W181-S2: map_msg.c:118 — the INIT's
                             * unconditional loadAudio = true (the lead
                             * hold arms here; the no-VoiceDialog form
                             * clears it on the first tick, :138)      */
    m->finished = 0;
    m->endForm = 0;
    m->dGlyphs = -1;        /* W141-V1b F3: no ~D until a walk sees one  */
    m->freshText = 1;       /* W141-V1b F7: no tick has walked it yet    */
    m->chainN = 0;
    m->chainIdx = 0;
    m->posIdx = 1;           /* Gfx_MapMsg_Reset's positionIdx = 1     */
    g_mapMsg = m;
}

/* V54: the '\0' (Terminate) chain — the engine's map_msg.c:229-283 law:
 * a Terminate-form message (no ~E) ADVANCES to the next overlay-table
 * message on timer expiry (g_MapMsg_CurrentIdx++, mapMsgTimer = NO_VALUE,
 * displayLength = 0, rolloutState = 0, return MapMsgState_Finish = -1 —
 * NO driver state advance; the next message displays with its own ~J
 * timer). The driver authors the successor strings (the overlay table's
 * following rows). Call AFTER sh1_mapmsg_start. */
void sh1_mapmsg_set_chain(Sh1MapMsg *m, const char *const *succ, int n)
{
    /* W134-A9 (A4 root cause A): the BOUND — n is the caller's own page
     * count (<= 63 by the SH1_DMS_SEM_PAGES 64 cap); a hostile/greater
     * count CLAMPS with a loud print (reject-not-crash — the engine's
     * own failed-task form), and a negative count is the empty chain.
     * The old `if (n > 8) n = 8;` silently DROPPED pages 9..n — the
     * 11 corpus rows with 10-15 pages lost their successors (the walk
     * stalled mid-cutscene); the overflow before THAT wrote past the
     * struct end (the crash family). */
    if (n < 0) n = 0;
    if (n > MAPMSG_CHAIN_MAX) {
        LOG_WARN("[mapmsg] set_chain: %d successors exceed the %d-slot "
               "chain — clamped (the caller's cap is %d pages; "
               "map_msg.c:229-283 chains one successor per Terminate)\n",
               n, MAPMSG_CHAIN_MAX, MAPMSG_CHAIN_MAX);
        n = MAPMSG_CHAIN_MAX;
    }
    for (int i = 0; i < n; i++) m->chain[i] = succ[i];
    m->chainN = n;
    m->chainIdx = 0;
}

/** One game tick of the true case (map_msg.c:122-301). Returns 1 on
 *  the tick the message FINISHES (the engine's > Idle return that
 *  advances the driver's state step), else 0. dt = the game delta
 *  (seconds; 1/30 in lockstep) — g_DeltaTimeRaw's role in the timer
 *  countdown (map_msg.c:159-163).                                           */
int sh1_mapmsg_tick(Sh1MapMsg *m, double dt)
{
    if (!m->active) return 0;
    if (m->finished) return 1;               /* the latch (one-shot)      */

    /* W181-S2: THE XA-LOAD HOLD (map_msg.c:122-139, verbatim structure).
     * THE ENGINE: a voice page (VoiceDialog — the WithAudio display form)
     * holds the WHOLE true-case tick while the XA stream loads:
     *   if (Sd_AudioStreamingCheck() == AudioStreamingState_XaLoadPending)
     *       { loadAudio = false; break; }        (:125-129 — the load walk)
     *   if (loadAudio) break;                    (:131-134 — the lead window:
     *       the INIT tick's loadAudio=true holds the page through the
     *       queued STOP walk — the fire's own task-pool order runs the
     *       implicit stop BEFORE the load (Sd_XaAudioPlayTaskAdd queues
     *       task 2 THEN task 1, sd_call.c:838-842); xaAudioIdx is set
     *       SYNCHRONOUSLY at the fire (:840), so the check reads
     *       XaPlaying through the stop walk and XaLoadPending from its
     *       Cleanup (:1127) until the load walk's StartRead clears the
     *       pending flag (:962) — the page proceeds at the ONE
     *       AudioTaskPending tick between StartRead and EnableAudio
     *       (:171-179), i.e. the SAME tick the audible key-on runs)
     *   else { loadAudio = false; }              (:137-139 — the plain
     *       Event_DisplayMapMsg form never holds)
     * The `break` returns MapMsgState_Idle BEFORE the rollout advance
     * (:154), the ~J countdown (:159-163) and the draw walk (:295) —
     * nothing arms, nothing rolls out, the page just waits for the
     * stream. THE TIMELINE (stop walk S ticks from the standing serial
     * volume — 84 -> 7, then the 8-state load walk, one state per
     * Sd_TaskPoolExecute = one per MainLoop iteration, sd_call.c:1686-
     * 1714): the countdown starts INIT + S + 7 ticks in — ~0.47 s at
     * 30 Hz for a fresh S=7 — and every chained page re-arms the same
     * window (the chain advance re-sets loadAudio=true, map_msg.c:282).
     * THE PORT: the check is the W166 task-pool twin
     * (sh1_audio_dialogue_xa_check — the exact Sd_AudioStreamingCheck
     * ladder on the port's tick-driven walk; the port's xa_clock runs
     * at the WALK TOP, the mapmsg tick mid-walk — the same one-exec-per-
     * tick view the engine's state-update-then-execute order gives). The
     * loadAudio lead holds through the whole twin != None window
     * (XaPlaying during the stop walk — the engine's own class).
     * DOCUMENTED DIVERGENCE (the port-only release): the engine's
     * `if (loadAudio) break` can never see the check return None on
     * this path — every shipped audioCmd id has a gSDXATable row, so the
     * fire always arms xaAudioIdx (:840). The PORT's corpus payload gap
     * (the W134 data-only ids) reaches a state the engine never
     * ships: an armed loadAudio with an idle stream, where the engine's
     * own form would hold the page FOREVER. The port releases the hold
     * instead (the reject-not-crash law — the page proceeds unheld, the
     * line stays silent exactly as the data-only fire left it). W183-F3:
     * the data-only fire now COMPLETES the engine's task-pool arm (the
     * twin timeline — sh1_audio.c's W183-F3 block), so a real data-only
     * fire arms the twin and the ladder runs normally; the release stands
     * for the genuinely-idle class (the disabled-audio boot — the twin
     * never arms there) as the port's own never-hang guard.            */
    if (m->voiceDialog) {
        int xaChk = sh1_audio_dialogue_xa_check();
        if (xaChk == SH1_XA_CHK_LOAD_PENDING) {
            m->loadAudio = 0;              /* :127 — the pending window  */
            return 0;                      /* break — MapMsgState_Idle   */
        }
        if (m->loadAudio) {
            if (xaChk != SH1_XA_CHK_NONE)
                return 0;                  /* :131-134 — the lead window  */
            m->loadAudio = 0;              /* the port-only release (the
                                           * data-only fire — see above) */
        }
    } else {
        m->loadAudio = 0;                  /* :137-139 — the plain form   */
    }

    /* displayLength += displayLengthInc, clamped (map_msg.c:154-157) */
    m->displayLength += MAPMSG_ROLLOUT_ADVANCE;
    if (m->displayLength > MAPMSG_DISPLAY_ALL_LENGTH)
        m->displayLength = MAPMSG_DISPLAY_ALL_LENGTH;

    /* the timer countdown — only from the tick AFTER the ~J parse armed
     * it (the engine's order: the countdown check reads the audioType
     * the PREVIOUS tick's walk set; map_msg.c:159-163)               */
    if (m->audioType != 0 && m->timerQ12 > 0 && dt > 0.0) {
        m->timerQ12 -= (int32_t)(dt * 4096.0);
        if (m->timerQ12 < 0) m->timerQ12 = 0;
    }

    /* W117: the engine's curRolloutState = rolloutState read happens at
     * the TICK HEAD (map_msg.c:165), BEFORE this tick's draw sets
     * rolloutState = NO_VALUE (:294-300) — the finish/chain check below
     * consumes the PREVIOUS tick's completion state, one tick after the
     * budget survived the last glyph. The old same-tick form fired the
     * finish on the completing tick itself. */
    const int rolloutDonePrev = m->rolloutDone;

    /* the walk: one shared re-parse per tick (the engine's StringDraw is
     * per-tick too — it re-reads the string every call)               */
    char lines[MAPMSG_MAX_LINES][MAPMSG_LINE_MAX];
    int glyphs = 0, color = MAPMSG_COLOR_WHITE;
    int nlines = mapmsg_walk(m, lines, NULL, MAPMSG_MAX_LINES, &glyphs, &color,
                             NULL);
    m->freshText = 0;   /* W141-V1b F7: a display tick walked this text */

    /* the rollout completion (menuSelection != None && < YesOrNo ->
     * rolloutState = NO_VALUE, map_msg.c:294-300) — latched one tick
     * late exactly like the engine's NEXT-tick curRolloutState read.
     * V47 (W10-E F-N6): the latch needs budget STRICTLY GREATER than
     * the glyph count — the engine's walk early-returns when
     * displayLength <= 0 AFTER drawing a glyph (text_draw.c:950-959),
     * so the ~E/'\0' returnCode (-> rolloutState = NO_VALUE) fires only
     * when the budget survives the LAST glyph with a unit to spare.
     * The old >= form latched early by one budget unit — displayLength
     * steps by 2 (ROLLOUT_ADVANCE, map_msg.c:46-47/:154), so one budget
     * unit is HALF a tick = 1/60 s, and the worst-case early latch is
     * ONE TICK = 1/30 s (reachable only for EVEN glyph counts:
     * displayLength lands exactly on glyphCount; an odd count skips
     * past it and both forms latch the same tick).           */
    /* W141-V1b F2/F3: the latch = the engine's `returnCode != None &&
     * returnCode < YesOrNo -> rolloutState = NO_VALUE` (map_msg.c:294-
     * 300). The cap form (endForm 2) returns None — NEVER latched. A ~D
     * page gates on the glyphs BEFORE the ~D (the ~D floods only the
     * walk-LOCAL displayLength, text_draw.c:866-868; the static keeps
     * its +2, map_msg.c:154/157). */
    const int latchGate = (m->dGlyphs >= 0) ? m->dGlyphs : glyphs;
    if (m->endForm != 2 && m->displayLength > latchGate)
        m->rolloutDone = 1;             /* rolloutState = NO_VALUE */
    (void)nlines; (void)color;

    /* the FINISH (map_msg.c:165-285): rolloutState == NO_VALUE (set by
     * the PREVIOUS tick — the latch above), maxIdx == NO_VALUE == the
     * selection, and the ~J timer counted down to zero                */
    /* W117: the engine's gate is mapMsgTimer == Q12(0.0f) (map_msg.c:179,
     * :230) — the decrement CLAMPs at 0 (:161-163, `CLAMP(mapMsgTimer,
     * Q12(0.0f), INT_MAX)` after the -= while > 0), so an ARMED timer
     * reaches exactly 0 and stays; the NO_VALUE (-1) a V54 chain leaves
     * on a ~J-less successor NEVER satisfies == 0 — the engine's AUTO
     * path displays it forever (its own quirk); the skip input still
     * FINISHES a ~J-less page (map_msg.c:178-187 with skip, audioType
     * == None — the input path, sh1_mapmsg_input_advance). The old
     * <= 0 form treated NO_VALUE as expired and finished/chained after
     * the rollout. */
    if (rolloutDonePrev && m->audioType != 0 && m->timerQ12 == 0) {
        /* V54: the '\0' (Terminate) CHAIN — map_msg.c:229-283. The walk's
         * end form discriminates: the ~E form (menuSelection NO_VALUE)
         * takes the curMenuSelection == curRolloutState branch (:174)
         * and FINISHES (return selectedEntryIdx+1 = 1 — the driver
         * advances); the '\0' form (Terminate = 1) takes the else-if
         * (:229-230: audioType != None && timer == 0) and CHAINS:
         * CurrentIdx++ (:242), mapMsgTimer = maxIdx = NO_VALUE (:243),
         * displayLength = 0 (:268), rolloutState = 0 (:269), return
         * MapMsgState_Finish = -1 — NO driver advance, the next overlay
         * message displays with its own ~J. isMsgStringSet stays TRUE
         * (no re-init — the two-tick lead does NOT re-apply); the
         * audioType IS reset to None — the chain advance calls
         * Gfx_MapMsg_WidthsCompute (map_msg.c:248), whose head sets
         * g_MapMsg_AudioType = MapMsgAudioType_None (text_draw.c:368);
         * the next ~J re-arms the timer and re-sets audioType = arg+1
         * (W141-V1b F4 — the old claim was FALSE). The old
         * code finished BOTH forms: a '\0'-chained message ended the
         * driver state early and the successors never displayed (the
         * OPEN cutscene showed only msg 16 "It's strange..." for 1.5 s
         * and advanced ~5 s early; the engine chains 16 -> 17 -> 18
         * (~E) for ~6.5 s of dialog). */
        if (m->endForm == 1 && m->chainIdx < m->chainN) {
            m->text = m->chain[m->chainIdx++];
            m->timerQ12  = MAPMSG_NO_VALUE;
            m->audioType = 0;   /* W141-V1b F4: the engine's chain advance
                                 * calls Gfx_MapMsg_WidthsCompute
                                 * (map_msg.c:248), whose head resets
                                 * g_MapMsg_AudioType = None (text_draw.c:
                                 * 368) */
            if (mapmsg_j2_scan(m->text)) {
                /* W187-A F2: map_msg.c:271-275 — the successor's own
                 * WidthsCompute sets VoiceStream (~J2, text_draw.c:
                 * 543-547): the chain advance arms NO lead hold
                 * (loadAudio = false, :273) and returns Idle — the
                 * CALLER stops no line and fires no next audioCmd;
                 * the single XA stream keeps playing through the page
                 * (the videotape class, map_msg.h:71). Shipped in the
                 * rendered corpus: AQRM msg95, HALLWAY msg62 x3, LAST3
                 * msg68, LAST5 msg78 (6 sites chain INTO a ~J2
                 * successor); the engine's own block is map3_s03.c:
                 * 47-60 (the ~J0 -> ~J2 head + eleven ~J2 -> ~J2
                 * chains). */
                m->audioType = 3;   /* VoiceStream (arg + 1, text_draw.c:808) */
                m->loadAudio = 0;   /* :273 */
                m->chainIdle = 1;   /* the Idle-class advance */
            } else {
                m->loadAudio = 1;   /* W181-S2: map_msg.c:282 — the chain
                                     * body re-arms the lead hold (the
                                     * successor's own XA line loads) */
                m->chainIdle = 0;
            }
            m->displayLength = 0;
            m->rolloutDone   = 0;  /* rolloutState = 0 (map_msg.c:269) —
                                    * the successor's head-latch reads it
                                    * (the engine's same-tick reset)     */
            m->freshText = 1;      /* W141-V1b F7: the chain tick draws
                                    * nothing (map_msg.c:283 returns
                                    * before the :295 draw)              */
            return 0;              /* MapMsgState_Finish (-1): no advance */
        }
        m->finished = 1;                       /* FINISH_MAP_MSG          */
        m->active = 0;                         /* isMsgStringSet = false  */
        m->displayLength = 0;
        if (m->voiceDialog)
            m->loadAudio = 1;  /* W181-S2: map_msg.c:312-315 — the FINISH
                                * epilogue re-arms the lead under
                                * VoiceDialog (a fresh INIT re-arms it
                                * anyway, map_msg.c:118 — mirrored for
                                * exactness) */
        m->half = 0;    /* W103-C: the FINISH clears the half-height latch
                         * (map_msg.c:308-310: isMsgStringSet = false,
                         * enableHalfHeightGlyphs = false, displayLength =
                         * 0; the other clearers live in ranking.c and
                         * item_screens_2.c, other screens)              */
        return 1;                              /* selectedEntryIdx + 1 = 1 */
    }
    return 0;                                  /* MapMsgState_Idle (0)     */
}

/* W103-A + W200-F1: the INPUT-GATED page — the ~J-less form's only
 * exits are the controller paths. A page without MAP_MSG_CODE_JUMP never
 * arms mapMsgTimer (text_draw.c:802-841 arms it ONLY inside the ~J parse),
 * so the auto-finish law above (`audioType != None && mapMsgTimer == 0`,
 * map_msg.c:165-285) can NEVER fire for it: the engine's exits are the
 * skip/enter/cancel input paths (map_msg.c:178-187 `!skip` for an
 * AudioType-None page, :191-227 the cancel/enter menus). The shipped
 * corpus's examples are GARAGE1's plain item texts — msg 54
 * "Used_the_ ~C2 Motorcycle_key ~C7 . ~E" (map5_s03_2.c:79), msg 24
 * "A_small_glass_vial,..." (:49), msg 26 (:51) — the bar-fight
 * driver's own steps 1/6/7. For the headless replay (no controller)
 * this entry point takes the engine's skip input — under the engine's
 * TWO-PHASE INPUT LAW (map_msg.c:165-300):
 *   PHASE 1 — THE ROLLOUT GATE (:165-166 `curRolloutState =
 *   rolloutState; if (curRolloutState == NO_VALUE)`): ALL input
 *   transitions (finish/enter/cancel/chain) live INSIDE this gate —
 *   it is open only on a tick whose PREVIOUS walk returned ~E/'\0'
 *   with budget to spare (the latch at :294-300 — the PoC's
 *   rolloutDone). While the latch is open the else (:286-292) lets a
 *   skip input ONLY fast-forward: `if (skip) { displayLength =
 *   MAP_MESSAGE_DISPLAY_ALL_LENGTH; }` — NO transition.
 *   PHASE 2 — THE SKIP'S TRANSITION TEST, one law for the finish
 *   (:178-179 `if (!((g_MapMsg_AudioType &
 *   MAP_MSG_UNSKIPPABLE_AUDIO_TYPE_FLAG) || !skip) ||
 *   (g_MapMsg_AudioType != MapMsgAudioType_None && g_SysWork.mapMsgTimer
 *   == Q12(0.0f)))` -> FINISH) and the chain (:229-230 `if ((!
 *   (g_MapMsg_AudioType & MAP_MSG_UNSKIPPABLE_AUDIO_TYPE_FLAG) && skip
 *   && g_MapMsg_Select.maxIdx != 0) || (g_MapMsg_AudioType !=
 *   MapMsgAudioType_None && g_SysWork.mapMsgTimer == Q12(0.0f)))`):
 *   the unskippable flag is bit 0 of the audio type (map_msg.h:4,
 *   :66-72 — ~J0 = 1 VoiceClipUnskippable and ~J2 = 3 VoiceStream
 *   carry it): a skip input can NEVER transition them; only the timer
 *   hitting 0 (the tick's auto path) ends them. AudioType 2 (~J1) and
 *   plain pages (0) ARE skip-transitionable.
 * The '\0' (Terminate) form CHAINS to the successor page (map_msg.c:
 * 229-283's skip branch — g_MapMsg_CurrentIdx++, mapMsgTimer = maxIdx
 * = NO_VALUE, displayLength = 0, rolloutState = 0 — and the
 * VoiceDialog SD_Call(19) + the Finish return that fires the driver's
 * next audioCmd happen at the CALLER, the walk), the ~E form FINISHES
 * (map_msg.c:178-187's FINISH_MAP_MSG -> :303-317's SelectEntry0).
 * THE 9-~N CAP DEAD END (W200-F1's consequence): the endForm-2 cap
 * form never latches the rollout (its walk exits with returnCode
 * None, text_draw.c:735 + the cap — W141-V1b F2), so phase 1
 * fast-forwards it forever (return 2): the engine's TRUE dead end —
 * the old PoC FINISHed it, an exit the engine doesn't have.
 * UNREACHABLE in the corpus: max ~N per message is 2 in the driver
 * pages (tools/driver_semantics.json), 8 in the map corpus
 * (tools/map_data_table.json) — never 9.
 * Returns 1 = the page CHAINED (the caller stops the line + fires
 * the next audioCmd), 0 = the message FINISHED (SelectEntry0 — the
 * caller advances the step), 2 = NO TRANSITION (phase 1
 * fast-forwarded the rollout, or phase 2's unskippable flag holds
 * the page — the caller holds; the hold continues, the next take
 * re-tests). */
int sh1_mapmsg_input_advance(Sh1MapMsg *m)
{
    if (!m->active) return 0;
    /* W200-F1 PHASE 1 (map_msg.c:165-166 the rolloutState gate +
     * :286-292 the else): an input landing while the rollout latch is
     * open (the walk has not yet returned ~E/'\0' with budget to
     * spare — the PoC's rolloutDone, latched by the tick's walk the
     * tick AFTER the budget STRICTLY exceeds the glyph count,
     * text_draw.c:951-958's `if (displayLength <= 0) ... return
     * returnCode;` after each drawn glyph) only FAST-FORWARDS:
     * displayLength = MAP_MESSAGE_DISPLAY_ALL_LENGTH (400) — NO
     * transition. The finish/chain transitions are reachable only on
     * a tick whose previous walk latched the rollout complete (the
     * engine's one-tick lag, map_msg.c:294-300 -> :165). The endForm-2
     * cap form never latches — it fast-forwards forever (the engine's
     * true dead end; see the banner above). */
    if (!m->rolloutDone) {
        m->displayLength = MAPMSG_DISPLAY_ALL_LENGTH;
        return 2;   /* fast-forwarded — NO transition, the caller holds */
    }
    /* W200-F1 PHASE 2 — the skip's transition test (map_msg.c:178-179
     * finish / :229-230 chain, the same law): the unskippable flag is
     * bit 0 of the audio type (map_msg.h:4, :66-72): ~J0 (1) and ~J2
     * (3, VoiceStream) carry it — a skip input can NEVER transition
     * them; only the timer's zero (the tick's auto path) ends them. */
    if ((m->audioType & 1) && !(m->audioType != 0 && m->timerQ12 == 0))
        return 2;   /* the unskippable page holds — NO transition */
    if (m->endForm == 1 && m->chainIdx < m->chainN) {
        m->text         = m->chain[m->chainIdx++];
        m->timerQ12     = MAPMSG_NO_VALUE;
        m->audioType    = 0;   /* W141-V1b F4: the skip branch shares the
                                * chain body (map_msg.c:239-283) —
                                * WidthsCompute (:248) resets the
                                * audioType (text_draw.c:368)          */
        if (mapmsg_j2_scan(m->text)) {
            /* W187-A F2: the shared chain body's :271-275 VoiceStream
             * branch — no hold, Idle, no stop, no next-cmd fire */
            m->audioType = 3;   /* VoiceStream (arg + 1) */
            m->loadAudio = 0;   /* :273 */
            m->chainIdle = 1;
        } else {
            m->loadAudio    = 1;   /* W181-S2: the same shared body's
                                    * :282 re-arm (the lead hold)      */
            m->chainIdle    = 0;
        }
        m->displayLength = 0;
        m->rolloutDone   = 0;
        m->freshText = 1;    /* W141-V1b F7: the skip-chain tick draws
                              * nothing (map_msg.c:283)                 */
        return 1;
    }
    m->finished = 1;                       /* FINISH_MAP_MSG            */
    m->active   = 0;                       /* isMsgStringSet = false     */
    m->displayLength = 0;
    if (m->voiceDialog)
        m->loadAudio = 1;  /* W181-S2: :312-315 (the skip FINISH shares
                            * the epilogue's VoiceDialog re-arm)      */
    m->half     = 0;                       /* enableHalfHeightGlyphs = false (map_msg.c:308-310) */
    return 0;
}

/** The draw (map_msg.c:141-144+295 + the glyph module): WHITE at (40,160),
 *  line pitch 16, per-line rollout budgets (the engine's single walk
 *  consumes the budget across the lines in order — spaces/'_' do not
 *  consume). Called by the UI layer (sh1_cutscene_ui_draw) AFTER the
 *  border + fade (the engine's own layering — the map-msg walk's
 *  hard-coded OT layer 6, text_draw.c:688, above the border/fade
 *  buckets; text_draw.h:34's fade note).
 *  Takes the raw raster pointer (w, h, rgb) — the glyph module's own
 *  bind API — so this TU stays free of the Frame type (defined later
 *  in the unity order, sh1_raster.c:8).                            */
void sh1_mapmsg_draw_fb(int w, int h, unsigned char *rgb)
{
    Sh1MapMsg *m = g_mapMsg;
    sh1_perf_enter(SH1_PERF_MAPMSG);   /* W128-F: the glyph layout */
    if (!m || !m->active || !m->text) { sh1_perf_exit(); return; }
    /* W141-V1b F7: the frame that STARTED or CHAINED the text draws
     * NOTHING and arms NOTHING — the engine returns at map_msg.c:120
     * (init) / :283 (chain) before the :295 draw; the only walk that
     * can arm the successor's ~J / flood a ~D runs in a display tick.*/
    if (m->freshText) { sh1_perf_exit(); return; }
    char lines[MAPMSG_MAX_LINES][MAPMSG_LINE_MAX];
    unsigned char linecol[MAPMSG_MAX_LINES][MAPMSG_LINE_MAX];
    int glyphs = 0, color = MAPMSG_COLOR_WHITE, posIdx = 1;
    /* W99-PR391 / V47 W10-E F-N1: the walk's RETURN is the loop bound —
     * rows >= nlines are UNINITIALIZED stack (the old `lines[i][0]` scan
     * read garbage rows as glyph lines: two identical solo runs differed
     * by 1020 px, and a garbage row could reach the glyph walk — the CI
     * segfault class; it also stopped at the first legitimately-EMPTY
     * row, hiding every line after it). Rows < nlines are all initialized
     * (an empty row draws nothing, the budget passes through). */
    int nlines = mapmsg_walk(m, lines, linecol, MAPMSG_MAX_LINES,
                             &glyphs, &color, &posIdx);
    sh1_glyph_target_set(w, h, rgb);   /* bind the glyph raster        */
    (void)color;  /* W103-C: the walk's FINAL color is no longer the draw
                   * initial (White per tick, map_msg.c:141) — the ~C
                   * switches ride the line's marker bytes; the out-param
                   * stays for the walk API's own contract              */
    /* V47 (W10-E F-N3) + W102 A7-F2: the engine's POSITION LAW. The
     * (40,160) the driver passes (Gfx_StringPositionSet(SCREEN_WIDTH/8,
     * (SCREEN_HEIGHT/3)*2), map_msg.c:144) is OVERWRITTEN before any
     * glyph is drawn (text_draw.c) — the anchor is keyed on
     * g_MapMsg_ActiveLine.positionIdx (the switch at text_draw.c:697-718;
     * 1 = the default Gfx_MapMsg_Reset arms, text_draw.c:992-997):
     *   positionIdx 1: vy = 76 - ((n-1) * 16)   (text_draw.c:703-705)
     *     BOTTOM-ANCHORED at center-relative y=76 (screen 112+76=188, the
     *     block stacking UP as lines are added) — the shipped cutscene
     *     rows' form (map0_s00's msgs 15-38 carry NO ~L);
     *   positionIdx 0: vy = -92  (text_draw.c:699-701, screen 20);
     *   positionIdx 2: vy = -60  (text_draw.c:707-709, screen 52);
     *   positionIdx 3: vy = 44 - ((n-1) * 16)  (text_draw.c:711-713,
     *     screen 156 stacking UP);
     *   positionIdx 4: vy = ((9 - n) * 8) - 76  (text_draw.c:715-717,
     *     TOP-ANCHORED near screen 36-52, stacking DOWN with the line
     *     count) — the RIDDLE/NEWSPAPER rows' ~L4 (W102 A7-F2: ~L4 IS
     *     shipped — the VER_USA rows of map1_s00 (clock riddles 22-24),
     *     map1_s01 (bird tale 23-25), map5_s03 (48), map7_s01 (31-47),
     *     map7_s02 (16-31, 146) — NOT map0_s00's; the old "no ~L code
     *     exists in any shipped map_msgs row" claim was WRONG, the
     *     worklog's 7-room note counts the NTSCJ ~L1 row of map1_s03);
     *   any other value: the engine leaves g_StringPosition.vy at the
     *     caller's Gfx_StringPositionSet value (160-112=48 -> screen 160)
     *     — mirrored as the default.
     * And
     *   vx = -(longestLineWidth >> 1)          (text_draw.c:729-730)
     * i.e. HORIZONTALLY CENTERED on the longest walked line's width
     * (the g_MapMsg_Widths accumulation: widths[] per glyph + 6 per
     * '_', text_draw.c:580 + :516). The old fixed (40,160)
     * top-left form put msg 15's y 28 px high and msg 16's x at 40 vs
     * the engine's ~105.                                                 */
    int longestW = 0;
    for (int i = 0; i < nlines; i++) {
        int wpx = 0;
        for (const char *p = lines[i]; *p; p++)
            if (*p != '\n')          /* W187-A F1: the raw-'\n' placeholder — the */
                wpx += sh1_glyph_char_advance((unsigned char)*p);
                                       /* widths pass ignores newlines (text_draw.c:
                                        * 505-512) — no width, no line split */
        if (wpx > longestW) longestW = wpx;
    }
    const int posX = 160 - (longestW >> 1);
    /* W141-V1b F2: the engine anchors on g_MapMsg_WidthIdx (the widths
     * pass's line count, :367/:530-533) — at the cap it still counted
     * the 9th ~N (WidthIdx = lines+1): one line-pitch (cases 1/3) / one
     * 8px step (case 4) beyond the drawn-line count alone. */
    const int n = (m->endForm == 2) ? nlines + 1 : nlines;
    int posY;                            /* text_draw.c:697-718, the    */
    switch (posIdx) {                    /* center-relative vy + 112     */
        case 0: posY = 112 - 92; break;
        case 1: posY = 112 + 76 - (n - 1) * MAPMSG_LINE_PITCH; break;
        case 2: posY = 112 - 60; break;
        case 3: posY = 112 + 44 - (n - 1) * MAPMSG_LINE_PITCH; break;
        case 4: posY = 112 + (MAPMSG_MAX_LINES - n) * 8 - 76; break;
        default: posY = 160; break;    /* the caller's own vy (48+112) */
    }
    int budget = m->displayLength;
    int drawnGlyphs = 0;   /* W141-V1b F3: the ~D flood gate */
    for (int i = 0; i < nlines; i++) {
        /* Draw contiguous same-color runs directly with STRING_COLORS[id]
         * (Gfx_MapMsg_StringDraw, text_draw.c:861-863), keeping
         * sh1_glyph_string_draw's verbatim '\x01' -> posX-- rule
         * (text_draw.c:251-253) untouched and supporting ~C0..~C7. */
        int runX = posX;
        int lineY = posY + i * MAPMSG_LINE_PITCH;
        int pos = 0;
        while (lines[i][pos] && budget > 0) {
            /* W141-V1b F3: at/past the ~D position the budget is the
             * walk-LOCAL 400 flood (text_draw.c:866-868) */
            if (m->dGlyphs >= 0 && drawnGlyphs >= m->dGlyphs)
                budget = MAPMSG_DISPLAY_ALL_LENGTH;
            /* W187-A F1: the raw-'\n' placeholder UNIT — the engine's
             * default case spends 1 budget here, at this stream position
             * (text_draw.c:888-896), and draws the garbage atlas sprite;
             * the port's documented stand-in draws nothing and moves the
             * pen 0. Runs BEFORE the run build so a '\n' never reaches
             * the glyph string (sh1_glyph_string_draw's own '\n' is the
             * Gfx_StringDraw line-break law — a DIFFERENT function). */
            if (lines[i][pos] == '\n') {
                pos++;
                budget--;
                drawnGlyphs++;   /* the ~D flood gate counts units, and
                                 * m->dGlyphs (the walk's count at the
                                 * ~D) has always included them */
                continue;
            }
            int runColor = linecol[i][pos];
            char run[MAPMSG_LINE_MAX];
            int rlen = 0, runGlyphs = 0;
            while (lines[i][pos] && linecol[i][pos] == runColor &&
                   lines[i][pos] != '\n') {   /* the placeholder is its own
                                               * unit — never inside a run */
                char ch = lines[i][pos++];
                run[rlen++] = ch;
                if (ch != ' ' && ch != '\t' && ch != '_') runGlyphs++;
            }
            run[rlen] = 0;
            int draw = budget;
            if (runGlyphs > 0 && draw > 0)
                sh1_glyph_string_draw(run, draw, runColor, runX, lineY, m->half);
            for (int k = 0; k < rlen; k++)
                runX += sh1_glyph_char_advance((unsigned char)run[k]);
            budget -= runGlyphs;
            drawnGlyphs += runGlyphs;
        }
        if (budget <= 0) break;
    }
    sh1_perf_exit();   /* W128-F: MAPMSG */
}

/** Stop displaying (a disarm / a cutscene switch clears the singleton). */
void sh1_mapmsg_clear(void) { g_mapMsg = NULL; }

int  sh1_mapmsg_active(void) { return g_mapMsg && g_mapMsg->active; }
