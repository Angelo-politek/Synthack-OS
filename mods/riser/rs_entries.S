/* SPDX-License-Identifier: GPL-2.0-or-later
 * RISER on the voice CPU: the cm_engine_t custom-machines looks for first in the blob (cm.h, cm_layout.ENGINES). */
    .text
    .globl rs_engine
rs_engine:
    .long 0x434D454E                    /* 'CMEN' */
    .long 4, 1                          /* type 4, one type */
    .long rs_prep, rs_render
