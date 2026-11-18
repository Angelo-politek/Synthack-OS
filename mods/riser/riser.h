/* SPDX-License-Identifier: GPL-2.0-or-later
 * RISER (type 4 of mods/custom-machines): what both CPUs share. Parameters, archetypes, the counter's bytes in
 * shared RAM.
 *
 * 16 parameters, saved with the sound and p-lockable:
 * - colour, on machine words 0x12..0x19 (descriptors 497..504, smoothed in the frame): read live every block;
 * - form, on xparams 0x36..0x3D (ids 538..545, shared RAM 0x700): taken at the trig that starts a riser.
 */
#ifndef RISER_H
#define RISER_H

#include <stdint.h>

#define RS_TYPE 4u                      /* custom-machines type: menu value 49, CUSTOM section */

/* colour: machine words, as SAMPLER's descriptors keep them (497 0x12 ... 504 0x15) */
enum { LIX_NOIS = 0x12, LIX_TONE, LIX_PTCH, LIX_TAIL, LIX_FROM, LIX_TO, LIX_CURV, LIX_GATE };
/* form: xparams */
enum { LIX_DROP = 0x36, LIX_BARS, LIX_RISE, LIX_MODE, LIX_SYNC, LIX_CHAR, LIX_FILT, LIX_GAP };

enum { MODE_OFF, MODE_RISE, MODE_DOWN, MODE_RD };       /* a riser (or downlifter) in every phrase, OFF none */
enum { SYNC_BAR, SYNC_PHRS };                           /* a trig: to the nearest bar line, or phrase 1 */
enum { CH_WASH, CH_REVERSE, CH_SIREN, CH_LASER, CH_ROLL, CH_JET, CH_BITS, CH_N };
enum { FILT_AUTO, FILT_LP, FILT_BP, FILT_HP, FILT_COMB };
enum { DROP_STOP, DROP_HIT, DROP_BOOM };
#define GAP_N 6
static const uint8_t rs_gap16[GAP_N] = {0, 1, 2, 4, 8, 16};   /* OFF 1/16 1/8 1/4 1/2 1 bar, in 16ths */

/* An archetype: what CHAR picks. The colour knobs at 64 leave it as it is and move it from there. */
typedef struct {
    uint8_t noise, tone;                /* layer levels 0..127 */
    uint8_t wave;                       /* tone: 0 triangle, 1 saw, 2 square */
    uint8_t filt;                       /* FILT_LP .. FILT_COMB */
    int8_t from, to;                    /* sweep, semitones from the trig's note */
    int8_t coff;                        /* filter cutoff above the sweep, semitones */
    uint8_t curve;                      /* 64 linear, less: fast then slow, more: slow then fast */
    uint8_t res0, res1;                 /* resonance at the start and at the end (tension) */
    uint8_t gate;                       /* chop depth 0..127 */
    uint8_t vib;                        /* vibrato depth (SIREN) */
    uint8_t crush;                      /* sample-rate reduction that clears as it rises (BITS) */
    uint8_t amp;                        /* level curve: 1 linear .. 3 steep (REVERSE) */
    uint8_t tail;                       /* release after the downbeat, 0..127 */
    uint8_t trim;                       /* level, 32 = unity: the archetypes about as loud at the top */
} rs_arch_t;

static const rs_arch_t rs_arch[CH_N] = {
    /*            noise tone wave filt       from  to  coff curve r0  r1  gate vib crush amp tail trim */
    /* WASH    */ {127,  0,   0, FILT_LP,    -24,  36,  24,  80,  20, 70,   0,  0,  0,   1,  70,  13},
    /* REVERSE */ {127,  0,   0, FILT_HP,     12,  40,  12, 100,  10, 40,   0,  0,  0,   3,  20,  19},
    /* SIREN   */ { 12, 110,  0, FILT_BP,    -12,  24,  12,  64,  30, 60,   0, 90,  0,   1,  60,  11},
    /* LASER   */ {  0, 120,  1, FILT_LP,    -24,  48,   0, 100,  60, 110,  0,  0,  0,   1,  40,   5},
    /* ROLL    */ {110,  30,  0, FILT_BP,      0,  24,  24,  64,  30, 50, 110,  0,  0,   1,  50,  16},
    /* JET     */ {127,  0,   0, FILT_COMB,  -12,  36,   0,  70,  70, 115,  0,  0,  0,   1,  80,  56},
    /* BITS    */ { 40, 100,  2, FILT_LP,    -12,  36,  24,  64,  20, 40,  40,  0,  1,   1,  40,   7},
};

/* The counter as the voice CPU keeps it, 5 bytes a voice at shared RAM 0x7C8 (the main CPU draws it):
 * +0 bit 7 running, bit 6 a riser waiting to start, bits 0..5 bar of the phrase (0..63)
 * +1 bits 0..3 16th of the bar, bits 4..6 state (RS_*), bit 7 audition
 * +2 phrases since phrase 1, modulo 256
 * +3 bits 0..5 the riser's first bar in this phrase (RS_NO_START none), bit 6 SKIP waiting, bit 7 RSET waiting
 * +4 the phrase's length in bars (BARS as it counts now: a new BARS waits for the next phrase) */
#define RS_POS_OFF 0x7C8u
#define RS_POS_SIZE 5u
#define RS_NO_START 0x3Fu
#define RS_RUN_OFF 0x7F4u               /* u32 from the main CPU: the sequencer is running */
/* Live actions, 4 bytes a voice at shared RAM 0x6E0, written by the main CPU only (knobs A-D of pages 1 and 3):
 * +0 SKIP count << 4 | NOW count, +1 RSET count << 4 | AUD count (4 bits each, +1 per action), +2 NUDGE bars (s8,
 * added up). The voice CPU acts on each change. */
#define RS_ACT_OFF 0x6E0u
#define RS_ACT_SIZE 4u
enum { RS_IDLE, RS_ARMED, RS_RISING, RS_GAP, RS_DOWN, RS_TAIL };

#endif
