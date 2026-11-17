/* custom-machines: machines added to the machine menu as types of machine 44 (OS 1.42).
 *
 * Machine 44's sounds keep their type in logical index 0x1A (the overdrive's word): menu value CM_FIRST + type.
 * The host (main/cm_main.c, engine/cm_engine.c) owns the machine menu, the value texts and knob graphics of
 * descriptors 497..504, machine 44's SYN pages (syn-pages) and engine 11 on the voice CPU, and hands each to the
 * client of the track's type.
 *
 * A client registers on each CPU:
 * - main CPU: cm_register(&client) from the mod area's boot list (CM_TABLE from make_patch.py);
 * - voice CPU: a cm_engine_t first in its engine blob, at an address listed in custom-machines' make_patch.py.
 */
#ifndef CM_H
#define CM_H

#include <stdint.h>

#define CM_MACHINE 44u                  /* the machine the types live on */
#define CM_FIRST 45u                    /* menu value of type 0 */
#define CM_TYPES 8u                     /* types 0..7: menu values 45..52 */
#define CM_LIX_TYPE 0x1A                /* the sound's type word: type << 8 */
#define CM_CLIENTS 4
#define CM_CATEGORY_CUSTOM 15u          /* the CUSTOM section of the machine menu (no stock icon) */
#define CM_ENGINE_MAGIC 0x434D454Eu     /* 'CMEN' */
#define CM_RESET 0x100u                 /* activate(type | CM_RESET) */

/* ---- main CPU */
typedef struct {
    uint32_t first, n;                  /* types first .. first + n - 1 */
    const char *const *names;           /* menu names, one per type */
    uint32_t category;                  /* menu category: 0 = machine 44's, CM_CATEGORY_CUSTOM */
    uint32_t pages;                     /* SYN pages (1..4) */
    /* descriptors 497..504 (and the client's own ids) for this type: names, ranges, logical indices; with
     * CM_RESET, for the OS's reset of a new machine's values (each knob on its saved index) */
    void (*activate)(uint32_t type);
    /* value text and knob graphic of ids 497..504 (std::function invokers, fn = the object's +20 / +36);
     * 0 = not handled: the host calls SP TWINSHOT's stock one for that id */
    int (*invoke)(const void *fn, int32_t value, char *buf);
    int (*gfx)(const void *fn, int32_t value, void *bm, int32_t x, int32_t y);
    /* syn-pages callbacks (synpages.h) */
    uint32_t (*record)(void *view, uint32_t page, uint32_t knob);
    const char *(*title)(void *view, uint32_t page);
    void (*draw)(void *view, void *bitmap, uint32_t page);
    /* a sound becomes this type: start values in data (+2 x logical index); same = it was already one of this
     * client's types. Write with cm_put (the track's live values follow). */
    void (*start)(volatile uint16_t *data, uint32_t track, uint32_t type, int same);
    void (*block)(void);                /* once per audio block, 0 = none */
} cm_client_t;

/* The track's live values: 0x47 words from +0xE per track (the sequencer's copy, locks applied) */
#define CM_TRACKS ((volatile uint16_t *)0x800021B0u)
#define CM_TRACK_WORDS 0x47

static inline void cm_put(volatile uint16_t *data, uint32_t track, int lix, uint32_t v) {
    data[lix] = (uint16_t)v;
    if (track < 8)
        CM_TRACKS[0xE + CM_TRACK_WORDS * track + lix] = (uint16_t)v;
}

#ifdef CM_TABLE
static inline void cm_register(const cm_client_t *c) {
    const cm_client_t **t = (const cm_client_t **)CM_TABLE;
    for (int i = 0; i < CM_CLIENTS; i++)
        if (t[i] == 0 || t[i] == c) {
            t[i] = c;
            return;
        }
}
#endif

/* ---- voice CPU: first in the client's engine blob */
typedef struct {
    uint32_t magic, first, n;
    void (*prep)(int32_t pitch, uint8_t *state, uint8_t *params);
    void (*render)(int32_t *out, uint8_t *state);
} cm_engine_t;

#endif
