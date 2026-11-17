/* The blob's header, at its link address: types 0..3 of custom-machines' engine 11 (cm.h, cm_engine.c). */
#include "cm.h"
void syn_smp_prep(int32_t, uint8_t *, uint8_t *);
void syn_smp_render(int32_t *, uint8_t *);
__attribute__((section(".entries"), used))
const cm_engine_t smp_entries = {CM_ENGINE_MAGIC, 0, 4, syn_smp_prep, syn_smp_render};
