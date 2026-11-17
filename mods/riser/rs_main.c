/* SPDX-License-Identifier: GPL-2.0-or-later
 * RISER on the main CPU (OS 1.42): type 4 of mods/custom-machines, in its CUSTOM section.
 *
 * - Parameters: the colour on descriptors 497..504 (rewritten by rs_activate while a RISER track is shown, on the
 *   logical indices SAMPLER gives them), the form on ids 538..545 (idspace, xparams 0x36..0x3D; make_patch.py writes
 *   their descriptors from rs_xrows). riser.h has the list.
 * - Three SYN pages (syn-pages through the host): 1/3 the counter over knobs A..D, BARS RISE MODE TRIG; 2/3 the sound;
 *   3/3 the riser's shape over knobs A..D, GATE GAP DROP TAIL.
 * - The counter comes from the voice CPU (shared RAM 0x7C8, riser.h); rs_block tells it whether the sequencer runs
 *   (0x7F4) and redraws the page on each beat while it is shown.
 */
#include "cm.h"
#include "synpages.h"
#include "riser.h"

typedef uint32_t u32;
typedef int32_t s32;

#define OBJS 0x41BA0A24u                    /* per-parameter objects of ids 0..504, 84 B */
#define OBJ_SIZE 84u
/* DESC: the descriptor table the OS reads (idspace's copy); IDS_OBJ: idspace's objects of ids 505.. */
#define PROJECT (*(void *const volatile *)0x444E23F4u)
#define GET_TRACK ((s32 (*)(void *))0x4001FF74u)
#define SEQ_RUNNING ((s32 (*)(void))0x4008B838u)     /* the sequencer is playing (as mods/perf-fx) */
#define SHARED(off) (0x10000000u + (off))
#define UI_ROOT (*(uint8_t *const volatile *)0x444E2334u)
#define UI_DIRTY 96

typedef struct {
    u32 owner, lix, min, max, def, r5, midi, cc, id, flags;
    const char *longname, *group, *shortname;
} desc_t;

#define ROW(id) ((volatile desc_t *)(DESC + 52u * (id)))

static const char group[] = "RISR";

/* ---- parameters */

enum { ID_NOIS = 497, ID_TONE, ID_PTCH, ID_CURV, ID_FROM, ID_TO, ID_GATE, ID_TAIL };
enum { ID_DROP = 538, ID_BARS, ID_RISE, ID_MODE, ID_TRIG, ID_CHAR, ID_FILT, ID_GAP };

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
    XROW(ID_MODE, LIX_MODE, 0x300, 0, "Riser Mode", "MODE"),
    XROW(ID_TRIG, LIX_TRIG, 0x100, 0, "Trig Role", "TRIG"),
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

/* ---- the track shown */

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

static const char *const mode_names[4] = {"RISE", "DOWN", "R+D", "LOOP"};
static const char *const trig_names[2] = {"RSTRT", "ARM"};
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
    case ID_TRIG:
        b = put_s(b, trig_names[clampi(i, 0, 1)]);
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

/* ---- knob graphics: 26 x 16, bottom left corner at x, y counted from the bottom of the screen */

static void text_at(void *bm, s32 x, s32 top, const char *s) {           /* top: row from the top of the screen */
    SP_DRAW_TEXT(bm, SP_FONT, x, 58 - top, 0, 0, "XXXXXXXXXXXXXXXXXXXXX", "%s", s);
}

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
    {0, 0, 0, 0, ID_BARS, ID_RISE, ID_MODE, ID_TRIG, 10},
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

/* ---- drawing: rows 13..35 over knobs A..D (x 16..127), as SAMPLER's waveform */
#define TOP 13
#define BOT 35
#define LEFT 16

/* 3 x 5 digits, a row a nibble (bit 2 = left) */
static const uint8_t digits[12][5] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 3, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
    {0, 0, 0, 0, 2}, {0, 0, 7, 0, 0}};                                   /* '.', '-' */

static void vbar(void *bm, int x, int y0, int y1, int on) {
    for (int y = y0; y <= y1; y++)
        sp_px(bm, x, y, on);
}

static int big(void *bm, int x, int top, int ch, int scale, int on) {
    for (int r = 0; r < 5; r++)
        for (int c = 0; c < 3; c++)
            if (digits[ch][r] & (4 >> c))
                for (int dy = 0; dy < scale; dy++)
                    for (int dx = 0; dx < scale; dx++)
                        sp_px(bm, x + c * scale + dx, top + r * scale + dy, on);
    return x + 4 * scale;
}

static int big_num(void *bm, int x, int top, u32 n, int scale) {
    if (n >= 10)
        x = big(bm, x, top, (int)(n / 10 % 10), scale, 1);
    return big(bm, x, top, (int)(n % 10), scale, 1);
}

static s32 shown = -1;                      /* track whose counter page was drawn last, for rs_block */
static int drawn;                           /* drawn since rs_block last asked for it */

static void counter(void *bm, s32 t) {
    volatile const uint8_t *pos = (volatile const uint8_t *)SHARED(RS_POS_OFF + RS_POS_SIZE * (u32)t);
    u32 b0 = pos[0], b1 = pos[1], phrase = pos[2], start = pos[3], bars = pos[4];
    u32 run = b0 >> 7, armed = (b0 >> 6) & 1, bar = b0 & 63, s16 = b1 & 15, state = (b1 >> 4) & 7;
    u32 knob_bars = (u32)clampi(value(t, LIX_BARS) >> 8, 1, 64);
    char line[24], *b;
    if (!run || !bars)
        bars = knob_bars;
    sp_clear(bm, LEFT, TOP, 128, BOT + 1);
    if (!run) {
        int x = big(bm, LEFT + 2, TOP + 1, 11, 3, 1);
        x = big(bm, x, TOP + 1, 10, 3, 1);
        big(bm, x, TOP + 1, 11, 3, 1);
        b = put_s(line, "/");
        b = put_u(b, bars);
        *b = 0;
        text_at(bm, 66, TOP + 1, line);
        text_at(bm, 66, TOP + 8, "TRIG TO");
        text_at(bm, 66, TOP + 15, "START");
        return;
    }
    u32 beat = s16 / 4;
    if (bars >= 2 && bar == bars - 1) {                 /* the last bar: 4 3 2 1 over the whole box */
        for (int x = LEFT; x < 128; x++)
            vbar(bm, x, TOP, BOT, 1);
        big(bm, 66, TOP + 2, (int)(4 - beat), 4, 0);
        for (u32 k = 0; k < 4; k++)
            for (int dx = 0; dx < 3; dx++)
                vbar(bm, 24 + 8 * (int)k + dx, BOT - 4, BOT - 2, k > beat);
        if (armed || state == RS_RISING || state == RS_GAP)
            for (int dx = 0; dx < 3; dx++)
                vbar(bm, 110 + dx, TOP + 4, BOT - 4, 0);
        return;
    }
    int x = big_num(bm, LEFT + 2, TOP + 1, bar + 1, 3);
    x = big(bm, x, TOP + 1, 10, 3, 1);
    big(bm, x, TOP + 1, (int)beat + 1, 3, 1);
    b = put_s(line, "/");
    b = put_u(b, bars);
    if (knob_bars != bars) {
        b = put_s(b, " >");
        b = put_u(b, knob_bars);
    }
    *b = 0;
    text_at(bm, 66, TOP + 1, line);
    b = put_s(line, "PH ");
    b = put_u(b, phrase);
    b = put_s(b, "  -");
    b = put_u(b, bars - bar);
    *b = 0;
    text_at(bm, 66, TOP + 8, line);
    static const char *const states[6] = {"", "ARM", "RISE", "GAP", "DOWN", ""};
    if (state < 6 && states[state][0])
        text_at(bm, 106, TOP + 1, states[state]);
    else if (armed)
        text_at(bm, 106, TOP + 1, "ARM");
    for (u32 k = 0; k < 4; k++)                         /* the beats (after the texts: they clear their box) */
        for (int dx = 0; dx < 3; dx++)
            vbar(bm, 106 + 5 * (int)k + dx, TOP + 9, TOP + 11, k <= beat);
    /* the phrase: a bar of 112 px, the riser's span over it */
    u32 total = bars * 16, now = bar * 16 + s16;
    sp_hline(bm, LEFT, 127, BOT - 3, 1);
    sp_hline(bm, LEFT, 127, BOT, 1);
    sp_vline(bm, LEFT, BOT - 3, BOT, 1);
    sp_vline(bm, 127, BOT - 3, BOT, 1);
    int fill = LEFT + (int)(now * 111 / total);
    for (int r = BOT - 2; r < BOT; r++)
        sp_hline(bm, LEFT, fill, r, 1);
    if (bars <= 32)
        for (u32 k = 1; k < bars; k++)
            sp_px(bm, LEFT + (int)(k * 16 * 111 / total), BOT - 4, 1);
    if (start != 0xFF && start < bars)
        sp_hline(bm, LEFT + (int)(start * 16 * 111 / total), 127, BOT - 5, 2);
}

/* page 3/3: the riser's level over the phrase's end, the gap, the drop, the tail (as the engine shapes them) */
static s32 shape(s32 p, s32 curve) {
    s32 p2 = (p * p) >> 15, p3 = (p2 * p) >> 15, sq = (p * (65536 - p)) >> 15;
    if (curve < 64)
        return p + (((sq - p) * ((64 - curve) * 512)) >> 15);
    return p + (((p3 - p) * ((curve - 64) * 520)) >> 15);
}

static void motion(void *bm, s32 t) {
    s32 ch = clampi(value(t, LIX_CHAR) >> 8, 0, CH_N - 1), mode = clampi(value(t, LIX_MODE) >> 8, 0, 3);
    s32 gap = clampi(value(t, LIX_GAP) >> 8, 0, GAP_N - 1), drop = clampi(value(t, LIX_DROP) >> 8, 0, 2);
    s32 rise = clampi(value(t, LIX_RISE) >> 8, 1, 64);
    const rs_arch_t *a = &rs_arch[ch];
    s32 gate = clampi(a->gate + 2 * ((value(t, LIX_GATE) >> 8) - 64), 0, 127);
    s32 tail = clampi(a->tail + (value(t, LIX_TAIL) >> 8) - 64, 0, 127);
    s32 curve = clampi(a->curve + (value(t, LIX_CURV) >> 8) - 64, 0, 127);
    int h = BOT - TOP - 2, base = BOT - 1;
    int drop_x = mode == MODE_DOWN ? LEFT + 4 : mode == MODE_RD ? 70 : 104;
    int w = drop_x - LEFT, gw = (int)rs_gap16[gap] * w / (rise * 16);
    sp_clear(bm, LEFT, TOP, 128, BOT + 1);
    sp_hline(bm, LEFT, 127, base + 1, 2);
    if (mode != MODE_DOWN)
        for (int x = LEFT; x < drop_x - gw; x++) {    /* the riser: level along CURV, chopped by GATE */
            s32 p = (x - LEFT) * 32768 / (w - gw > 0 ? w - gw : 1), lev = shape(p, curve);
            for (int k = 1; k < a->amp; k++)
                lev = (lev * p) >> 15;
            int q = (int)((p * 4) >> 15), per = 16 >> (q > 3 ? 3 : q);
            if (gate > 64 && ((x - LEFT) % per) >= per / 2)
                continue;
            sp_vline(bm, x, base - (int)(lev * h >> 15), base, 2);
            sp_px(bm, x, base - (int)(lev * h >> 15), 1);
        }
    sp_vline(bm, drop_x, TOP, base, 1);                 /* the downbeat */
    if (drop != DROP_STOP)
        for (int k = 0; k < 3; k++)
            sp_hline(bm, drop_x + 1, drop_x + 3 - k, TOP + k, 1);
    if (mode == MODE_DOWN || mode == MODE_RD)
        for (int x = drop_x + 1; x < 128; x++) {        /* the downlifter */
            s32 p = (x - drop_x) * 32768 / (127 - drop_x), lev = 32768 - shape(p, curve);
            sp_px(bm, x, base - (int)(lev * h >> 15), 1);
        }
    else {
        int len = 2 + (int)tail / 6;                    /* the tail */
        for (int x = drop_x + 1; x < 128 && x <= drop_x + len; x++)
            sp_px(bm, x, base - h * (drop_x + len - x) / len, 1);
    }
}

static void rs_draw(void *view, void *bm, u32 page) {
    (void)view;
    s32 t = active_track();
    if (t < 0)
        return;
    if (page == 0) {
        counter(bm, t);
        shown = t;
        drawn = 1;
        return;
    }
    shown = -1;
    if (page == 2)
        motion(bm, t);
}

/* ---- once per audio block: the sequencer's state to the voice CPU, a redraw on each beat of the counter shown */
static uint8_t seen0, seen1;

static void rs_block(void) {
    *(volatile u32 *)SHARED(RS_RUN_OFF) = SEQ_RUNNING() ? 1u : 0u;
    if (shown < 0)
        return;
    volatile const uint8_t *pos = (volatile const uint8_t *)SHARED(RS_POS_OFF + RS_POS_SIZE * (u32)shown);
    uint8_t b0 = pos[0], b1 = (uint8_t)(pos[1] & 0xFC);
    if (b0 != seen0 || b1 != seen1) {
        seen0 = b0;
        seen1 = b1;
        if (!drawn) {                                   /* the last redraw did not reach the page: another view */
            shown = -1;
            return;
        }
        drawn = 0;
        uint8_t *ui = UI_ROOT;
        if (ui)
            ui[UI_DIRTY] = 1;
    }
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
