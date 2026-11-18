"""Genera mods/riser/patch.json: RISER, il tipo 4 di custom-machines (sezione CUSTOM del menu).

    python mods/riser/make_patch.py         # richiede gcc m68k in WSL (CONTRIBUTING.md)

- CPU #1 (rs_main.c): cliente di custom-machines; descrittori 538..545 (idspace, xparams 0x36..0x3D) e i loro
  oggetti con testi e grafiche propri; il display del contatore.
- CPU #2 (rs_entries.S + rs_engine.c): il motore, con il cm_engine_t in testa (cm_layout.ENGINE_CLIENTS).
"""

import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "build"))
import cm_layout  # noqa: E402
import engine_layout as E  # noqa: E402
import idspace_layout as IDL  # noqa: E402
import modarea_layout as M  # noqa: E402
import modkit  # noqa: E402
import projstore_layout as PS  # noqa: E402
import registry  # noqa: E402
import synpages_layout as SP  # noqa: E402

XIDS = range(538, 546)
MODEL = 192                             # SY TONE "MOD" (0..127): scala della manopola, come ALGO di sy-fm4
CFLAGS7 = modkit.CFLAGS.replace("-Os", "-O2") + " --param=min-pagesize=0"   # la RAM condivisa parte da 0
HEADERS = [REPO / "mods" / "custom-machines" / "cm.h", REPO / "mods" / "syn-pages" / "synpages.h"]


def ext(m: modkit.Mod, at: int, data: bytes, what: str) -> None:
    m.patches.append({"section": 3, "addr": f"{M.IMG + at - M.RAM:#010X}", "len": len(data), "append": True,
                      "hex": data.hex(), "ram": f"{at:#010x}", "what": what})


def main() -> None:
    m = modkit.Mod(__file__)
    lo, hi = m.space(0)
    code = m.compile(["rs_main.c"], base=M.RAM + lo, end=M.RAM + hi, bss=True, headers=HEADERS,
                     defs={"CM_TABLE": cm_layout.TABLE, "SP_TABLE": SP.TABLE, "DESC": IDL.TABLE, "IDS_OBJ": IDL.OBJ,
                           "PS_SHOW": PS.DATA + PS.PARTS["riser"][0]})
    m.area(code, "rs_main.c: RISER sulla CPU principale (cliente di custom-machines, tipo 4)")
    m.boot(code["rs_boot"], "rs_boot (RISER: tipo 4 di custom-machines)")
    slot = next(s for s, who in registry.SFCORE_SLOTS.items() if who == m.name)
    m.word(registry.SFCORE_TABLE + 4 * slot, code["rs_module"], f"tabella dei moduli di sfcore, posto {slot}: rs_module")
    rows = code["rs_xrows"] - code.base
    for k, i in enumerate(XIDS):
        rec = code.blob[rows + 52 * k:rows + 52 * (k + 1)]
        if struct.unpack_from(">I", rec, 32)[0] != i:
            raise SystemExit(f"rs_xrows[{k}]: id {struct.unpack_from('>I', rec, 32)[0]}, atteso {i}")
        ext(m, IDL.desc(i), rec, f"idspace: descrittore dell'id {i} (RISER, indice {0x36 + k:#x})")
        ext(m, IDL.objdef(i), struct.pack(">4I", MODEL, code["rs_fmt_proto"], code["rs_gfx_proto"], 0),
            f"idspace: oggetto dell'id {i}, modello {MODEL}, testo e grafica di RISER")

    off = cm_layout.ENGINE_CLIENTS["riser"]
    elo, ehi = next((a, b) for a, b, who, _ in registry.ENGINE if who == m.name)
    if elo != off:
        raise SystemExit(f"cm_layout.ENGINE_CLIENTS['riser'] = {off:#x}, claims.json {elo:#x}")
    eng = m.compile(["rs_entries.S", "rs_engine.c"], base=E.RAM + elo, end=E.RAM + ehi, cflags=CFLAGS7, bss=True, headers=HEADERS,
                    entry="rs_engine")
    if eng["rs_engine"] != E.RAM + elo:
        raise SystemExit("rs_engine non e' in testa al blob")
    m.patches.append({"section": 7, "addr": f"{E.IMG + elo:#010X}", "len": len(eng.blob), "append": True,
                      "hex": eng.blob.hex(), "ram": f"{E.RAM + elo:#010x}",
                      "what": "(area motori) RISER sulla CPU #2 (cm_engine_t in testa)"})
    m.write(
        description="RISER: un contabattute nella pagina SYN (e piccolo su ogni schermata) e un riser a ogni frase, "
                    "di rumore e tono, che cade sul battere; un trig sullo step 1 tiene il tempo, i suoi p-lock il "
                    "suono; azioni dal vivo su A-D. Tipo 4 di custom-machines, sezione CUSTOM; modulo 7 di sfcore.",
        requires=["modarea", "modarea7", "syn-pages", "xparams", "idspace", "custom-machines", "sampler", "sfcore",
                  "projstore"],
        symbols={k: v for k, v in code.items() if k.startswith("rs_")} | {k: v for k, v in eng.items() if k.startswith("rs_")})
    print(f"CPU #1: {len(code.blob)} B (fine con il BSS {code.get('_end', 0) - code.base:#x}); "
          f"CPU #2: {len(eng.blob)} B (con il BSS {eng.get('_end', 0) - eng.base:#x})")


if __name__ == "__main__":
    main()
