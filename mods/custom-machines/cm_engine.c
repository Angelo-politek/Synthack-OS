/* SPDX-License-Identifier: GPL-2.0-or-later
 * custom-machines on the voice CPU (OS 1.42): engine 11's prep and render, handed per voice to the client of the
 * sound's type (cm.h). The type comes from the machine words as set (xparams, shared RAM 0x640); its word is the
 * overdrive's, which runs after the engines (0x4000112C): zeroed in the frame. A type without a client plays as
 * type 0; with no client at all, engine 11 plays as stock (STOCK_PREP, STOCK_RENDER from make_patch.py).
 */
#include "cm.h"

#define STATE_BASE 0x80000000u
#define STATE_SIZE 0x708u
#define VOICES 8
#define RAW_TYPE(v) (*(volatile const int16_t *)(0x640 + (v) * 20 + 2 * (CM_LIX_TYPE - 0x11)))

typedef void (*prep_t)(int32_t, uint8_t *, uint8_t *);
typedef void (*render_t)(int32_t *, uint8_t *);

/* the clients' engine blobs (CM_ENGINES, from make_patch.py: tools/build/cm_layout.py) */
static const uint32_t engines[] = {CM_ENGINES};
#define N_ENGINES (sizeof engines / sizeof engines[0])

static render_t render_of[VOICES] __attribute__((section(".data")));

static const cm_engine_t *client_of(uint32_t type) {
    for (uint32_t i = 0; i < N_ENGINES; i++) {
        const cm_engine_t *e = (const cm_engine_t *)engines[i];
        if (e->magic == CM_ENGINE_MAGIC && type - e->first < e->n)
            return e;
    }
    return 0;
}

void cm_prep(int32_t pitch, uint8_t *st, uint8_t *params) {
    uint32_t vi = ((uint32_t)st - STATE_BASE) / STATE_SIZE;
    if (vi >= VOICES)
        vi = 0;
    /* no type 0 client: the word is SP TWINSHOT's OVER, not a type */
    const cm_engine_t *e0 = client_of(0), *e = e0 ? client_of((uint32_t)(uint16_t)RAW_TYPE(vi) >> 8) : 0;
    if (e0 && !e)
        e = e0;
    if (!e) {
        render_of[vi] = (render_t)STOCK_RENDER;
        ((prep_t)STOCK_PREP)(pitch, st, params);
        return;
    }
    *(volatile int16_t *)(params + 2 * CM_LIX_TYPE) = 0;
    render_of[vi] = e->render;
    e->prep(pitch, st, params);
}

void cm_render(int32_t *out, uint8_t *st) {
    uint32_t vi = ((uint32_t)st - STATE_BASE) / STATE_SIZE;
    render_t r = vi < VOICES ? render_of[vi] : 0;
    (r ? r : (render_t)STOCK_RENDER)(out, st);
}
