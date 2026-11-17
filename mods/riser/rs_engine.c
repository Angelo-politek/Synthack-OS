/* SPDX-License-Identifier: GPL-2.0-or-later
 * RISER on the voice CPU (OS 1.42): a bar counter started by a trig, and risers, downlifters and drops of noise and
 * tone placed on it. Type 4 of mods/custom-machines: its engine 11 dispatcher calls rs_prep and rs_render for the
 * voices whose sound is a RISER (rs_entries.S, first in the blob).
 *
 * The counter: one trig starts it, then it counts 16ths from the tempo (shared RAM 0x7F0, BPM x 120, from SAMPLER's
 * block), samples x tempo at a time: 86 400 000 per 16th, exact at any tempo, no drift. A phrase is BARS bars; a new
 * BARS counts from the next phrase. It stops with the sequencer (RS_RUN_OFF, from the main CPU) and goes on through
 * mutes (the mix mutes the track, the engine runs).
 *
 * A riser ends on a phrase's downbeat: ARM schedules it RISE bars before it (late: from the next 16th, shorter),
 * LOOP every phrase. GAP silences its last 16ths, DROP plays at the downbeat, R+D and DOWN run a downlifter from it.
 * The trig's form (BARS RISE MODE TRIG CHAR FILT GAP DROP, xparams) is kept from the trig that armed it; the colour
 * knobs are read every block.
 *
 * Sound: white noise and a tone (triangle, saw or square) mixed, through a state-variable filter (LP, BP, HP) or a
 * comb; the sweep moves pitch and cutoff together, from FROM to TO along CURV; resonance rises with it; GATE chops on
 * the 16th grid, faster as it rises; BITS holds samples. No amp envelope of the OS (its HOLD ends at 10 s): the level
 * is the riser's own, AMP VOL scales the track in the mix.
 */
#include "cm.h"
#include "riser.h"

typedef int32_t s32;
typedef uint32_t u32;

#define STATE_BASE 0x80000000u
#define STATE_SIZE 0x708u
#define VOICES 8
#define BLOCK 32
#define S32(st, off) (*(volatile int32_t *)((st) + (off)))
#define TEMPO (*(volatile const u32 *)0x7F0)
#define SEQ_RUNNING (*(volatile const u32 *)RS_RUN_OFF)
#define XPAR(v, lix) (*(volatile const int16_t *)(0x700 + (v) * 16 + 2 * ((lix) - 0x36)))
#define POS(v) ((volatile uint8_t *)(RS_POS_OFF + RS_POS_SIZE * (v)))
#define SIX 86400000u                   /* one 16th, in samples x tempo (BPM x 120) */
#define COMB_N 512
#define LIM (1 << 18)

typedef struct {
    uint8_t mode, ch, filt, drop, rise, gap, trig, bars;
    s32 note;
} form_t;

typedef struct {
    /* counter */
    uint8_t run, preview, want_bars, bars;
    u32 sub, abs16, step, phrase;
    form_t cur, snd, nxt, dform;
    /* events */
    uint8_t ev, armed_next, down_armed, down;
    u32 ev_start, ev_end, ev_db, d_start, d_len;
    /* the sweep's sound */
    uint8_t sw_on, releasing, last_down, hold_n;
    s32 last_p, rel, rel_k, lev, gg, lo, bp, hold;
    u32 seed, ph, vph;
    /* the drop */
    uint8_t drop_type;
    s32 drop_env, drop_k, hp_prev;
    u32 boom_ph, boom_inc, boom_floor;
    uint16_t ci;
    int16_t comb[COMB_N];
} voice_t;

static voice_t vs[VOICES];
static int16_t colour[VOICES][8];
static uint8_t trigs[VOICES];
static int16_t notes[VOICES];

static inline s32 clamp(s32 v, s32 lo, s32 hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static int voice_index(uint8_t *st) {
    u32 i = ((u32)st - STATE_BASE) / STATE_SIZE;
    return i < VOICES ? (int)i : 0;
}

static u32 tempo(void) {
    u32 t = TEMPO;
    return t < 20 * 120 || t > 400 * 120 ? 120 * 120 : t;
}

/* ---- pitch: note (Q8 semitones) -> phase increment per sample, Q32 */
static const u32 inc0[12] = {731558, 775059, 821146, 869974, 921705, 976513,
                             1034579, 1096099, 1161276, 1230329, 1303488, 1380998};

static u32 note_inc(s32 q8) {
    q8 = clamp(q8, 0, 127 << 8);
    u32 n = (u32)q8 >> 8, frac = (u32)q8 & 0xFF;
    u32 inc = inc0[n % 12] << (n / 12);
    return inc + (inc >> 12) * ((frac * 237) >> 8);     /* 2^(f/12) ~ 1 + 0.0578 f */
}

/* decay per block (Q15) for a time constant of ms */
static s32 block_k(s32 ms) {
    s32 n = ms * 48;
    if (n < 64)
        n = 64;
    return 32768 - (s32)(1048576 / n);
}

/* TAIL 0..127 -> 5 ms .. ~2.7 s */
static s32 tail_ms(s32 t) {
    t = clamp(t, 0, 127);
    s32 base = 5 << (t / 14);
    return base + base * (t % 14) / 14;
}

/* ---- the trig's form (xparams, as set) */
static void read_form(int vi, form_t *f, s32 note) {
    f->drop = (uint8_t)clamp(XPAR(vi, LIX_DROP) >> 8, 0, 2);
    f->bars = (uint8_t)clamp(XPAR(vi, LIX_BARS) >> 8, 1, 64);
    f->rise = (uint8_t)clamp(XPAR(vi, LIX_RISE) >> 8, 1, 64);
    f->mode = (uint8_t)clamp(XPAR(vi, LIX_MODE) >> 8, 0, 3);
    f->trig = (uint8_t)clamp(XPAR(vi, LIX_TRIG) >> 8, 0, 1);
    f->ch = (uint8_t)clamp(XPAR(vi, LIX_CHAR) >> 8, 0, CH_N - 1);
    f->filt = (uint8_t)clamp(XPAR(vi, LIX_FILT) >> 8, 0, 4);
    f->gap = (uint8_t)clamp(XPAR(vi, LIX_GAP) >> 8, 0, GAP_N - 1);
    f->note = note;
}

/* colour knob as an offset from the archetype, -64..63 */
static s32 knob(int vi, int lix) {
    return clamp(colour[vi][lix - 0x12] >> 8, 0, 127) - 64;
}

static s32 tail_of(int vi, const form_t *f) {
    return clamp(rs_arch[f->ch].tail + knob(vi, LIX_TAIL), 0, 127);
}

/* ---- events */

static u32 total16(const voice_t *v) {
    return (u32)v->bars * 16;
}

static u32 phrase_end(const voice_t *v) {
    return v->abs16 - v->step + total16(v);
}

static u32 rise16(const form_t *f, u32 bars) {
    return (f->rise > bars ? bars : f->rise) * 16u;
}

static void start_sweep(voice_t *v) {
    if (!v->sw_on) {
        v->lo = v->bp = 0;
        v->gg = 32767;
        v->lev = 0;
        v->hold_n = 0;
    }
    v->sw_on = 1;
    v->releasing = 0;
    v->rel = 32767;
}

static void release(voice_t *v, s32 ms) {
    if (!v->sw_on)
        return;
    s32 k = block_k(ms);
    if (!v->releasing || k < v->rel_k)
        v->rel_k = k;
    v->releasing = 1;
}

static void fire_drop(voice_t *v, int vi, const form_t *f) {
    s32 ms = tail_ms(tail_of(vi, f));
    if (f->drop == DROP_HIT) {
        v->drop_type = DROP_HIT;
        v->drop_env = 32767;
        v->drop_k = block_k(ms);
    } else if (f->drop == DROP_BOOM) {
        v->drop_type = DROP_BOOM;
        v->drop_env = 32767;
        v->drop_k = block_k(2 * ms + 60);
        v->boom_ph = 0;
        v->boom_inc = note_inc((f->note - 24) << 8);
        v->boom_floor = v->boom_inc / 3 * 2;
    }
}

static void start_down(voice_t *v, const form_t *f) {
    v->snd = *f;
    v->down = 1;
    v->d_start = v->abs16;
    v->d_len = rise16(f, v->bars);
    start_sweep(v);
}

/* a riser that ends on the next downbeat; too late for any: the one after */
static void arm(voice_t *v, const form_t *f) {
    u32 db = phrase_end(v), now = v->abs16, start = db - rise16(f, v->bars);
    if (v->down && (s32)(v->d_start + v->d_len - start) > 0)
        start = v->d_start + v->d_len;                  /* after the downlifter */
    if ((s32)(start - now) < 0)
        start = now + 1;                                /* late: from the next 16th, shorter */
    if ((s32)(db - start) < 2) {
        v->armed_next = 1;
        v->nxt = *f;
        return;
    }
    u32 len = db - start, gap = rs_gap16[f->gap];
    if (gap >= len)
        gap = len - 1;
    v->snd = *f;
    v->ev = RS_ARMED;
    v->ev_start = start;
    v->ev_db = db;
    v->ev_end = db - gap;
}

static void kill(voice_t *v, s32 ms) {
    v->ev = RS_IDLE;
    v->armed_next = 0;
    v->down_armed = 0;
    v->down = 0;
    release(v, ms);
}

static void downbeat(voice_t *v, int vi) {
    v->phrase++;
    v->bars = v->want_bars;
    if (v->ev == RS_RISING || v->ev == RS_GAP) {
        fire_drop(v, vi, &v->snd);
        if (v->ev == RS_RISING)
            release(v, tail_ms(tail_of(vi, &v->snd)));
        v->ev = RS_IDLE;
        if (v->snd.mode == MODE_RD)
            start_down(v, &v->snd);
    } else if (v->ev == RS_ARMED) {
        v->ev = RS_IDLE;
    }
    if (v->down_armed) {
        v->down_armed = 0;
        fire_drop(v, vi, &v->dform);
        start_down(v, &v->dform);
    }
    if (v->armed_next) {
        v->armed_next = 0;
        arm(v, &v->nxt);
    }
}

/* the riser's own schedule, on each 16th and at a trig */
static void advance_events(voice_t *v) {
    if (v->cur.mode == MODE_LOOP && v->ev == RS_IDLE && !v->armed_next &&
        v->step == total16(v) - rise16(&v->cur, v->bars))
        arm(v, &v->cur);
    if (v->ev == RS_ARMED && (s32)(v->abs16 - v->ev_start) >= 0) {
        v->ev = RS_RISING;
        v->down = 0;
        start_sweep(v);
    }
    if (v->ev == RS_RISING && v->ev_end != v->ev_db && (s32)(v->abs16 - v->ev_end) >= 0) {
        v->ev = RS_GAP;
        release(v, 1);
    }
    if (v->down && (s32)(v->abs16 - (v->d_start + v->d_len)) >= 0) {
        v->down = 0;
        release(v, 8);
    }
}

static void on16(voice_t *v, int vi) {
    v->abs16++;
    v->step++;
    if (v->step >= total16(v)) {
        v->step = 0;
        downbeat(v, vi);
    }
    advance_events(v);
}

/* a new counter, phrase 1 */
static void begin(voice_t *v, const form_t *f, u32 step) {
    v->run = 1;
    v->phrase = 1;
    v->bars = v->want_bars = f->bars;
    v->sub = 0;
    v->step = step;
}

static void on_trig(voice_t *v, int vi) {
    form_t f;
    read_form(vi, &f, notes[vi]);
    v->cur = f;
    if (!SEQ_RUNNING) {                                 /* sequencer stopped: one riser to hear, then stop */
        kill(v, 2);
        v->preview = 1;
        if (f.mode == MODE_DOWN) {
            begin(v, &f, 0);
            fire_drop(v, vi, &f);
            start_down(v, &f);
        } else {
            begin(v, &f, (u32)f.bars * 16 - rise16(&f, f.bars));
            arm(v, &f);
            advance_events(v);
        }
        return;
    }
    if (f.trig == TRIG_RESTART) {
        u32 total = total16(v);
        if (v->run && !v->preview && v->step + 1 >= total) {           /* our downbeat, a moment early */
            v->abs16 += total - v->step;
            v->step = 0;
            downbeat(v, vi);
        } else if (!(v->run && !v->preview && v->step == 0)) {       /* not just after it: a new phrase 1 */
            kill(v, 1);
            v->phrase = 1;
            v->step = 0;
        }
        v->run = 1;
        v->preview = 0;
        v->sub = 0;
        v->bars = v->want_bars = f.bars;
        advance_events(v);
        return;
    }
    /* ARM */
    if (!v->run) {
        v->preview = 0;
        if (f.mode == MODE_DOWN) {
            begin(v, &f, 0);
            fire_drop(v, vi, &f);
            start_down(v, &f);
        } else {
            begin(v, &f, (u32)f.bars * 16 - rise16(&f, f.bars));
            arm(v, &f);
            advance_events(v);
        }
        return;
    }
    if (f.mode == MODE_DOWN) {
        if (!v->down_armed) {
            v->down_armed = 1;
            v->dform = f;
        }
    } else if (v->ev == RS_GAP) {
        v->armed_next = 1;
        v->nxt = f;
    } else if (v->ev == RS_IDLE && !v->armed_next) {
        arm(v, &f);
        advance_events(v);
    }
}

/* ---- sound */

/* progress Q15 over len 16ths from start */
static s32 progress(const voice_t *v, u32 start, u32 len) {
    if (!len)
        return 32768;
    s32 s16 = (s32)(v->abs16 - start);
    if (s16 < 0)
        return 0;
    s32 p = (s32)((((u32)s16 << 15) + v->sub / 2637u) / len);
    return p > 32768 ? 32768 : p;
}

/* CURV: below 64 fast then slow, above slow then fast */
static s32 shape(s32 p, s32 curve) {
    s32 p2 = (p * p) >> 15, p3 = (p2 * p) >> 15, sq = (p * (65536 - p)) >> 15;
    if (curve < 64)
        return p + (((sq - p) * ((64 - curve) * 512)) >> 15);
    return p + (((p3 - p) * ((curve - 64) * 520)) >> 15);
}

static s32 power(s32 p, int n) {
    s32 r = p;
    while (--n > 0)
        r = (r * p) >> 15;
    return r;
}

static inline s32 wave(u32 ph, int w) {
    if (w == 1)
        return (s32)ph >> 17;
    if (w == 2)
        return ph & 0x80000000u ? -16384 : 16384;
    s32 x = (s32)ph >> 15;
    return ((x < 0 ? -x : x) - 32768) >> 1;
}

static inline int gate_on(int idx, u32 s16, u32 ss) {
    switch (idx) {
    case 0:
        return (s16 & 3) < 2;
    case 1:
        return (s16 & 1) == 0;
    case 2:
        return ss < SIX / 2;
    default:
        return ss < SIX / 4 || (ss >= SIX / 2 && ss < SIX / 4 * 3);
    }
}

s32 rs_acc[BLOCK];                         /* the block before the OS (tests read it) */

static void sweep_block(voice_t *v, int vi, u32 t) {
    const form_t *f = &v->snd;
    const rs_arch_t *a = &rs_arch[f->ch];
    int down = v->last_down;
    s32 p = v->last_p;
    if (!v->releasing) {
        if (v->ev == RS_RISING) {
            p = progress(v, v->ev_start, v->ev_end - v->ev_start);
            down = 0;
        } else if (v->down) {
            p = progress(v, v->d_start, v->d_len);
            down = 1;
        }
        v->last_p = p;
        v->last_down = (uint8_t)down;
    }
    s32 noise = clamp(a->noise + 2 * knob(vi, LIX_NOIS), 0, 127);
    s32 tone = clamp(a->tone + 2 * knob(vi, LIX_TONE), 0, 127);
    s32 from = (a->from << 8) + knob(vi, LIX_FROM) * 192, to = (a->to << 8) + knob(vi, LIX_TO) * 192;
    s32 curve = clamp(a->curve + knob(vi, LIX_CURV), 0, 127);
    s32 gate = clamp(a->gate + 2 * knob(vi, LIX_GATE), 0, 127) * 258;
    s32 ptch = colour[vi][LIX_PTCH - 0x12] - 0x4000;
    int filt = f->filt == FILT_AUTO ? a->filt : f->filt;

    s32 sh = shape(p, curve);
    s32 s = down ? to + (((from - to) * sh) >> 15) : from + (((to - from) * sh) >> 15);
    s32 lev1 = down ? power(32768 - p, a->amp) : 1000 + ((power(p, a->amp) * 31767) >> 15);
    s32 vib = 0;
    if (a->vib) {
        v->vph += (u32)(2 + ((8 * p) >> 15)) * 89478u * BLOCK;
        s32 tri = wave(v->vph, 0) * 2;                  /* +-32768 */
        vib = (tri * ((a->vib * (300 + ((700 * p) >> 15))) >> 7)) >> 15;     /* up to ~2 semitones, Q8 */
    }
    s32 note = f->note << 8;
    u32 inc = note_inc(note + ptch + s + vib);
    u32 cinc = note_inc(note + s + (a->coff << 8));
    s32 res = a->res0 + (((a->res1 - a->res0) * p) >> 15);
    s32 fc = clamp((s32)(((cinc >> 16) * 25736u) >> 16), 4, 5600), q = 8192 - res * 62;
    s32 comp = 4096 + (5600 - fc) * 3;
    s32 trim = a->trim;
    s32 L = clamp((s32)(0xFFFFFFFFu / (inc | 1)), 2, COMB_N - 1), fb = res * 240;
    int gidx = (p * 4) >> 15;
    gidx = gidx > 3 ? 3 : gidx;
    if (down)
        gidx = 3 - gidx;
    s32 hold = a->crush ? 1 + (((down ? p : 32768 - p) * 15) >> 15) : 1;

    s32 lev0 = v->lev, rel0 = v->rel, rel1 = rel0;
    if (v->releasing)
        rel1 = (rel0 * v->rel_k) >> 15;
    v->lev = lev1;
    v->rel = rel1;
    u32 seed = v->seed, ph = v->ph, ss = v->sub, s16 = v->step;
    s32 lo = v->lo, bp = v->bp, gg = v->gg;
    for (int k = 0; k < BLOCK; k++) {
        seed = seed * 1664525u + 1013904223u;
        s32 n = (s32)seed >> 17;
        ph += inc;
        s32 x = (n * noise + wave(ph, a->wave) * tone) >> 7;
        if (hold > 1) {
            if (v->hold_n == 0) {
                v->hold = x;
                v->hold_n = (uint8_t)hold;
            }
            v->hold_n--;
            x = v->hold;
        }
        s32 y;
        if (filt == FILT_COMB) {
            uint16_t ci = v->ci;
            y = clamp((x >> 2) + ((fb * v->comb[(ci - L) & (COMB_N - 1)]) >> 15), -32767, 32767);
            v->comb[ci] = (int16_t)y;
            v->ci = (ci + 1) & (COMB_N - 1);
        } else {
            lo = clamp(lo + ((fc * bp) >> 12), -LIM, LIM);
            s32 hp = x - lo - ((q * bp) >> 12);
            bp = clamp(bp + ((fc * clamp(hp, -LIM, LIM)) >> 12), -LIM, LIM);
            y = filt == FILT_LP ? lo : filt == FILT_BP ? ((bp >> 2) * q) >> 10 : hp;
            if (filt != FILT_HP)                        /* a closed filter keeps its level */
                y = (clamp(y, -65535, 65535) * comp) >> 12;
        }
        if (gate) {
            ss += t;
            if (ss >= SIX) {
                ss -= SIX;
                s16++;
            }
            s32 target = gate_on(gidx, s16, ss) ? 32767 : 32767 - gate;
            gg += (target - gg) >> 5;
            y = (clamp(y, -LIM, LIM) * (gg >> 3)) >> 12;
        }
        s32 lv = lev0 + (((lev1 - lev0) * k) >> 5), rl = rel0 + (((rel1 - rel0) * k) >> 5);
        y = (clamp((y * trim) >> 5, -65535, 65535) * lv) >> 15;
        rs_acc[k] = (y * rl) >> 15;
    }
    v->seed = seed;
    v->ph = ph;
    v->lo = lo;
    v->bp = bp;
    v->gg = gg;
    if (v->releasing && rel1 < 300) {
        v->sw_on = 0;
        v->releasing = 0;
    }
}

static void drop_block(voice_t *v) {
    s32 e0 = v->drop_env, e1 = (e0 * v->drop_k) >> 15;
    u32 seed = v->seed;
    for (int k = 0; k < BLOCK; k++) {
        s32 e = e0 + (((e1 - e0) * k) >> 5), y;
        if (v->drop_type == DROP_HIT) {
            seed = seed * 1664525u + 1013904223u;
            s32 n = (s32)seed >> 17;
            y = n - v->hp_prev;
            v->hp_prev = n;
        } else {
            v->boom_ph += v->boom_inc;
            s32 x = (s32)v->boom_ph >> 16;
            y = (x * (32768 - (x < 0 ? -x : x))) >> 13;
        }
        rs_acc[k] += (clamp(y, -32767, 32767) * e) >> 15;
    }
    v->seed = seed;
    if (v->drop_type == DROP_BOOM)                      /* the pitch falls to 2/3 */
        v->boom_inc -= (v->boom_inc - v->boom_floor) >> 5;
    v->drop_env = e1 < 20 ? 0 : e1;
}

static void publish(const voice_t *v, int vi) {
    volatile uint8_t *o = POS(vi);
    u32 bar = v->step / 16, start = 0xFF;
    if (v->ev != RS_IDLE) {
        u32 first = v->abs16 - v->step;
        if ((s32)(v->ev_start - first) >= 0)
            start = (v->ev_start - first) / 16;
    }
    int state = v->ev == RS_ARMED ? RS_ARMED : v->ev == RS_RISING ? RS_RISING : v->ev == RS_GAP ? RS_GAP
              : v->down ? RS_DOWN : (v->sw_on || v->drop_env) ? RS_TAIL : RS_IDLE;
    int armed = v->ev == RS_ARMED || v->armed_next || v->down_armed;
    o[0] = (uint8_t)((v->run ? 0x80 : 0) | (armed ? 0x40 : 0) | (bar & 63));
    o[1] = (uint8_t)((v->step & 15) | state << 4 | (v->preview ? 0x80 : 0));
    o[2] = (uint8_t)v->phrase;
    o[3] = (uint8_t)start;
    o[4] = v->bars;
}

void rs_prep(int32_t pitch, uint8_t *st, uint8_t *params) {
    int vi = voice_index(st);
    for (int k = 0; k < 8; k++)
        colour[vi][k] = *(volatile int16_t *)(params + 2 * (0x12 + k));
    if (S32(st, 0x38)) {
        trigs[vi] = 1;
        notes[vi] = (int16_t)(pitch >> 16);
    }
}

void rs_render(int32_t *out, uint8_t *st) {
    int vi = voice_index(st);
    voice_t *v = &vs[vi];
    u32 t = tempo();
    if (!v->seed)
        v->seed = 0x2545F491u + (u32)vi * 0x9E3779B9u;
    if (v->run && !v->preview && !SEQ_RUNNING) {        /* stop */
        v->run = 0;
        kill(v, 10);
    }
    if (trigs[vi]) {
        trigs[vi] = 0;
        on_trig(v, vi);
    }
    if (v->run)
        v->want_bars = (uint8_t)clamp(XPAR(vi, LIX_BARS) >> 8, 1, 64);
    if (v->sw_on || v->drop_env) {
        for (int k = 0; k < BLOCK; k++)
            rs_acc[k] = 0;
        if (v->sw_on)
            sweep_block(v, vi, t);
        if (v->drop_env)
            drop_block(v);
        for (int k = 0; k < BLOCK; k++)
            out[k] = clamp(rs_acc[k], -32767, 32767) << 16;
    } else {
        for (int k = 0; k < BLOCK; k++)
            out[k] = 0;
    }
    if (v->run) {
        v->sub += BLOCK * t;
        if (v->sub >= SIX) {
            v->sub -= SIX;
            on16(v, vi);
        }
        if (v->preview && v->ev == RS_IDLE && !v->down && !v->armed_next && !v->down_armed && !v->sw_on &&
            !v->drop_env)
            v->run = v->preview = 0;
    }
    publish(v, vi);
}
