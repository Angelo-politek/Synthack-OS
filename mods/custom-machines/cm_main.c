/* SPDX-License-Identifier: GPL-2.0-or-later
 * custom-machines on the main CPU (OS 1.42): the machine menu, value texts, knob graphics, SYN pages and audio-block
 * hook of machine 44, handed to the client of the track's type (cm.h). The menu code comes from mods/sampler.
 *
 * The menu's values go through the OS's machine list (0x400264B6: ids 0..44 allowed on the track, by category),
 * the item's name (0x400A6704 from 0x4002F286; the name shown after YES, 0x4002F3E6), its category (0x4002EEB4:
 * icon and order) and the cursor on the current machine (0x4002FBAE); picking an item, or turning the machine knob
 * (0x40031242), calls 0x40025594. While the cursor moves the OS sets the highlighted machine, then brings the menu
 * back to the sound's machine (0x4002F2AE): if that differs from the machine the menu opened on (+436) it asks
 * "Confirm? Y/N". Both are menu values too (cm_menu_set, cm_menu_opened).
 */
#include "cm.h"
#include "synpages.h"

typedef uint32_t u32;
typedef int32_t s32;

/* the clients' table: CM_TABLE (tools/build/cm_layout.py), written by their cm_register */
#define cm_clients ((const cm_client_t *const volatile *)CM_TABLE)

#define PROJECT (*(void *const volatile *)0x444E23F4u)
#define GET_TRACK ((s32 (*)(void *))0x4001FF74u)
#define ORIG_BLOCK ((void (*)(u32))0x40095608u)
#define OS_ALLOWED ((u32 (*)(u32, u32))0x400A64F2u)       /* machine allowed on a track kind */
#define OS_NAME ((u32 (*)(u32))0x400A6704u)               /* machine name (char *, in d0) */
#define OS_SOUND_MACHINE ((u32 (*)(void *))0x400249CEu)
#define CATEGORY ((const uint8_t *)0x4024D8DDu)          /* machine -> category (icon, order) */
#define SOUND_DATA 40                       /* sound vtable: +40 the sound's data, +16 "changed" */
#define SOUND_CHANGED 16
#define DATA_LIX 20                         /* data + 20 + 2 * logical index: 0x400A321A copies them to the track */
#define KEY 497u                            /* syn-pages key: knob A of machine 44's stock page */

/* ---- clients */

static const cm_client_t *find(u32 type) {
    for (int i = 0; i < CM_CLIENTS; i++) {
        const cm_client_t *c = cm_clients[i];
        if (c && type - c->first < c->n)
            return c;
    }
    return 0;
}

/* Types live on type 0's client (the SAMPLER): without it the word is SP TWINSHOT's OVER, not a type. */
static const cm_client_t *client_of(u32 type) {
    return find(0) ? find(type) : 0;
}

static s32 active_track(void) {
    void *p = PROJECT;
    s32 t = p ? GET_TRACK((char *)p + 48) : -1;
    return t >= 0 && t < 8 ? t : -1;
}

static u32 type_of(s32 t) {
    return t < 0 ? 0 : (u32)(uint16_t)CM_TRACKS[0xE + CM_TRACK_WORDS * t + CM_LIX_TYPE] >> 8;
}

/* the client of the active track's type; type 0's when the type has none */
static const cm_client_t *active(u32 *type) {
    u32 ty = type_of(active_track());
    const cm_client_t *c = client_of(ty);
    if (!c) {
        ty = 0;
        c = client_of(0);
    }
    if (type)
        *type = ty;
    if (c && c->activate)
        c->activate(ty);
    return c;
}

/* ---- value texts and knob graphics of ids 497..504 (make_patch.py points their constructors here). Not handled
 * by the client: SP TWINSHOT's stock prototype for that id (STOCK_FMT, STOCK_GFX from make_patch.py), called with
 * itself as the functor, as the OS calls it. */
#define OBJS 0x41BA0A24u                    /* per-parameter objects, 84 B, index = id */
#define OBJ_SIZE 84u
#define FIRST_ID 497u
static const u32 stock_fmt[8] = {STOCK_FMT};
static const u32 stock_gfx[8] = {STOCK_GFX};

static u32 slot_of(const void *fn, u32 field) {
    u32 off = (u32)fn - (OBJS + OBJ_SIZE * FIRST_ID + field), k = off / OBJ_SIZE;
    return off % OBJ_SIZE || k >= 8 ? 8 : k;
}

void cm_invoke(const void *fn, s32 value, char *buf) {
    const cm_client_t *c = active(0);
    if (c && c->invoke && c->invoke(fn, value, buf))
        return;
    u32 k = slot_of(fn, 20);
    const u32 *p = (const u32 *)stock_fmt[k < 8 ? k : 0];
    buf[0] = 0;
    if (k < 8 && p[3])
        ((void (*)(const void *, s32, char *))p[3])(p, value, buf);
}

void cm_gfx(const void *fn, s32 value, void *bm, s32 x, s32 y) {
    const cm_client_t *c = active(0);
    if (c && c->gfx && c->gfx(fn, value, bm, x, y))
        return;
    u32 k = slot_of(fn, 36);
    const u32 *p = (const u32 *)stock_gfx[k < 8 ? k : 0];
    if (k < 8 && p[3])
        ((void (*)(const void *, s32, void *, s32, s32))p[3])(p, value, bm, x, y);
}

/* std::function manager: nothing to copy or free */
int cm_mgr(void *dst, const void *src, int op) {
    (void)dst;
    (void)src;
    (void)op;
    return 0;
}

const void *const cm_proto[4] __attribute__((aligned(4))) = {0, 0, (const void *)cm_mgr, (const void *)cm_invoke};
const void *const cm_gfx_proto[4] __attribute__((aligned(4))) = {0, 0, (const void *)cm_mgr, (const void *)cm_gfx};

/* ---- SYN pages: one syn-pages entry for machine 44, its page count set to the type's client's */

static void set_pages(u32 n) {
    volatile sp_machine_t *t = (volatile sp_machine_t *)SP_TABLE;
    for (int i = 0; i < SP_N; i++)
        if (t[i].key == KEY)
            t[i].pages = n;
}

static u32 cm_record(void *view, u32 page, u32 knob) {
    const cm_client_t *c = active(0);
    set_pages(c ? c->pages : 1);
    return c && c->record ? c->record(view, page, knob) : SP_ORIG_RECORD(view, knob);
}

static const char *cm_title(void *view, u32 page) {
    const cm_client_t *c = active(0);
    return c && c->title ? c->title(view, page) : 0;
}

static void cm_draw(void *view, void *bm, u32 page) {
    const cm_client_t *c = active(0);
    if (c && c->draw)
        c->draw(view, bm, page);
}

static const sp_machine_t cm_pages = {KEY, 1, cm_record, cm_title, cm_draw};

void cm_boot(void) {
    sp_register(&cm_pages);
}

/* ---- once per audio block, in place of the call to 0x40095608 */
void cm_block(u32 arg) {
    for (int i = 0; i < CM_CLIENTS; i++) {
        const cm_client_t *c = cm_clients[i];
        if (c && c->block)
            c->block();
    }
    ORIG_BLOCK(arg);
}

/* ---- the machine menu */

/* in place of 0x400A64F2 in the list's loop (0x40026514), which now runs to CM_FIRST + CM_TYPES - 1. Machine 44
 * itself leaves the list when type 0 has a client (its types take its place). */
u32 cm_menu_allowed(u32 id, u32 kind) {
    if (id == CM_MACHINE)
        return client_of(0) ? 0 : OS_ALLOWED(id, kind);
    if (id - CM_FIRST < CM_TYPES)
        return client_of(id - CM_FIRST) ? OS_ALLOWED(CM_MACHINE, kind) : 0;
    return OS_ALLOWED(id, kind);
}

/* the item's name (0x4002F286, 0x4002F3E6) */
u32 cm_menu_name(u32 id) {
    if (id - CM_FIRST < CM_TYPES) {
        const cm_client_t *c = client_of(id - CM_FIRST);
        if (c)
            return (u32)c->names[id - CM_FIRST - c->first];
        id = CM_MACHINE;
    }
    return OS_NAME(id);
}

/* in place of 0x4002EEB4: the category, 0 outside the table */
u32 cm_category(u32 id) {
    if (id - CM_FIRST < CM_TYPES) {
        const cm_client_t *c = client_of(id - CM_FIRST);
        if (c && c->category)
            return c->category;
        id = CM_MACHINE;
    }
    return id <= CM_MACHINE ? CATEGORY[id] : 0;
}

/* the current machine as the menu and the machine knob see it */
static u32 menu_value(u32 machine) {
    if (machine != CM_MACHINE || !client_of(0))
        return machine;
    u32 ty = type_of(active_track());
    return CM_FIRST + (client_of(ty) ? ty : 0);
}

/* the machine knob (0x40031272): the sound's machine */
u32 cm_current_machine(void *sound) {
    return menu_value(OS_SOUND_MACHINE(sound));
}

/* the menu's cursor (0x4002FBAE, a2 = the menu): the machine at +460, as a menu value */
u32 cm_menu_cursor_value(u32 machine) {
    return menu_value(machine);
}
void cm_menu_cursor(void);
__asm__(
    "    .text\n"
    "    .globl cm_menu_cursor\n"
    "cm_menu_cursor:\n"
    "    move.l 460(%a2),-(%sp)\n"
    "    jsr cm_menu_cursor_value\n"
    "    addq.l #4,%sp\n"
    "    rts\n");

/* 0x4002F2AE(menu, machine): the sound's machine as a menu value (d2 and d0; d1 = the bound after it) */
void cm_menu_set(void);
__asm__(
    "    .text\n"
    "    .globl cm_menu_set\n"
    "cm_menu_set:\n"
    "    move.l %d1,-(%sp)\n"
    "    move.l 12(%a6),-(%sp)\n"
    "    jsr cm_menu_cursor_value\n"
    "    addq.l #4,%sp\n"
    "    move.l (%sp)+,%d1\n"
    "    move.l %d0,%d2\n"
    "    rts\n");

/* the menu's constructor (0x4002F95C, a2 = the menu, d2 = the sound's machine): the machine it opened on (+436) as a
 * menu value, then the store it replaces (+432 = the caller's 12(a6)) */
void cm_menu_opened(void);
__asm__(
    "    .text\n"
    "    .globl cm_menu_opened\n"
    "cm_menu_opened:\n"
    "    move.l %d2,-(%sp)\n"
    "    jsr cm_menu_cursor_value\n"
    "    addq.l #4,%sp\n"
    "    move.l %d0,436(%a2)\n"
    "    move.l 12(%a6),432(%a2)\n"
    "    rts\n");

/* 0x40025594(sound, machine, track, flag): its first two instructions, then the rest of it */
u32 cm_orig_set_machine(void *sound, u32 machine, u32 track, u32 flag);
__asm__(
    "    .text\n"
    "    .globl cm_orig_set_machine\n"
    "cm_orig_set_machine:\n"
    "    lea -40(%sp),%sp\n"
    "    movem.l %d2-%d6/%a2-%a6,(%sp)\n"
    "    jmp 0x4002559c\n");

/* in front of 0x40025594: a menu value sets machine 44, then the type and the client's start values (the OS resets
 * a machine's values only when the machine changes), as the OS does: the sound's data, then "changed". The same
 * type again keeps its values. */
u32 cm_set_machine(void *sound, u32 machine, u32 track, u32 flag) {
    u32 type = machine - CM_FIRST;
    const cm_client_t *c = type < CM_TYPES ? client_of(type) : 0;
    if (!c)
        return cm_orig_set_machine(sound, machine, track, flag);
    if (c->activate)
        c->activate(type | CM_RESET);           /* the OS's reset sees the type's descriptors */
    u32 from = OS_SOUND_MACHINE(sound);
    volatile uint16_t *live = CM_TRACKS + 0xE + CM_TRACK_WORDS * track + CM_LIX_TYPE;
    uint16_t was = track < 8 ? *live : 0;
    if (track < 8)                              /* the type first: the menu may read it back during the call */
        *live = (uint16_t)(type << 8);
    u32 r = cm_orig_set_machine(sound, CM_MACHINE, track, flag);
    if (!(r & 0xFF)) {
        if (track < 8)
            *live = was;
        return r;
    }
    const u32 *vt = *(const u32 *const *)sound;
    uint8_t *data = (uint8_t *)((u32(*)(void *))vt[SOUND_DATA / 4])(sound);
    volatile uint16_t *w = (volatile uint16_t *)(data + DATA_LIX);
    u32 old = (u32)(w[CM_LIX_TYPE] >> 8);
    if (from == CM_MACHINE && old == type)
        return r;
    if (c->start)
        c->start(w, track, type, from == CM_MACHINE && client_of(old) == c);
    cm_put(w, track, CM_LIX_TYPE, type << 8);
    ((void (*)(void *, u32))vt[SOUND_CHANGED / 4])(sound, 0);
    return r;
}
