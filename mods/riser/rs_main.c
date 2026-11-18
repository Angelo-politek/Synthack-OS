/* SPDX-License-Identifier: GPL-2.0-or-later
 * RISER on the main CPU (OS 1.42): type 4 of mods/custom-machines, in its CUSTOM section, and a module of
 * mods/sfcore (slot 7) for what goes beyond its own pages.
 *
 * - Parameters: the colour on descriptors 497..504 (rewritten by rs_activate while a RISER track is shown, on the
 *   logical indices SAMPLER gives them), the form on ids 538..545 (idspace, xparams 0x36..0x3D; make_patch.py writes
 *   their descriptors from rs_xrows). riser.h has the list.
 * - Three SYN pages (syn-pages through the host): 1/3 the counter over knobs A..D, BARS RISE MODE SYNC; 2/3 the
 *   sound; 3/3 the riser's shape over knobs A..D, GATE GAP DROP TAIL. Knobs A..D of pages 1 and 3 are live actions
 *   (rs_enc), not parameters: their labels are drawn under the box.
 * - sfcore: the tick asks for a redraw when the counter shown moves (rs_tick, in the UI's loop, as mods/about does);
 *   the draw puts a small counter in the top right corner of every screen (rs_overlay, SHOW on page 3 turns it off,
 *   saved with the project in projstore); the encoder event takes knobs A..D of pages 1 and 3 (rs_enc).
 * - The counter comes from the voice CPU (shared RAM 0x7C8, riser.h); the actions go to it at 0x6E0; rs_block tells it
 *   whether the sequencer runs (0x7F4).
 */
#include "cm.h"
#include "synpages.h"
#include "riser.h"

typedef uint32_t u32;
typedef int32_t s32;

#define OBJS 0x41BA0A24u                    /* per-parameter objects of ids 0..504, 84 B */
#define OBJ_SIZE 84u
/* DESC: the descriptor table the OS reads (idspace's copy); IDS_OBJ: idspace's objects of ids 505..; PS_SHOW: our
 * byte of projstore (0 = the small counter shown) */
#define PROJECT (*(void *const volatile *)0x444E23F4u)
#define GET_TRACK ((s32 (*)(void *))0x4001FF74u)
#define TRACK_SOUND ((u32 (*)(void *, s32))0x4000F04Cu)      /* (project + 304, track) -> the track's sound */
#define SOUND_MACHINE ((u32 (*)(u32))0x400249CEu)
#define SEQ_RUNNING ((s32 (*)(void))0x4008B838u)     /* the sequencer is playing (as mods/perf-fx) */
#define SHARED(off) (0x10000000u + (off))
#define SHOW_OFF (*(volatile uint8_t *)PS_SHOW)

typedef struct {
    u32 owner, lix, min, max, def, r5, midi, cc, id, flags;
    const char *longname, *group, *shortname;
} desc_t;

#define ROW(id) ((volatile desc_t *)(DESC + 52u * (id)))

static const char group[] = "RISR";

/* ---- parameters */

enum { ID_NOIS = 497, ID_TONE, ID_PTCH, ID_CURV, ID_FROM, ID_TO, ID_GATE, ID_TAIL };
enum { ID_DROP = 538, ID_BARS, ID_RISE, ID_MODE, ID_SYNC, ID_CHAR, ID_FILT, ID_GAP };

typedef struct {
    const char *name, *shortname;
    u32 lix, min, max, def;
} par_t;

/* colour: descriptors 497..504, centred at 64 (the archetype as it is) but PTCH (semitones, as TUNE) */
static const par_t colour[8] = {
    {"Noise Level", "NOIS", LIX_NOIS, 0, 0x7F00, 0x4000},
    {"Tone Level", "TONE", LIX_TONE, 0, 0x7F00, 0x4000},
    {"Pitch", "PTCH", LIX_PTCH, 0x2800, 0x5800, 0x4000},
    {"Sweep Curve", "CURV", LIX_CURV, 0, 0x7F00, 0x4000},
    {"Sweep From", "FROM", LIX_FROM, 0, 0x7F00, 0x4000},
    {"Sweep To", "TO", LIX_TO, 0, 0x7F00, 0x4000},
    {"Gate Depth", "GATE", LIX_GATE, 0, 0x7F00, 0x4000},
    {"Tail", "TAIL", LIX_TAIL, 0, 0x7F00, 0x4000},
};

/* form: ids 538..545, owner none (out of the per-machine index tables), no CC (make_patch.py copies them) */
#define XROW(id, lix, max, def, l, s) {0xFFFFFFFFu, lix, (lix == LIX_BARS || lix == LIX_RISE) ? 0x100u : 0u, max, def, 0, \
                                       0xFFFFFFFFu, 0xFFFFFFFFu, id, 0, l, group, s}
__attribute__((used)) const desc_t rs_xrows[8] = {
    XROW(ID_DROP, LIX_DROP, 0x200, 0, "Drop", "DROP"),
    XROW(ID_BARS, LIX_BARS, 0x4000, 0x1000, "Phrase Bars", "BARS"),
    XROW(ID_RISE, LIX_RISE, 0x4000, 0x400, "Rise Bars", "RISE"),
    XROW(ID_MODE, LIX_MODE, 0x300, 0x100, "Riser Mode", "MODE"),
    XROW(ID_SYNC, LIX_SYNC, 0x100, 0, "Trig Sync", "SYNC"),
    XROW(ID_CHAR, LIX_CHAR, 0x600, 0, "Character", "CHAR"),
    XROW(ID_FILT, LIX_FILT, 0x400, 0, "Filter", "FILT"),
    XROW(ID_GAP, LIX_GAP, 0x500, 0, "Gap", "GAP"),
};

/* descriptors 497..504 as RISER's (the OS's reset of a new machine reads them: CM_RESET too) */
static void rs_activate(u32 type) {
    (void)type;
    for (int k = 0; k < 8; k++) {
        const par_t *p = &colour[k];
        volatile desc_t *r = ROW(ID_NOIS + k);
        if (r->longname != p->name) {
            r->longname = p->name;
            r->shortname = p->shortname;
            r->min = p->min;
            r->max = p->max;
            r->def = p->def;
            r->lix = p->lix;
        }
    }
}

/* ---- tracks */

static s32 active_track(void) {
    void *p = PROJECT;
    s32 t = p ? GET_TRACK((char *)p + 48) : -1;
    return t >= 0 && t < 8 ? t : -1;
}

static s32 value(s32 t, int lix) {
    return t < 0 ? 0 : (int16_t)CM_TRACKS[0xE + CM_TRACK_WORDS * t + lix];
}

static s32 clampi(s32 v, s32 lo, s32 hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* a RISER track now: machine 44 and type 4 (the counter's bytes of a track that changed machine are old) */
static int is_riser(s32 t) {
    void *p = PROJECT;
    if (!p || t < 0 || (value(t, CM_LIX_TYPE) >> 8) != (s32)RS_TYPE)
        return 0;
    u32 snd = TRACK_SOUND((char *)p + 304, t);
    return snd && SOUND_MACHINE(snd) == CM_MACHINE;
}

typedef struct {
    u32 run, waiting, bar, s16, state, aud, phrase, start, skip, rset, bars;
} pos_t;

static pos_t pos_of(s32 t) {
    volatile const uint8_t *b = (volatile const uint8_t *)SHARED(RS_POS_OFF + RS_POS_SIZE * (u32)t);
    pos_t p;
    u32 b0 = b[0], b1 = b[1], b3 = b[3];
    p.run = b0 >> 7;
    p.waiting = (b0 >> 6) & 1;
    p.bar = b0 & 63;
    p.s16 = b1 & 15;
    p.state = (b1 >> 4) & 7;
    p.aud = b1 >> 7;
    p.phrase = b[2];
    p.start = b3 & RS_NO_START;
    p.skip = (b3 >> 6) & 1;
    p.rset = b3 >> 7;
    p.bars = b[4] ? b[4] : (u32)clampi(value(t, LIX_BARS) >> 8, 1, 64);
    return p;
}

/* ---- value texts */

static char *put_s(char *b, const char *s) {
    while (*s)
        *b++ = *s++;
    return b;
}

static char *put_u(char *b, u32 n) {
    char t[10];
    int k = 0;
    do {
        t[k++] = (char)('0' + n % 10);
        n /= 10;
    } while (n);
    while (k)
        *b++ = t[--k];
    return b;
}

static char *put_signed(char *b, s32 n) {
    if (n > 0)
        *b++ = '+';
    else if (n < 0) {
        *b++ = '-';
        n = -n;
    }
    return put_u(b, (u32)n);
}

static const char *const mode_names[4] = {"OFF", "RISE", "DOWN", "R+D"};
static const char *const sync_names[2] = {"BAR", "PHRS"};
static const char *const char_names[CH_N] = {"WASH", "REVRS", "SIREN", "LASER", "ROLL", "JET", "BITS"};
static const char *const filt_names[5] = {"AUTO", "LP", "BP", "HP", "COMB"};
static const char *const gap_names[GAP_N] = {"OFF", "1/16", "1/8", "1/4", "1/2", "1BAR"};
static const char *const drop_names[3] = {"STOP", "HIT", "BOOM"};

static int discrete(u32 id) {
    return id >= ID_DROP && id <= ID_GAP;
}

static void format(u32 id, s32 value, char *buf) {
    s32 i = clampi(value, 0, 0x7F00) >> 8;
    char *b = buf;
    switch (id) {
    case ID_PTCH:
        b = put_signed(b, (clampi(value, 0x2800, 0x5800) - 0x4000) >> 8);
        break;
    case ID_BARS:
    case ID_RISE:
        b = put_u(b, (u32)clampi(i, 1, 64));
        break;
    case ID_MODE:
        b = put_s(b, mode_names[clampi(i, 0, 3)]);
        break;
    case ID_SYNC:
        b = put_s(b, sync_names[clampi(i, 0, 1)]);
        break;
    case ID_CHAR:
        b = put_s(b, char_names[clampi(i, 0, CH_N - 1)]);
        break;
    case ID_FILT:
        b = put_s(b, filt_names[clampi(i, 0, 4)]);
        break;
    case ID_GAP:
        b = put_s(b, gap_names[clampi(i, 0, GAP_N - 1)]);
        break;
    case ID_DROP:
        b = put_s(b, drop_names[clampi(i, 0, 2)]);
        break;
    default:                                    /* colour: from the archetype */
        b = put_signed(b, i - 64);
        break;
    }
    *b = 0;
}

/* the id of a std::function's object: ids 0..504 at OBJS, 505.. at IDS_OBJ */
static u32 id_of(const void *fn, u32 field) {
    u32 a = (u32)fn - field;
    if (a >= OBJS && a < OBJS + OBJ_SIZE * 505u && (a - OBJS) % OBJ_SIZE == 0)
        return (a - OBJS) / OBJ_SIZE;
    if (a >= IDS_OBJ && (a - IDS_OBJ) % OBJ_SIZE == 0)
        return 505u + (a - IDS_OBJ) / OBJ_SIZE;
    return 0;
}

static int rs_invoke(const void *fn, s32 value, char *buf) {
    format(id_of(fn, 20), value, buf);
    return 1;
}

/* ---- drawing helpers. Rows (y) count from the top, as sp_px's. */

static void text_at(void *bm, s32 x, s32 top, const char *s) {
    SP_DRAW_TEXT(bm, SP_FONT, x, 58 - top, 0, 0, "XXXXXXXXXXXXXXXXXXXXX", "%s", s);
}

static int px_get(void *bm, int x, int y) {
    int32_t w = *(int32_t *)((uint8_t *)bm + 4), h = *(int32_t *)((uint8_t *)bm + 8);
    if (x < 0 || y < 0 || x >= w || y >= h)
        return 0;
    uint32_t wpc = *(uint32_t *)((uint8_t *)bm + 12);
    volatile uint32_t *col = *(uint32_t **)((uint8_t *)bm + 16) + (uint32_t)x * wpc;
    uint32_t m = (uint32_t)(h - 1 - y);
    return (col[m >> 5] >> (31 - (m & 31))) & 1;
}

static void invert(void *bm, int x0, int y0, int x1, int y1) {
    for (int x = x0; x <= x1; x++)
        for (int y = y0; y <= y1; y++)
            sp_px(bm, x, y, !px_get(bm, x, y));
}

static void fill(void *bm, int x0, int y0, int x1, int y1, int on) {
    for (int x = x0; x <= x1; x++)
        for (int y = y0; y <= y1; y++)
            sp_px(bm, x, y, on);
}

/* 3 x 5 digits, a row a nibble (bit 2 = left) */
static const uint8_t digits[12][5] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 3, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
    {0, 0, 0, 0, 2}, {0, 0, 7, 0, 0}};                                   /* '.', '-' */
#define DOT 10
#define DASH 11

static int big(void *bm, int x, int top, int ch, int scale, int on) {
    for (int r = 0; r < 5; r++)
        for (int c = 0; c < 3; c++)
            if (digits[ch][r] & (4 >> c))
                fill(bm, x + c * scale, top + r * scale, x + c * scale + scale - 1, top + r * scale + scale - 1, on);
    return x + 4 * scale;
}

static int big_num(void *bm, int x, int top, u32 n, int scale, int on) {
    if (n >= 10)
        x = big(bm, x, top, (int)(n / 10 % 10), scale, on);
    return big(bm, x, top, (int)(n % 10), scale, on);
}

/* ---- knob graphics: 26 x 16, bottom left corner at x, y counted from the bottom of the screen */

static int rs_gfx(const void *fn, s32 val, void *bm, s32 x, s32 y) {
    u32 id = id_of(fn, 36);
    int top = *(int32_t *)((uint8_t *)bm + 8) - 16 - y;
    char buf[8];
    if (discrete(id) || id == ID_PTCH) {
        format(id, val, buf);
        SP_DRAW_TEXT(bm, SP_FONT, x + 8, y + 5, 1, 0, "XXXX", "%s", buf);
        return 1;
    }
    /* colour: a bar from the middle (the archetype) to the value */
    s32 i = clampi(val, 0, 0x7F00) >> 8, mid = x + 13, end = x + 2 + i * 22 / 127;
    sp_hline(bm, x + 2, x + 24, top + 11, 2);
    sp_vline(bm, mid, top + 4, top + 13, 1);
    for (int r = top + 6; r <= top + 9; r++)
        sp_hline(bm, mid, end, r, 1);
    return 1;
}

/* std::function prototypes of ids 538..545 (idspace builds their objects with them: make_patch.py) */
static int nothing(void *dst, const void *src, int op) {
    (void)dst;
    (void)src;
    (void)op;
    return 0;
}

static void rs_fmt_x(const void *fn, s32 value, char *buf) {
    rs_invoke(fn, value, buf);
}

static void rs_gfx_x(const void *fn, s32 value, void *bm, s32 x, s32 y) {
    rs_gfx(fn, value, bm, x, y);
}

__attribute__((used)) const void *const rs_fmt_proto[4] __attribute__((aligned(4))) = {0, 0, (const void *)nothing,
                                                                                       (const void *)rs_fmt_x};
__attribute__((used)) const void *const rs_gfx_proto[4] __attribute__((aligned(4))) = {0, 0, (const void *)nothing,
                                                                                       (const void *)rs_gfx_x};

/* ---- pages */

static const u32 pages[3][9] = {
    {0, 0, 0, 0, ID_BARS, ID_RISE, ID_MODE, ID_SYNC, 10},
    {ID_CHAR, ID_NOIS, ID_TONE, ID_PTCH, ID_FILT, ID_FROM, ID_TO, ID_CURV, 10},
    {0, 0, 0, 0, ID_GATE, ID_GAP, ID_DROP, ID_TAIL, 10},
};

static u32 rs_record(void *view, u32 page, u32 knob) {
    (void)view;
    return knob < 9 ? pages[page < 3 ? page : 0][knob] : 0;
}

static const char *const titles[3] = {"RISER 1/3", "SOUND 2/3", "MOTION 3/3"};

static const char *rs_title(void *view, u32 page) {
    (void)view;
    return titles[page < 3 ? page : 0];
}

/* the box over knobs A..D: x 16..127, rows 13..30; the actions' labels under it, rows 32..37 */
#define TOP 13
#define BOT 30
#define LEFT 16
#define LABELS 32
static const uint8_t label_x[4] = {33, 59, 84, 110};          /* the centres of knobs A..D */

/* actions of knobs A..D */
enum { ACT_SKIP, ACT_NOW, ACT_RSET, ACT_NUDGE, ACT_SHOW, ACT_AUD };
static const uint8_t actions_of[3][4] = {{ACT_SKIP, ACT_NOW, ACT_RSET, ACT_NUDGE}, {0, 0, 0, 0},
                                         {ACT_SHOW, ACT_AUD, ACT_SKIP, ACT_NOW}};

static void labels(void *bm, u32 page, const pos_t *p) {
    static const char *const names[6] = {"SKIP", "NOW", "RSET", "NUDG", "SHOW", "AUD"};
    for (int k = 0; k < 4; k++) {
        int a = actions_of[page][k];
        const char *n = a == ACT_SHOW && SHOW_OFF ? "HIDE" : names[a];
        int on = (a == ACT_SKIP && p->skip) || (a == ACT_RSET && p->rset) || (a == ACT_AUD && p->aud) ||
                 (a == ACT_SHOW && !SHOW_OFF);
        SP_DRAW_TEXT(bm, SP_FONT, label_x[k], 58 - LABELS, 1, 0, "XXXX", "%s", n);
        if (on)
            invert(bm, label_x[k] - 10, LABELS - 1, label_x[k] + 9, LABELS + 5);
    }
}

/* page 1/3: the counter */
static void counter(void *bm, s32 t) {
    pos_t p = pos_of(t);
    u32 knob_bars = (u32)clampi(value(t, LIX_BARS) >> 8, 1, 64), bars = p.run ? p.bars : knob_bars;
    char line[24], *b;
    sp_clear(bm, LEFT, TOP, 128, BOT + 1);
    if (!p.run) {
        int x = big(bm, LEFT + 2, TOP, DASH, 3, 1);
        x = big(bm, x, TOP, DOT, 3, 1);
        big(bm, x, TOP, DASH, 3, 1);
        b = put_s(line, "/");
        b = put_u(b, bars);
        *b = 0;
        text_at(bm, 66, TOP, line);
        text_at(bm, 66, TOP + 7, p.aud ? "AUDITION" : "PLAY + TRIG");
        text_at(bm, 66, TOP + 13, p.aud ? "" : "ON STEP 1");
        return;
    }
    u32 beat = p.s16 / 4;
    if (bars >= 2 && p.bar == bars - 1) {               /* the last bar: 4 3 2 1 over the whole box */
        fill(bm, LEFT, TOP, 127, BOT, 1);
        big(bm, 62, TOP + 2, (int)(4 - beat), 3, 0);
        for (u32 k = 0; k < 4; k++)                     /* the beats still to come */
            if (k > beat)
                fill(bm, 24 + 7 * (int)k, BOT - 5, 27 + 7 * (int)k, BOT - 2, 0);
        if (p.state == RS_RISING || p.state == RS_GAP)
            fill(bm, 100, TOP + 4, 120, TOP + 6, 0);   /* a riser landing */
        if (p.skip)
            fill(bm, 100, BOT - 6, 120, BOT - 4, 0);
        return;
    }
    int x = big_num(bm, LEFT + 2, TOP, p.bar + 1, 3, 1);
    x = big(bm, x, TOP, DOT, 3, 1);
    big(bm, x, TOP, (int)beat + 1, 3, 1);
    b = put_s(line, "/");
    b = put_u(b, bars);
    if (knob_bars != bars) {
        b = put_s(b, " >");
        b = put_u(b, knob_bars);
    }
    *b = 0;
    text_at(bm, 66, TOP, line);
    b = put_s(line, "PH ");
    b = put_u(b, p.phrase);
    b = put_s(b, "  -");
    b = put_u(b, bars - p.bar);
    *b = 0;
    text_at(bm, 66, TOP + 7, line);
    static const char *const states[6] = {"", "WAIT", "RISE", "GAP", "DOWN", ""};
    if (p.state < 6 && states[p.state][0])
        text_at(bm, 106, TOP, states[p.state]);
    for (u32 k = 0; k < 4; k++)                         /* the beats (after the texts: they clear their box) */
        fill(bm, 106 + 5 * (int)k, TOP + 9, 108 + 5 * (int)k, TOP + 11, k <= beat);
    /* the phrase: a bar of two rows, the bar lines cut into it; the riser's span over it */
    u32 total = bars * 16, now = p.bar * 16 + p.s16;
    int fill_to = LEFT + (int)(now * 111 / total);
    for (int xx = LEFT; xx <= 127; xx++) {
        int on = xx <= fill_to || (xx & 1);
        sp_px(bm, xx, BOT - 1, on);
        sp_px(bm, xx, BOT, on);
    }
    if (bars <= 32)
        for (u32 k = 1; k < bars; k++) {
            int xb = LEFT + (int)(k * 16 * 111 / total);
            sp_px(bm, xb, BOT - 1, 0);
            sp_px(bm, xb, BOT, 0);
        }
    if (p.start != RS_NO_START && p.start < bars)
        sp_hline(bm, LEFT + (int)(p.start * 16 * 111 / total), 127, BOT - 2, 1);
}

/* page 3/3: around the downbeat, as the engine shapes it: the riser's level along CURV with GATE's holes, the sweep
 * (FROM to TO) dashed over it, GAP hatched, DROP's mark, then the tail or the downlifter; bar lines below, and where
 * the counter is */
static s32 shape(s32 p, s32 curve) {
    s32 p2 = (p * p) >> 15, p3 = (p2 * p) >> 15, sq = (p * (65536 - p)) >> 15;
    if (curve < 64)
        return p + (((sq - p) * ((64 - curve) * 512)) >> 15);
    return p + (((p3 - p) * ((curve - 64) * 520)) >> 15);
}

static void motion(void *bm, s32 t) {
    s32 ch = clampi(value(t, LIX_CHAR) >> 8, 0, CH_N - 1), mode = clampi(value(t, LIX_MODE) >> 8, 0, 3);
    s32 gap = clampi(value(t, LIX_GAP) >> 8, 0, GAP_N - 1), drop = clampi(value(t, LIX_DROP) >> 8, 0, 2);
    s32 bars = clampi(value(t, LIX_BARS) >> 8, 1, 64), rise = clampi(value(t, LIX_RISE) >> 8, 1, 64);
    const rs_arch_t *a = &rs_arch[ch];
    s32 knob = (value(t, LIX_GATE) >> 8) - 64, gate = clampi(a->gate + 2 * knob, 0, 127);
    s32 tail = clampi(a->tail + (value(t, LIX_TAIL) >> 8) - 64, 0, 127);
    s32 curve = clampi(a->curve + (value(t, LIX_CURV) >> 8) - 64, 0, 127);
    s32 from = a->from + (((value(t, LIX_FROM) >> 8) - 64) * 3) / 4, to = a->to + (((value(t, LIX_TO) >> 8) - 64) * 3) / 4;
    s32 r16 = (rise > bars ? bars : rise) * 16;
    int riser = mode == MODE_RISE || mode == MODE_RD, down = mode == MODE_DOWN || mode == MODE_RD;
    s32 pre = riser ? r16 : 4, post = down ? (mode == MODE_RD ? r16 : r16) : 8, w16 = pre + post;
    int width = 127 - LEFT, drop_x = LEFT + (int)(pre * width / w16), top = TOP + 1, base = BOT - 2, h = base - top;
    int gap_x = drop_x - (int)(rs_gap16[gap] * width / w16);
    sp_clear(bm, LEFT, TOP, 128, BOT + 1);
    for (s32 k16 = -pre; k16 <= post; k16 += 16) {      /* bar lines */
        int xb = drop_x + (int)(k16 * width / w16);
        if (xb >= LEFT && xb <= 127)
            sp_vline(bm, xb, base + 1, BOT, 1);
    }
    sp_hline(bm, LEFT, 127, base + 1, 2);
    if (riser) {
        for (int x = LEFT; x < gap_x; x++) {
            s32 p = (x - LEFT) * 32768 / (gap_x - LEFT > 0 ? gap_x - LEFT : 1), lev = shape(p, curve);
            for (int k = 1; k < a->amp; k++)
                lev = (lev * p) >> 15;
            int y = base - (int)(lev * h >> 15);
            /* GATE: the 16th grid under the riser, holes where it closes (period 4, 2, 1, 1/2 of a 16th) */
            s32 pos16x8 = (x - LEFT) * pre * 8 / (drop_x - LEFT), q = (p * 4) >> 15, per8 = 32 >> (q > 3 ? 3 : q);
            int closed = gate > 40 && (pos16x8 % per8) >= per8 / 2;
            if (!closed)
                sp_vline(bm, x, y, base, 2);
            sp_px(bm, x, y, 1);
            s32 sw = from + ((to - from) * shape(p, curve) >> 15);    /* the sweep, -48..+84 semitones */
            if (x % 3 == 0)
                sp_px(bm, x, base - (int)((sw + 48) * h / 132), 1);
        }
        for (int x = gap_x; x < drop_x; x++)            /* GAP */
            for (int y = top; y <= base; y += 2)
                sp_px(bm, x, y + (x & 1), 1);
    }
    sp_vline(bm, drop_x, TOP, base, 1);                 /* the downbeat, DROP's mark */
    if (drop == DROP_STOP) {
        sp_hline(bm, drop_x - 2, drop_x + 2, TOP, 1);
    } else if (drop == DROP_HIT) {
        for (int k = 1; k <= 3; k++) {
            sp_px(bm, drop_x + k, TOP + 3 - k, 1);
            sp_px(bm, drop_x + k, TOP + 3, 1);
            sp_px(bm, drop_x + k, TOP + 3 + k, 1);
        }
    } else {
        static const int8_t ring[8][2] = {{0, -2}, {1, -2}, {2, -1}, {2, 0}, {1, 1}, {0, 1}, {-1, 0}, {-1, -1}};
        for (int k = 0; k < 8; k++)
            sp_px(bm, drop_x + 3 + ring[k][0], TOP + 3 + ring[k][1], 1);
    }
    if (down) {
        for (int x = drop_x + 1; x <= 127; x++) {
            s32 p = (x - drop_x) * 32768 / (127 - drop_x), lev = 32768 - shape(p, curve);
            sp_px(bm, x, base - (int)(lev * h >> 15), 1);
            if (x % 3 == 0)
                sp_px(bm, x, base - (int)((to + ((from - to) * shape(p, curve) >> 15) + 48) * h / 132), 1);
        }
    } else {
        int len = 2 + (int)tail * (127 - drop_x) / 127;  /* the tail */
        for (int x = drop_x + 1; x <= 127 && x <= drop_x + len; x++)
            sp_px(bm, x, base - h * (drop_x + len - x) * (drop_x + len - x) / (len * len), 1);
    }
    pos_t ps = pos_of(t);                               /* where the counter is */
    if (ps.run) {
        s32 now = (s32)(ps.bar * 16 + ps.s16), left16 = (s32)ps.bars * 16 - now, at = 9999;
        if (left16 <= pre)
            at = -left16;
        else if (now < post)
            at = now;
        if (at != 9999) {
            int xp = drop_x + (int)(at * width / w16);
            for (int y = TOP; y <= BOT; y += 2)
                sp_px(bm, xp, y, 1);
        }
    }
}

/* the page drawn in this frame (rs_draw), the one drawn in the frame before (rs_overlay closes each frame) */
static s32 page_now = -1, page_track = -1, page_shown = -1, shown_track = -1;
static int dirty;

static void rs_draw(void *view, void *bm, u32 page) {
    (void)view;
    s32 t = active_track();
    if (t < 0)
        return;
    page_now = (s32)page;
    page_track = t;
    pos_t p = pos_of(t);
    if (page == 0) {
        counter(bm, t);
        labels(bm, 0, &p);
    } else if (page == 2) {
        motion(bm, t);
        labels(bm, 2, &p);
    }
}

/* ---- sfcore: the small counter on every screen, the knobs A..D, the redraws */

static s32 overlay_track(void) {
    for (s32 t = 0; t < 8; t++)
        if (pos_of(t).run && is_riser(t))
            return t;
    return -1;
}

#define OV_X 101
static void mini(void *bm, s32 t) {
    pos_t p = pos_of(t);
    u32 beat = p.s16 / 4;
    if (p.bars >= 2 && p.bar == p.bars - 1) {           /* the last bar: larger, the beat's digit, a flash */
        int lit = (p.s16 & 3) < 2;
        fill(bm, OV_X - 6, 0, 127, 14, lit);
        if (!lit) {
            sp_hline(bm, OV_X - 6, 127, 0, 1);
            sp_hline(bm, OV_X - 6, 127, 14, 1);
            sp_vline(bm, OV_X - 6, 0, 14, 1);
            sp_vline(bm, 127, 0, 14, 1);
        }
        big(bm, OV_X + 7, 2, (int)(4 - beat), 2, !lit);
        return;
    }
    char line[8], *b = put_u(line, p.bar + 1);
    *b++ = '.';
    b = put_u(b, beat + 1);
    *b = 0;
    fill(bm, OV_X, 0, 127, 8, 0);
    sp_hline(bm, OV_X, 127, 8, 2);
    sp_vline(bm, OV_X, 0, 8, 1);
    SP_DRAW_TEXT(bm, SP_FONT, OV_X + 3, 58 - 1, 0, 0, "XXXXX", "%s", line);
    int x1 = OV_X + 1 + (int)((p.bar * 16 + p.s16) * 25 / (p.bars * 16));
    sp_hline(bm, OV_X + 1, x1, 8, 1);                   /* the phrase */
    if (p.state == RS_RISING || p.state == RS_GAP)
        sp_vline(bm, 126, 1, 6, 1);                     /* a riser playing */
}

static uint8_t busy[4], quiet[4];

static void rs_overlay(void *bm, void *ctrl) {
    (void)ctrl;
    if (page_now != page_shown)                         /* another page: a new turn on each knob */
        for (int k = 0; k < 4; k++)
            busy[k] = 0;
    page_shown = page_now;
    shown_track = page_track;
    page_now = -1;
    if (page_shown == 0 || SHOW_OFF)
        return;
    s32 t = overlay_track();
    if (t >= 0)
        mini(bm, t);
}

/* the track whose counter is on the screen, -1 none */
static s32 watched(void) {
    if (page_shown == 0 || page_shown == 2)
        return shown_track;
    return SHOW_OFF ? -1 : overlay_track();
}

static u32 last_key = 0xFFFFFFFFu;

static void rs_tick(void *ctrl) {
    for (int k = 0; k < 4; k++)                         /* a knob's turn is over after a few quiet ticks */
        if (busy[k] && ++quiet[k] > 6)
            busy[k] = 0;
    s32 t = watched();
    u32 key = 0xFFFFFFFEu;
    if (t >= 0) {
        volatile const uint8_t *b = (volatile const uint8_t *)SHARED(RS_POS_OFF + RS_POS_SIZE * (u32)t);
        u32 b0 = b[0], b1 = b[1], bars = b[4], last = bars >= 2 && (b0 & 63) == bars - 1;
        key = b0 | (b1 & (last ? 0xFE : 0xFC)) << 8 | (u32)b[3] << 16 | (u32)t << 24;
    }
    if (key != last_key || dirty) {
        last_key = key;
        dirty = 0;
        ((uint8_t *)ctrl)[0x20] = 1;
    }
}

static void act(s32 t, int a, int right) {
    volatile uint8_t *b = (volatile uint8_t *)SHARED(RS_ACT_OFF + RS_ACT_SIZE * (u32)t);
    switch (a) {
    case ACT_SKIP:
        b[0] = (uint8_t)(b[0] + 0x10);
        break;
    case ACT_NOW:
        b[0] = (uint8_t)((b[0] & 0xF0) | ((b[0] + 1) & 0x0F));
        break;
    case ACT_RSET:
        b[1] = (uint8_t)(b[1] + 0x10);
        break;
    case ACT_AUD:
        b[1] = (uint8_t)((b[1] & 0xF0) | ((b[1] + 1) & 0x0F));
        break;
    case ACT_NUDGE:
        b[2] = (uint8_t)(b[2] + (right ? 1 : -1));
        break;
    case ACT_SHOW:
        SHOW_OFF = (uint8_t)!right;
        break;
    }
    dirty = 1;
}

static u32 be32(const void *p) {
    const uint8_t *b = (const uint8_t *)p;
    return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
}

/* encoder event (+12 encoder 1..8, +16 steps): knobs A..D of pages 1 and 3, one action a turn */
static int rs_enc(void *brain, void *ev) {
    (void)brain;
    u32 enc = be32((uint8_t *)ev + 12);
    s32 steps = (s32)be32((uint8_t *)ev + 16);
    if ((page_shown != 0 && page_shown != 2) || enc < 1 || enc > 4 || !steps)
        return 0;
    s32 t = active_track();
    if (t < 0 || t != shown_track)
        return 0;
    int k = (int)enc - 1;
    quiet[k] = 0;
    if (!busy[k]) {
        busy[k] = 1;
        act(t, actions_of[page_shown][k], steps > 0);
    }
    return 1;
}

static int rs_init(const void *api) {
    (void)api;
    return 0;
}

struct sub {
    u32 event;
    void (*callback)(void);
};
struct module {
    const char *name;
    int (*init)(const void *);
    const struct sub *subs;
    u32 count;
};
static const struct sub subs[] = {
    {3, (void (*)(void))rs_enc},                        /* ST_EV_ENC */
    {1, (void (*)(void))rs_overlay},                    /* ST_EV_DRAW */
    {0, (void (*)(void))rs_tick}};                      /* ST_EV_TICK */
__attribute__((used)) const struct module rs_module = {"RISER", rs_init, subs, 3};

/* ---- once per audio block: the sequencer's state to the voice CPU */
static void rs_block(void) {
    *(volatile u32 *)SHARED(RS_RUN_OFF) = SEQ_RUNNING() ? 1u : 0u;
}

/* ---- custom-machines: type 4 */
static const char *const names[1] = {"RISER"};

/* a sound becomes a RISER: every parameter at its start value */
static void rs_start(volatile uint16_t *w, u32 track, u32 type, int same) {
    (void)type;
    (void)same;
    for (int k = 0; k < 8; k++)
        cm_put(w, track, (int)colour[k].lix, colour[k].def);
    for (int k = 0; k < 8; k++)
        cm_put(w, track, (int)rs_xrows[k].lix, rs_xrows[k].def);
}

static const cm_client_t rs_client = {RS_TYPE, 1, names, CM_CATEGORY_CUSTOM, 3, rs_activate, rs_invoke, rs_gfx,
                                      rs_record, rs_title, rs_draw, rs_start, rs_block};

void rs_boot(void) {
    cm_register(&rs_client);
}
