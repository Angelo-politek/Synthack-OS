/* SPDX-License-Identifier: GPL-2.0-or-later
 * RISER on the voice CPU (OS 1.42): a bar counter kept in time by one trig a phrase, and a riser (or a downlifter)
 * in every phrase, landing on the next downbeat. Type 4 of mods/custom-machines: its engine 11 dispatcher calls
 * rs_prep and rs_render for the voices whose sound is a RISER (rs_entries.S, first in the blob).
 *
 * Time: each voice counts 16ths from the tempo (shared RAM 0x7F0, BPM x 120, from SAMPLER's block), samples x tempo
 * at a time: 86 400 000 per 16th, exact at any tempo, no drift. The 16ths run always (abs16: an audition needs them
 * with the sequencer stopped); the counter (step in the phrase, phrase) only while it runs. It stops with the
 * sequencer (RS_RUN_OFF, from the main CPU) and goes on through mutes (the mix mutes the track, the engine runs).
 *
 * The trig (step 1, sequencer running): starts the counter at 1.1; then, SYNC BAR, moves it to the nearest bar line
 * (a pattern shorter than the phrase sends one a bar) and the phrase goes on; SYNC PHRS makes it phrase 1. Its
 * p-locks are the form (BARS RISE MODE SYNC CHAR FILT GAP DROP, xparams) of the next riser, which starts RISE bars
 * before the phrase's end and lands on the downbeat: GAP silences its last 16ths, DROP plays on the downbeat. DOWN
 * runs a downlifter from each downbeat, R+D one after each riser; OFF no riser. The colour knobs are read every block.
 * A trig with the sequencer stopped is an audition: a riser of RISE bars from now, the counter untouched.
 *
 * Live actions from the main CPU (knobs A-D, shared RAM 0x6E0, riser.h): SKIP the next riser, a riser NOW (shorter,
 * to the next downbeat), RSET (phrase 1 at the next bar line), NUDGE by bars, AUD (an audition).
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
#define ACT(v) ((volatile const uint8_t *)(RS_ACT_OFF + RS_ACT_SIZE * (v)))
#define SIX 86400000u                   /* one 16th, in samples x tempo (BPM x 120) */
#define COMB_N 512
#define LIM (1 << 18)

typedef struct {
    uint8_t mode, ch, filt, drop, rise, gap, sync, bars;
    s32 note;
} form_t;

typedef struct {
    /* counter */
    uint8_t run, aud, want_bars, bars;
    uint8_t skip, rset, down_mode, seen_ok;
    u32 sub, abs16, step, phrase, armed_for;
    form_t cur, snd;
    uint8_t seen[4];                    /* the actions as last seen (ACT) */
    /* events */
    uint8_t ev, down;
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
    f->sync = (uint8_t)clamp(XPAR(vi, LIX_SYNC) >> 8, 0, 1);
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

static void start_down(voice_t *v, const form_t *f, u32 len) {
    v->snd = *f;
    v->down = 1;
    v->d_start = v->abs16;
    v->d_len = len;
    start_sweep(v);
}

/* a riser from start (or the next 16th, if that is gone) landing at db; 0 when less than 1/8 is left */
static int schedule(voice_t *v, const form_t *f, u32 start, u32 db) {
    u32 now = v->abs16;
    if (v->down && (s32)(v->d_start + v->d_len - start) > 0)
        start = v->d_start + v->d_len;                  /* after the downlifter */
    if ((s32)(start - now) < 0 || (start == now && v->sub > SIX / 2))
        start = now + 1;                                /* late: from the next 16th, shorter */
    if ((s32)(db - start) < 2)
        return 0;
    u32 len = db - start, gap = rs_gap16[f->gap];
    if (gap >= len)
        gap = len - 1;
    v->snd = *f;
    v->ev = RS_ARMED;
    v->ev_start = start;
    v->ev_db = db;
    v->ev_end = db - gap;
    return 1;
}

static void kill(voice_t *v, s32 ms) {
    v->ev = RS_IDLE;
    v->down = 0;
    release(v, ms);
}

/* the riser lands: DROP, its release, R+D's downlifter */
static void land(voice_t *v, int vi) {
    fire_drop(v, vi, &v->snd);
    if (v->ev == RS_RISING)
        release(v, tail_ms(tail_of(vi, &v->snd)));
    v->ev = RS_IDLE;
    if (v->snd.mode == MODE_RD) {
        start_down(v, &v->snd, rise16(&v->snd, v->run ? v->bars : 64));
        v->down_mode = 0;
    }
}

/* a phrase begins (its downbeat): BARS as turned, DOWN's downlifter */
static void phrase_begins(voice_t *v, int vi, int first) {
    v->bars = v->want_bars;
    v->armed_for = 0;
    if (v->cur.mode == MODE_DOWN && !v->down) {
        if (!first)
            fire_drop(v, vi, &v->cur);
        start_down(v, &v->cur, rise16(&v->cur, v->bars));
        v->down_mode = 1;
    }
}

/* each 16th and after a trig or an action: the riser's states, this phrase's riser */
static void advance_events(voice_t *v, int vi) {
    if (v->ev != RS_IDLE && (s32)(v->abs16 - v->ev_db) >= 0) {
        if (v->ev == RS_ARMED)
            v->ev = RS_IDLE;
        else
            land(v, vi);
    }
    if (v->run && !v->aud && v->ev == RS_IDLE && v->armed_for != v->phrase &&
        v->step + rise16(&v->cur, v->bars) >= total16(v)) {
        v->armed_for = v->phrase;
        if (v->cur.mode == MODE_RISE || v->cur.mode == MODE_RD) {
            if (v->skip)
                v->skip = 0;
            else
                schedule(v, &v->cur, phrase_end(v) - rise16(&v->cur, v->bars), phrase_end(v));
        }
    }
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

/* one 16th later */
static void tick16(voice_t *v, int vi) {
    v->abs16++;
    if (v->run) {
        v->step++;
        if (v->step >= total16(v)) {
            v->step = 0;
            v->phrase++;
            phrase_begins(v, vi, 0);
        }
        if (v->rset && v->step % 16 == 0) {             /* RSET: phrase 1 on this bar line */
            v->rset = 0;
            if (v->step) {
                kill(v, 1);
                v->step = 0;
                phrase_begins(v, vi, 1);
            }
            v->phrase = 1;
        }
    }
    advance_events(v, vi);
}

static void begin(voice_t *v, int vi) {
    v->run = 1;
    v->phrase = 1;
    v->step = 0;
    v->sub = 0;
    v->skip = v->rset = 0;
    v->want_bars = v->cur.bars;
    if (v->cur.mode != MODE_OFF)                        /* play with a trig on step 1: the drop, as on any downbeat */
        fire_drop(v, vi, &v->cur);
    phrase_begins(v, vi, 1);
}

/* an audition: a riser (DOWN: a downlifter) of RISE bars from now, outside the counter */
static void audition(voice_t *v, int vi, const form_t *f) {
    if (v->run && (v->ev != RS_IDLE || v->down))
        return;
    kill(v, 1);
    v->aud = 1;
    u32 len = (u32)f->rise * 16;
    if (f->mode == MODE_DOWN) {
        fire_drop(v, vi, f);
        start_down(v, f, len);
    } else {
        form_t g = *f;
        if (g.mode == MODE_OFF)
            g.mode = MODE_RISE;
        schedule(v, &g, v->abs16, v->abs16 + len);
    }
    advance_events(v, vi);
}

static void on_trig(voice_t *v, int vi) {
    read_form(vi, &v->cur, notes[vi]);
    if (!SEQ_RUNNING) {                                 /* sequencer stopped: only to hear it */
        audition(v, vi, &v->cur);
        return;
    }
    v->sub = 0;                                         /* the trig is on the 16th grid */
    if (!v->run) {
        begin(v, vi);
    } else if (v->cur.sync == SYNC_PHRS) {
        if (v->step + 1 >= total16(v)) {                /* our downbeat, a moment early */
            while (v->step)
                tick16(v, vi);
        } else if (v->step) {                           /* phrase 1 from now */
            kill(v, 1);
            v->step = 0;
            v->want_bars = v->cur.bars;
            phrase_begins(v, vi, 1);
        }
        v->phrase = 1;
    } else {                                            /* SYNC BAR: the nearest bar line */
        u32 b16 = v->step % 16;
        if (b16 >= 8) {
            for (u32 k = b16; k < 16; k++)
                tick16(v, vi);
        } else {
            v->abs16 -= b16;
            v->step -= b16;
        }
    }
    if (v->step == 0) {                                 /* on the downbeat: DOWN as this trig says */
        if (v->cur.mode == MODE_DOWN && !v->down) {
            start_down(v, &v->cur, rise16(&v->cur, v->bars));
            v->down_mode = 1;
        } else if (v->cur.mode != MODE_DOWN && v->down && v->down_mode) {
            v->down = 0;
            release(v, 2);
        }
    }
    advance_events(v, vi);
}

/* the knobs A-D of the main CPU (riser.h, RS_ACT_OFF) */
static void actions(voice_t *v, int vi) {
    volatile const uint8_t *a = ACT(vi);
    uint8_t b0 = a[0], b1 = a[1], b2 = a[2];
    if (!v->seen_ok) {                                  /* the first block: what is there is old */
        v->seen[0] = b0;
        v->seen[1] = b1;
        v->seen[2] = b2;
        v->seen_ok = 1;
        return;
    }
    uint8_t d0 = b0 ^ v->seen[0], d1 = b1 ^ v->seen[1];
    int8_t nudge = (int8_t)(b2 - v->seen[2]);
    if (!(d0 | d1 | nudge))
        return;
    v->seen[0] = b0;
    v->seen[1] = b1;
    v->seen[2] = b2;
    if (d0 & 0xF0 && v->run) {                          /* SKIP: on or off; a riser waiting is gone */
        v->skip ^= 1;
        if (v->skip && v->ev == RS_ARMED && !v->aud) {
            v->ev = RS_IDLE;
            v->skip = 0;
        }
    }
    if (d0 & 0x0F) {                                    /* NOW */
        if (!v->run) {
            audition(v, vi, &v->cur);
        } else if (v->ev == RS_IDLE && !v->aud && v->cur.mode != MODE_DOWN) {
            form_t f = v->cur;
            if (f.mode == MODE_OFF)
                f.mode = MODE_RISE;
            if (schedule(v, &f, v->abs16 + 1, phrase_end(v)))
                v->armed_for = v->phrase;
        }
    }
    if (d1 & 0xF0 && v->run)                            /* RSET */
        v->rset = 1;
    if (d1 & 0x0F)                                      /* AUD */
        audition(v, vi, &v->cur);
    if (nudge && v->run) {                              /* NUDGE: the phrase's bars, the riser with them */
        s32 total = (s32)total16(v), step = (s32)v->step + 16 * nudge, ph = (s32)v->phrase;
        while (step >= total) {
            step -= total;
            ph++;
        }
        while (step < 0) {
            step += total;
            ph--;
        }
        u32 shift = (u32)((s32)v->step - step);         /* the phrase's end moves by this */
        v->step = (u32)step;
        v->phrase = (u32)(ph < 1 ? 1 : ph);
        if (v->ev != RS_IDLE && !v->aud) {
            v->ev_start += shift;
            v->ev_end += shift;
            v->ev_db += shift;
        }
        if (v->ev == RS_IDLE)
            v->armed_for = (s32)v->step + (s32)rise16(&v->cur, v->bars) >= total ? v->phrase : 0;
    }
    advance_events(v, vi);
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
    u32 seed = v->seed, ph = v->ph, ss = v->sub, s16 = v->run ? v->step : v->abs16;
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
    u32 bar = v->step / 16, start = RS_NO_START;
    if (v->run && !v->aud && v->ev != RS_IDLE) {
        u32 first = v->abs16 - v->step;
        if ((s32)(v->ev_start - first) >= 0 && v->ev_start - first < total16(v))
            start = (v->ev_start - first) / 16;
    }
    int state = v->ev == RS_ARMED ? RS_ARMED : v->ev == RS_RISING ? RS_RISING : v->ev == RS_GAP ? RS_GAP
              : v->down ? RS_DOWN : (v->sw_on || v->drop_env) ? RS_TAIL : RS_IDLE;
    o[0] = (uint8_t)((v->run ? 0x80 : 0) | (v->ev == RS_ARMED ? 0x40 : 0) | (bar & 63));
    o[1] = (uint8_t)((v->step & 15) | state << 4 | (v->aud ? 0x80 : 0));
    o[2] = (uint8_t)v->phrase;
    o[3] = (uint8_t)(start | (v->skip ? 0x40 : 0) | (v->rset ? 0x80 : 0));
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
    if (v->run && !SEQ_RUNNING) {                       /* stop */
        v->run = 0;
        if (!v->aud)
            kill(v, 3);
    }
    actions(v, vi);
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
    v->sub += BLOCK * t;
    if (v->sub >= SIX) {
        v->sub -= SIX;
        tick16(v, vi);
    }
    if (v->aud && v->ev == RS_IDLE && !v->down && !v->sw_on && !v->drop_env)
        v->aud = 0;
    publish(v, vi);
}
