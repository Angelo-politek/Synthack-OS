"""Genera mods/sampler/patch.json: SAMPLER, le machine a campioni della Digitakt (ONESHOT, WERP, REPITCH,
SLICE) al posto di SP TWINSHOT, sull'OS 1.42.

    python mods/sampler/make_patch.py         # richiede gcc m68k in WSL (CONTRIBUTING.md)

- CPU #2 (engine/): area motori di modarea7 a +OFF_ENGINE; motore 11 (SP TWINSHOT) -> SAMPLER.
- CPU #1 (main/smp_main.c): area mod a +OFF_MAIN; descrittori 497..504 riscritti (pagina della Digitakt,
  manopola G sull'indice 0x18, H = LEV); tipi 0..3 di custom-machines (menu, pagine SYN 1/2 e 2/2 con la forma
  d'onda, grafiche delle caselle, testi dei valori, tempo nella RAM condivisa: gli agganci sono dell'host).
- CPU #2: l'intestazione del blob (engine/entries.c) e' quella che custom-machines cerca (cm_layout.ENGINES).
"""

from __future__ import annotations

import hashlib
import json
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path[:0] = [str(REPO / "tools" / "unpack"), str(REPO / "tools" / "build")]
import eft  # noqa: E402
import engine_layout as E  # noqa: E402
import modarea_layout as M  # noqa: E402
import idspace_layout as IDL  # noqa: E402
import registry  # noqa: E402
import synpages_layout as SP  # noqa: E402
import cm_layout  # noqa: E402

LOAD = 0x4000_0400
OFF_MAIN = next(a for a, b, who, _ in registry.MODAREA if who == "sampler")
OFF_ENGINE = next(a for a, b, who, _ in registry.ENGINE if who == "sampler")
BOOT_SLOT = next(n for n, who in registry.BOOT_SLOTS.items() if who == "sampler")
TOOLS = "~/tools/m68k/root"
LS_HDR = __import__("modarea_layout").RAM + next(a for a, b, who, _ in __import__("registry").MODAREA
                                                  if who == "long-samples")    # mods/long-samples: 'LSHD'
XPAR_ID, DESTX_SLOT = 529, 13             # id e posto DESTX (registro)
CFLAGS = (f"-DDESC={IDL.TABLE:#x}u -DSP_TABLE={SP.TABLE:#x} -DCM_TABLE={cm_layout.TABLE:#x}u -DLS_HDR={LS_HDR:#x}u -mcpu=54418 -O2 -ffreestanding -fno-builtin -fno-common -Wall -Wextra -fomit-frame-pointer "
          "--param=min-pagesize=0")             # la RAM condivisa della CPU #2 parte da 0
if __import__("os").environ.get("SM_DIAG"):     # build di diagnosi: una riga di stato nel menu dei sample (smp_main.c)
    CFLAGS += " -DSM_DIAG"

# sezione 3 (OS 1.42)
DESC = 0x4022_D83C                      # descrittori, 52 B per id
IDS = range(497, 505)                   # SP TWINSHOT: TUN1 SMP1 FLT1 MIX TUN2 SMP2 OVER DEC1 (knobs A B C G E F H D)
STOCK_LIX = (0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x1A, 0x19)
NAME, SHORT = 0x4025_3AFB, 0x4025_3B07

MAIN_SRC = ["main/smp_main.c"]
SYN_SRC = ["engine/entries.c", "engine/syn.c", "engine/pos.c", "engine/interp.c", "engine/interp_table.c"]
LDS = """ENTRY({entry})
SECTIONS
{{
    . = {base:#x};
    .text : {{
        KEEP(*(.entries))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
        *(.data .data.*)
        . = ALIGN(4);
    }}
    __blob_end = .;
    .bss (NOLOAD) : {{
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
    }}
    __bss_end = .;
    /DISCARD/ : {{ *(.comment) *(.note*) *(.eh_frame*) }}
}}
"""


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def wsl(cmd: str) -> str:
    r = subprocess.run(["wsl.exe", "-e", "bash", "-lc", cmd], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"comando WSL fallito:\n{cmd}\n{r.stderr}")
    return r.stdout + r.stderr


def compile_blob(sources: list[str], base: int, entry: str) -> tuple[bytes, dict[str, int]]:
    with tempfile.TemporaryDirectory(prefix="sampler-") as tmp:
        tmp = Path(tmp)
        shutil.copytree(HERE / "engine", tmp / "engine")
        shutil.copytree(HERE / "main", tmp / "main")
        shutil.copy(REPO / "mods" / "syn-pages" / "synpages.h", tmp / "main" / "synpages.h")
        for d in ("main", "engine"):
            shutil.copy(REPO / "mods" / "custom-machines" / "cm.h", tmp / d / "cm.h")
        (tmp / "blob.ld").write_text(LDS.format(entry=entry, base=base), encoding="ascii")
        w = eft.to_wsl_path(tmp)
        env = f"R={TOOLS}; export LD_LIBRARY_PATH=$R/usr/lib/x86_64-linux-gnu; cd {w}; "
        gcc = "$R/usr/bin/m68k-linux-gnu-gcc-13 -B$R/usr/libexec/gcc/m68k-linux-gnu/13/ -B$R/usr/bin/m68k-linux-gnu-"
        srcs = " ".join(sources)
        out = wsl(env + f"{gcc} {CFLAGS} -Iengine -Imain -nostdlib -Wl,--no-warn-rwx-segments,--build-id=none -T blob.ld "
                        f"-o b.elf {srcs}")      # niente libgcc: e' codice 68020
        if "warning" in out:
            raise SystemExit(out)
        wsl(env + "$R/usr/bin/m68k-linux-gnu-objcopy -O binary --only-section=.text b.elf b.bin")
        syms = {}
        for line in wsl(env + "$R/usr/bin/m68k-linux-gnu-nm b.elf").splitlines():
            parts = line.split()
            if len(parts) == 3:
                syms[parts[2]] = int(parts[0], 16)
        blob = (tmp / "b.bin").read_bytes()
    if base + len(blob) != syms["__blob_end"]:
        raise SystemExit("il blob non corrisponde alla mappa del linker")
    return blob, syms


def main() -> None:
    stock = REPO / "firmware" / "Syntakt_OS1.42.syx"
    files = eft.unpack(stock, REPO / "unpacked" / stock.stem, ids=[3, 7])
    sec3, sec7 = files[3].read_bytes(), files[7].read_bytes()
    u32 = lambda s, a: struct.unpack_from(">I", s, a - LOAD)[0]          # noqa: E731
    long = lambda v: struct.pack(">I", v)                                 # noqa: E731

    main_ram = M.RAM + OFF_MAIN
    blob3, s3 = compile_blob(MAIN_SRC, main_ram, "sm_entries")
    room = next(b for a, b, who, _ in registry.MODAREA if who == "sampler")
    if s3["__bss_end"] > M.RAM + room:
        raise SystemExit(f"CPU #1: {s3['__bss_end'] - main_ram} B con il BSS, oltre lo spazio registrato")
    blob7, s7 = compile_blob(SYN_SRC, E.RAM + OFF_ENGINE, "smp_entries")
    room7 = next(b for a, b, who, _ in registry.ENGINE if who == "sampler")
    if s7["__bss_end"] > E.RAM + room7:
        raise SystemExit(f"CPU #2: {s7['__bss_end'] - E.RAM - OFF_ENGINE} B con il BSS, oltre lo spazio registrato")

    def fixed(sec: bytes, section: int, addr: int, new: bytes, what: str, expect: bytes | None = None) -> dict:
        old = sec[addr - LOAD:addr - LOAD + len(new)]
        if expect is not None and old != expect:
            raise SystemExit(f"{addr:#x}: byte inattesi {old.hex()} (attesi {expect.hex()})")
        return {"section": section, "addr": f"{addr:#010X}", "len": len(new), "expect_sha256": sha(old),
                "hex": new.hex(), "what": what}

    p = [{"section": 3, "addr": f"{M.IMG + OFF_MAIN:#010X}", "len": len(blob3), "append": True, "hex": blob3.hex(),
          "ram": f"{main_ram:#010x}", "what": "(area mod) smp_main.c: tipi 0..3 di custom-machines, testi dei valori, nomi per tipo, tempo"}]
    rows, boot = struct.unpack_from(">2I", blob3, 0)
    p.append({"section": 3, "addr": f"{M.boot_slot(BOOT_SLOT):#010X}", "len": 4, "append": True,
              "hex": long(boot).hex(), "ram": f"{M.RAM + M.BOOT_LIST + 4 * BOOT_SLOT:#010x}",
              "what": "(area mod) lista di avvio: sm_boot (cliente di custom-machines, tipi 0..3)"})
    for k, i in enumerate(IDS):
        row = DESC + 52 * i
        st = struct.unpack_from(">10I", sec3, row - LOAD)
        if (st[0], st[1]) != (44, STOCK_LIX[k]):
            raise SystemExit(f"descrittore {i}: non e' SP TWINSHOT ({st[0]}, {st[1]:#x})")
        ours = bytearray(blob3[rows - main_ram + 52 * k:rows - main_ram + 52 * (k + 1)])
        struct.pack_into(">3I", ours, 24, st[6], st[7], st[8])           # CC, NRPN e numero di SP TWINSHOT
        p.append(fixed(sec3, 3, row, bytes(ours), f"descrittore {i}: SAMPLER"))
    p += [
        fixed(sec3, 3, NAME, b"SAMPLER\x00\x00\x00\x00\x00", "nome della machine 44", b"SP TWINSHOT\x00"),
        fixed(sec3, 3, SHORT, b"SMPL\x00", "sigla della machine 44", b"SPTS\x00"),
    ]
    p += [
        {"section": 7, "addr": f"{E.IMG + OFF_ENGINE:#010X}", "len": len(blob7), "append": True, "hex": blob7.hex(),
         "ram": f"{E.RAM + OFF_ENGINE:#010x}", "what": "(area motori) SAMPLER sulla CPU #2"},
    ]
    # knob H of page 2/2 (index 0x36 of xparams) as an LFO destination: id 529 (idspace), after the third stock entry
    # of the SAMPLER's DEST row (machine 44)
    def ext(at: int, data: bytes, what: str) -> dict:
        return {"section": 3, "addr": f"{M.IMG + at - M.RAM:#010X}", "len": len(data), "append": True,
                "hex": data.hex(), "ram": f"{at:#010x}", "what": what}
    d = bytearray(sec3[0x4022_D83C - LOAD + 52 * 503:0x4022_D83C - LOAD + 52 * 503 + 52])
    d[4:8] = struct.pack(">I", 0x36)
    d[8:20] = struct.pack(">III", 0, 0x7F00, 0)
    d[24:32] = struct.pack(">II", 0xFFFF_FFFF, 0xFFFF_FFFF)
    d[40:44], d[48:52] = long(s3["sm_xpar_l"]), long(s3["sm_xpar_s"])
    p += [ext(IDL.desc(XPAR_ID), bytes(d), f"idspace: descrittore dell'id {XPAR_ID} (manopola H, indice 0x36)"),
          ext(IDL.objdef(XPAR_ID), struct.pack(">4I", 503, 0, 0, 0), f"idspace: oggetto dell'id {XPAR_ID}, modello 503"),
          ext(IDL.destx(DESTX_SLOT), struct.pack(">BBH", 44, 3, XPAR_ID), f"idspace: menu DEST della machine 44, voce {XPAR_ID}")]
    spec = {
        "name": "sampler", "os": "1.42", "requires": ["modarea", "modarea7", "syn-pages", "xparams", "idspace", "custom-machines"],
        "description": "SAMPLER al posto di SP TWINSHOT: le machine a campioni della Digitakt (ONESHOT, WERP, "
                       "REPITCH, SLICE), riscritte, come quattro machine nel menu. SYN 1/2 come la Digitakt (TUNE PLAY BR "
                       "SAMP / tre parametri del tipo / LEV), SYN 2/2 la forma d'onda con i tre parametri e uno proprio della "
                       "machine (XFAD, RAND, KEY, ORDR), nell'indice 0x36 di xparams.",
        "generated_by": "mods/sampler/make_patch.py",
        "symbols": {k: f"{v:#010x}" for k, v in sorted(s3.items()) if k.startswith("sm_")}
        | {k: f"{v:#010x}" for k, v in sorted(s7.items()) if k.startswith(("syn_smp", "smp_", "sm_"))},
        "patches": p,
    }
    (HERE / "patch.json").write_text(json.dumps(spec, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"CPU #1: {len(blob3)} B (+BSS {s3['__bss_end'] - s3['__blob_end']}) a {main_ram:#x}; "
          f"CPU #2: {len(blob7)} B (+BSS {s7['__bss_end'] - s7['__blob_end']}) a {E.RAM + OFF_ENGINE:#x}")


if __name__ == "__main__":
    main()
