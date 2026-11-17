"""Genera mods/custom-machines/patch.json: l'host delle machine aggiunte come tipi della machine 44 (cm.h).

    python mods/custom-machines/make_patch.py       # richiede gcc m68k in WSL (CONTRIBUTING.md)

- CPU #1 (cm_main.c): menu delle machine, testi e grafiche dei descrittori 497..504, pagine SYN della 44
  (syn-pages), aggancio per blocco audio. Gli agganci erano del sampler fino al 2026-11-17.
- CPU #2 (cm_engine.c): prep/render del motore 11, al cliente del tipo della voce; senza clienti, lo stock.
"""

import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "build"))
import cm_layout  # noqa: E402
import engine_layout as E  # noqa: E402
import modarea_layout as M  # noqa: E402
import modkit  # noqa: E402
import synpages_layout as SP  # noqa: E402

LOAD7 = 0x4000_0400
CFLAGS7 = modkit.CFLAGS + " --param=min-pagesize=0"     # la RAM condivisa della CPU #2 parte da 0
IDS = range(497, 505)
# formattatore (+20) e grafica (+36) nell'inizializzatore degli oggetti per-parametro: operando, prototipo stock.
# Oggetto della 497 a 0x41BAAD38: +20 pea a 0x40194218, +36 move.l #,(sp) a 0x4019422A (+68, lo stile, e' il pea dopo).
FMT = {497: (0x4019_421A, 0x41B9_EF90), 498: (0x4019_4264, 0x41B9_ECE0), 499: (0x4019_42BA, 0x41B9_EF70), 500: (0x4019_430C, 0x41B9_EF70),
       501: (0x4019_4360, 0x41B9_EF90), 502: (0x4019_43AA, 0x41B9_ECE0), 503: (0x4019_43FC, 0x41B9_EFD0),
       504: (0x4019_4444, 0x41B9_EDB0)}
GFX = {497: (0x4019_422C, 0x41B9_EC60), 498: (0x4019_4276, 0x41B9_EB20), 499: (0x4019_42C8, 0x41B9_E690), 500: (0x4019_431A, 0x41B9_EC80),
       501: (0x4019_436E, 0x41B9_EC60), 502: (0x4019_43B8, 0x41B9_EB10), 503: (0x4019_440E, 0x41B9_ECB0),
       504: (0x4019_4456, 0x41B9_E7A0)}
BLOCK_CALL, BLOCK_WAS = 0x400A_4E78, 0x4009_5608          # jsr 0x40095608 nell'interrupt audio, una volta per blocco
LIST_ALLOWED = 0x4002_6514               # lea 0x400a64f2,a3: machine allowed, in the list's loop (0x400264B6)
LIST_END = 0x4002_6556                   # moveq #45,d0: the loop's end
ITEM_NAME = 0x4002_F286                  # jsr 0x400a6704: the item's name
CATEGORY_FN = 0x4002_EEB4                # machine -> category (icon, order of the list)
CURSOR = 0x4002_FBAE                     # move.l 460(a2),d0; moveq #45,d2; move.l d0,d1: the cursor's machine
KNOB_MACHINE = 0x4003_1272               # jsr 0x400249ce: the machine knob's current machine
SET_MACHINE = 0x4002_5594                # set a sound's machine (menu, machine knob)
MENU_BOUND = 0x4002_F2B2                 # moveq #45,d1 in 0x4002F2AE (menu back to the sound's machine)
MENU_SET = 0x4002_F2B8                   # move.l 12(a6),d2; move.l d2,d0: that machine
MENU_OPENED = 0x4002_F95C                # move.l d2,436(a2); move.l 12(a6),432(a2): the machine the menu opened on
CONFIRM_NAME = 0x4002_F3E6               # jsr 0x400a6704: the machine's name shown after YES (0x4002F346)
RENDER_TABLE, PREP_TABLE, ENGINE = 0x4001_48F0, 0x4001_4920, 11
CM_FIRST, CM_TYPES = 45, 8


def main() -> None:
    m = modkit.Mod(__file__)
    fmt, gfx = FMT, GFX
    lo, hi = m.space(1)
    code = m.compile(["cm_main.c"], base=M.RAM + lo, end=M.RAM + hi,
                     defs={"CM_TABLE": cm_layout.TABLE, "SP_TABLE": SP.TABLE},
                     cflags=modkit.CFLAGS + " -DSTOCK_FMT=" + ",".join(f"{fmt[i][1]:#x}u" for i in IDS)
                     + " -DSTOCK_GFX=" + ",".join(f"{gfx[i][1]:#x}u" for i in IDS),
                     headers=[REPO / "mods" / "syn-pages" / "synpages.h"])
    m.area(code, "cm_main.c: menu delle machine, testi, grafiche e pagine SYN della machine 44")
    for k in range(cm_layout.TABLE_SIZE // 4):
        m.word(cm_layout.TABLE_OFF + 4 * k, 0, f"tabella dei clienti, posto {k}")
    m.boot(code["cm_boot"], "cm_boot (pagine SYN della machine 44 in syn-pages)")
    long = lambda v: struct.pack(">I", v)     # noqa: E731
    for i in IDS:
        m.replace(fmt[i][0], long(fmt[i][1]).hex(), long(code["cm_proto"]), f"formattatore dell'id {i}: cm_proto")
        m.replace(gfx[i][0], long(gfx[i][1]).hex(), long(code["cm_gfx_proto"]), f"grafica dell'id {i}: cm_gfx_proto")
    bound = CM_FIRST + CM_TYPES                # moveq: i valori del menu fino a CM_FIRST + CM_TYPES - 1
    m.replace(BLOCK_CALL, "4eb9" + long(BLOCK_WAS).hex(), b"\x4e\xb9" + long(code["cm_block"]),
              "interrupt audio: cm_block (i clienti, una volta per blocco)")
    m.replace(LIST_ALLOWED, "47f9400a64f2", b"\x47\xf9" + long(code["cm_menu_allowed"]),
              "elenco delle machine: cm_menu_allowed (i tipi al posto della 44)")
    m.replace(LIST_END, "702d", bytes([0x70, bound]), f"elenco delle machine: id fino a {bound - 1}")
    m.replace(ITEM_NAME, "4eb9400a6704", b"\x4e\xb9" + long(code["cm_menu_name"]), "menu delle machine: cm_menu_name")
    m.replace(CATEGORY_FN, "722c202f0004", b"\x4e\xf9" + long(code["cm_category"]), "categoria della machine: cm_category")
    m.replace(CURSOR, "202a01cc742d2200", b"\x4e\xb9" + long(code["cm_menu_cursor"]) + bytes.fromhex("6006"),
              "menu delle machine: cursore sul tipo della traccia (cm_menu_cursor)")
    m.replace(KNOB_MACHINE, "4eb9400249ce", b"\x4e\xb9" + long(code["cm_current_machine"]),
              "manopola della machine: cm_current_machine")
    m.replace(SET_MACHINE, "4fefffd848d77c7c", b"\x4e\xf9" + long(code["cm_set_machine"]) + bytes.fromhex("4e71"),
              "machine del suono: cm_set_machine (tipo e valori di partenza del cliente)")
    m.replace(MENU_BOUND, "722d", bytes([0x72, bound]), f"menu: valori fino a {bound - 1}")
    m.replace(MENU_SET, "242e000c2002", b"\x4e\xb9" + long(code["cm_menu_set"]),
              "menu: la machine del suono come valore del menu")
    m.replace(MENU_OPENED, "254201b4256e000c01b0", b"\x4e\xb9" + long(code["cm_menu_opened"]) + bytes.fromhex("4e714e71"),
              "menu: la machine d'apertura come valore del menu")
    m.replace(CONFIRM_NAME, "4eb9400a6704", b"\x4e\xb9" + long(code["cm_menu_name"]),
              "menu: nome della machine scelta (YES), cm_menu_name")

    # CPU #2: il motore 11 al dispatcher; lo stock resta per quando non c'e' nessun cliente
    sec7 = m.section(7)
    u32_7 = lambda a: struct.unpack_from(">I", sec7, a - LOAD7)[0]      # noqa: E731
    stock_prep, stock_render = u32_7(PREP_TABLE + 4 * ENGINE), u32_7(RENDER_TABLE + 4 * ENGINE)
    elo, ehi = next((a, b) for a, b, who, _ in __import__("registry").ENGINE if who == m.name)
    eng_cflags = ",".join(f"{a:#x}u" for a in cm_layout.ENGINES)
    eng = m.compile(["cm_engine.c"], base=E.RAM + elo, end=E.RAM + ehi, cflags=CFLAGS7 + f" -DCM_ENGINES={eng_cflags}",
                    defs={"STOCK_PREP": stock_prep, "STOCK_RENDER": stock_render})
    m.patches.append({"section": 7, "addr": f"{E.IMG + elo:#010X}", "len": len(eng.blob), "append": True,
                      "hex": eng.blob.hex(), "ram": f"{E.RAM + elo:#010x}",
                      "what": "(area motori) cm_engine.c: il motore 11 al cliente del tipo della voce"})
    for table, new, old, what in ((PREP_TABLE, eng["cm_prep"], stock_prep, "prep"),
                                  (RENDER_TABLE, eng["cm_render"], stock_render, "render")):
        a = table + 4 * ENGINE
        m.patches.append({"section": 7, "addr": f"{a:#010X}", "len": 4, "expect_sha256": modkit.sha(long(old)),
                          "hex": long(new).hex(), "what": f"motore 11: {what} di custom-machines"})
    m.write(
        description="Machine aggiunte al menu come tipi della machine 44 (SAMPLER e la sezione CUSTOM): menu, testi "
                    "e grafiche dei descrittori 497..504, pagine SYN e motore 11 passano al cliente del tipo.",
        requires=["modarea", "modarea7", "syn-pages", "xparams"],
        symbols={k: v for k, v in code.items() if k.startswith("cm_")} | {k: v for k, v in eng.items() if k.startswith("cm_")})


if __name__ == "__main__":
    main()
