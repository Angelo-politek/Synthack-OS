"""RISER (mods/riser): contabattute e riser, tipo 4 di custom-machines.

- Motore (CPU #2), rs_prep/rs_render chiamati direttamente nell'emulatore sul blob della build: il contatore conta i
  sedicesimi esatti dal tempo (anche quando cambia), ARM fa finire il riser sul battere, GAP, DROP, R+D, DOWN, LOOP,
  BARS dalla frase dopo, RESTART sul battere non perde la caduta, stop e ascolto a sequencer fermo, costo per blocco.
- Build vera, interrupt della CPU #2: il tipo 4 arriva a RISER attraverso custom-machines.
- CPU #1: menu (sezione CUSTOM), valori di partenza, testi, pagine, display del contatore, stato del sequencer.
"""

import json
import struct
import sys
from pathlib import Path

import pytest

pytest.importorskip("unicorn")

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tests"), str(ROOT / "tools" / "emu"), str(ROOT / "tools" / "build"),
                str(ROOT / "tools" / "unpack")]
STOCK = ROOT / "firmware" / "Syntakt_OS1.42.syx"
SPEC = json.loads((ROOT / "mods" / "riser" / "patch.json").read_text(encoding="utf-8"))
SYM = {k: int(v, 16) for k, v in SPEC["symbols"].items()}
BLOB7 = next(p for p in SPEC["patches"] if p["section"] == 7)

STATE, STATE_SIZE = 0x8000_0000, 0x708
PARAMS, OUT = 0x4FF0_9000, 0x4FF0_A000
STACK, RET = 0x4FF0_8000, 0x4FF0_F000
POS, RUN, TEMPO = 0x7C8, 0x7F4, 0x7F0
# indici: DROP BARS RISE MODE TRIG CHAR FILT GAP (xparams 0x36..0x3D, RAM condivisa 0x700)
XP = ["drop", "bars", "rise", "mode", "trig", "char", "filt", "gap"]
RISE, DOWN, RD, LOOP = range(4)
RESTART, ARM = 0, 1
STOP, HIT, BOOM = range(3)
IDLE, ARMED, RISING, GAP, DOWNING, TAIL = range(6)


class Riser:
    """Il blob di RISER della CPU #2 su Unicorn: una voce, rs_prep e rs_render per blocco."""

    def __init__(self, tempo=300, voice=0, count=False):
        from unicorn import UC_ARCH_M68K, UC_MODE_BIG_ENDIAN, Uc
        from unicorn.m68k_const import UC_CPU_M68K_ANY
        uc = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
        uc.ctl_set_cpu_model(UC_CPU_M68K_ANY)
        uc.mem_map(0, 0x1_0000)
        uc.mem_map(0x4700_0000, 0x4_0000)
        uc.mem_map(0x4FF0_0000, 0x1_0000)
        uc.mem_map(STATE, 0x1_0000)
        uc.mem_write(int(BLOB7["ram"], 16), bytes.fromhex(BLOB7["hex"]))
        self.uc, self.v, self.st = uc, voice, STATE + STATE_SIZE * voice
        self.steps = 0
        if count:                                        # dall'inizio: i blocchi gia' tradotti non vedono un hook nuovo
            from unicorn import UC_HOOK_CODE
            uc.hook_add(UC_HOOK_CODE, lambda *a: setattr(self, "steps", self.steps + 1))
        self.xp = {"drop": STOP, "bars": 4, "rise": 2, "mode": RISE, "trig": RESTART, "char": 0, "filt": 0, "gap": 0}
        self.colour = [0x4000] * 8
        self.tempo(tempo)
        self.running(True)
        self.n = 0

    def tempo(self, bpm):
        self.uc.mem_write(TEMPO, struct.pack(">I", int(bpm * 120)))

    def running(self, on):
        self.uc.mem_write(RUN, struct.pack(">I", int(on)))

    def call(self, fn, *args):
        from unicorn.m68k_const import UC_M68K_REG_A7, UC_M68K_REG_SR
        sp = STACK - 4 * (len(args) + 1)
        self.uc.mem_write(sp, struct.pack(f">{len(args) + 1}I", RET, *[a & 0xFFFF_FFFF for a in args]))
        self.uc.reg_write(UC_M68K_REG_SR, 0x2700)
        self.uc.reg_write(UC_M68K_REG_A7, sp)
        self.uc.emu_start(fn, RET, count=10_000_000)

    def block(self, hit=False, note=60, **xp):
        """Un blocco; con trig, i valori xp (come p-lock) valgono da questo trig."""
        self.xp.update(xp)
        self.uc.mem_write(0x700 + 16 * self.v, struct.pack(">8h", *[self.xp[k] << 8 for k in XP]))
        self.uc.mem_write(PARAMS + 2 * 0x12, struct.pack(">8h", *self.colour))
        self.uc.mem_write(self.st + 0x38, struct.pack(">i", int(hit)))
        self.call(SYM["rs_prep"], note << 16, self.st, PARAMS)
        self.call(SYM["rs_render"], OUT, self.st)
        self.n += 1
        return list(struct.unpack(">32i", self.uc.mem_read(OUT, 128)))

    def run(self, blocks, **kw):
        out = []
        for _ in range(blocks):
            out += self.block(**kw)
        return out

    def pos(self):
        b = self.uc.mem_read(POS + 5 * self.v, 5)
        return {"run": b[0] >> 7, "armed": (b[0] >> 6) & 1, "bar": b[0] & 63, "s16": b[1] & 15,
                "state": (b[1] >> 4) & 7, "preview": b[1] >> 7, "phrase": b[2], "start": b[3], "bars": b[4]}


BLOCKS16 = 75                            # 300 BPM: un sedicesimo = 2400 campioni = 75 blocchi


def rms(x):
    return (sum(v * v for v in x) / max(len(x), 1)) ** 0.5


def test_counter_counts_exact_16ths():
    r = Riser()
    r.block(hit=True, bars=2)
    for n16 in (1, 5, 16, 31):                           # dopo n16 sedicesimi esatti: battuta e sedicesimo
        r.run(n16 * BLOCKS16 - r.n + 1)
        p = r.pos()
        assert (p["run"], p["bar"], p["s16"], p["phrase"], p["bars"]) == (1, n16 // 16, n16 % 16, 1, 2), (n16, p)
    r.run(BLOCKS16)                                      # 32: frase 2, battuta 1
    assert (r.pos()["bar"], r.pos()["s16"], r.pos()["phrase"]) == (0, 0, 2)


def test_tempo_changes_without_drift():
    """Il contatore integra il tempo blocco per blocco: 4 battute a 300 poi a 150 BPM, nessuna deriva."""
    r = Riser()
    r.block(hit=True, bars=8)
    r.run(16 * 4 * BLOCKS16 - 1)
    assert (r.pos()["bar"], r.pos()["s16"]) == (4, 0)
    r.tempo(150)
    r.run(16 * 2 * BLOCKS16 * 2)
    assert (r.pos()["bar"], r.pos()["s16"]) == (6, 0)


def test_arm_lands_on_the_downbeat():
    """BARS 4, RISE 2: l'ARM nella prima battuta fa partire il riser alla battuta 3 e lo fa finire sul battere."""
    r = Riser()
    r.block(hit=True, bars=4)
    r.run(BLOCKS16 * 2)
    r.block(hit=True, trig=ARM, rise=2, char=0)
    p = r.pos()
    assert p["armed"] and p["state"] == ARMED and p["start"] == 2
    quiet = r.run(16 * 2 * BLOCKS16 - r.n)               # fino alla battuta 3: silenzio
    assert max(map(abs, quiet)) == 0 and r.pos()["state"] == RISING
    rise = r.run(16 * 4 * BLOCKS16 - r.n - 1)
    assert r.pos()["state"] == RISING and r.pos()["bar"] == 3
    q = len(rise) // 4
    levels = [rms(rise[k * q:(k + 1) * q]) for k in range(4)]
    assert levels == sorted(levels) and levels[3] > 10 * levels[0], levels     # sale
    assert levels[3] > 0.05 * 2 ** 31                                         # e si sente
    r.block()
    assert (r.pos()["phrase"], r.pos()["bar"], r.pos()["state"]) == (2, 0, TAIL)


def test_late_arm_is_shorter_and_still_lands():
    r = Riser()
    r.block(hit=True, bars=4)
    r.run(16 * 3 * BLOCKS16 + 8 * BLOCKS16 + 10 - r.n)    # a meta' dell'ultima battuta
    r.block(hit=True, trig=ARM, rise=2)
    assert r.pos()["state"] == ARMED
    r.run(BLOCKS16)
    assert r.pos()["state"] == RISING
    r.run(16 * 4 * BLOCKS16 - r.n + 1)
    assert (r.pos()["phrase"], r.pos()["state"]) == (2, TAIL)


def test_gap_is_silent_before_the_drop():
    r = Riser()
    r.block(hit=True, bars=2)
    r.block(hit=True, trig=ARM, rise=1, gap=3, drop=HIT)  # GAP 1/4: l'ultimo movimento muto
    r.run(16 * 2 * BLOCKS16 - 4 * BLOCKS16 - r.n + 20)
    assert r.pos()["state"] == GAP
    gap = r.run(4 * BLOCKS16 - 25)
    assert max(map(abs, gap)) == 0
    r.run(10)
    hit = r.run(20)
    assert r.pos()["phrase"] == 2 and rms(hit) > 0.02 * 2 ** 31              # la caduta: un colpo di rumore


def test_drop_boom_and_stop():
    for drop, loud in ((BOOM, True), (STOP, False)):
        r = Riser()
        r.block(hit=True, bars=1)
        r.block(hit=True, trig=ARM, rise=1, drop=drop, gap=1)
        r.run(16 * BLOCKS16 - r.n + 30)
        after = r.run(200)
        assert (rms(after) > 0.02 * 2 ** 31) == loud, drop


def test_rise_and_down():
    r = Riser()
    r.block(hit=True, bars=2)
    r.block(hit=True, trig=ARM, mode=RD, rise=1)
    r.run(16 * 2 * BLOCKS16 - r.n + 2)
    assert r.pos()["state"] == DOWNING and r.pos()["phrase"] == 2
    down = r.run(16 * BLOCKS16 - 4)
    q = len(down) // 4
    levels = [rms(down[k * q:(k + 1) * q]) for k in range(4)]
    assert levels == sorted(levels, reverse=True), levels                      # scende
    r.run(200)
    assert r.pos()["state"] == IDLE


def test_down_mode_waits_for_the_downbeat():
    r = Riser()
    r.block(hit=True, bars=2)
    r.block(hit=True, trig=ARM, mode=DOWN, rise=1)
    assert r.pos()["armed"] and r.pos()["state"] == IDLE
    r.run(16 * 2 * BLOCKS16 - r.n + 2)
    assert r.pos()["state"] == DOWNING


def test_loop_rises_every_phrase():
    r = Riser()
    r.block(hit=True, bars=2, rise=1, mode=LOOP)
    for phrase in (1, 2):
        r.run(16 * 2 * BLOCKS16 * phrase - 16 * BLOCKS16 - r.n + 2)
        assert r.pos()["state"] == RISING and r.pos()["phrase"] == phrase


def test_bars_change_counts_from_the_next_phrase():
    r = Riser()
    r.block(hit=True, bars=2)
    r.run(BLOCKS16 * 4)
    r.xp["bars"] = 1                                     # girata la manopola a meta' frase
    r.run(BLOCKS16 * 4)
    assert r.pos()["bars"] == 2
    r.run(16 * 2 * BLOCKS16 - r.n + 2)
    assert (r.pos()["bars"], r.pos()["phrase"]) == (1, 2)
    r.run(BLOCKS16 * 3)
    r.block(hit=True, bars=3)                           # un RESTART con BARS bloccato vale subito
    assert (r.pos()["bars"], r.pos()["phrase"], r.pos()["bar"]) == (3, 1, 0)


def test_restart_on_the_downbeat_keeps_the_drop():
    """Il RESTART del pattern successivo arriva un po' prima del nostro battere: la caduta non si perde."""
    r = Riser()
    r.block(hit=True, bars=1)
    r.block(hit=True, trig=ARM, rise=1, drop=HIT)
    r.run(16 * BLOCKS16 - r.n - 5)
    r.block(hit=True, trig=RESTART)
    assert (r.pos()["phrase"], r.pos()["state"]) == (2, TAIL)
    assert rms(r.run(20)) > 0.02 * 2 ** 31


def test_restart_mid_riser_fades_it_out():
    r = Riser()
    r.block(hit=True, bars=2)
    r.block(hit=True, trig=ARM, rise=2)
    r.run(16 * BLOCKS16)
    r.block(hit=True, trig=RESTART)
    assert (r.pos()["phrase"], r.pos()["bar"]) == (1, 0)
    r.run(10)
    assert max(map(abs, r.run(5))) == 0


def test_stop_and_preview():
    r = Riser()
    r.block(hit=True, bars=2)
    r.run(10)
    r.running(False)
    r.run(30)
    assert r.pos()["run"] == 0
    r.block(hit=True, trig=RESTART, rise=1, bars=1)     # a sequencer fermo: si ascolta un riser, poi si ferma
    assert r.pos()["preview"] and r.pos()["state"] == RISING
    assert rms(r.run(16 * BLOCKS16)) > 0
    r.run(1500)
    assert r.pos()["run"] == 0


def test_every_character_sounds():
    for ch in range(7):
        for filt in (0, 4):
            r = Riser()
            r.block(hit=True, bars=1)
            r.block(hit=True, trig=ARM, rise=1, char=ch, filt=filt)
            r.run(12 * BLOCKS16)
            assert rms(r.run(3 * BLOCKS16)) > 0.01 * 2 ** 31, (ch, filt)


def test_cost_per_block():
    """Istruzioni per voce e blocco (prep + render): a riposo e mentre sale, il carattere piu' caro."""
    def cost(r):
        before = r.steps
        r.block()
        return r.steps - before
    worst = {}
    for ch in range(7):
        for filt in (0, 4):
            r = Riser(count=True)
            r.block(hit=True, bars=1)
            r.block(hit=True, trig=ARM, rise=1, char=ch, filt=filt)
            r.run(8 * BLOCKS16)
            worst[ch, filt] = cost(r)
    idle, counting = Riser(count=True), Riser(count=True)
    counting.block(hit=True)
    assert cost(idle) < 400 and cost(counting) < 500, (cost(idle), cost(counting))
    assert max(worst.values()) < 7000, worst             # 8 SY SWARM: ~14 500 a voce


# ---- build vera: interrupt della CPU #2

@pytest.mark.skipif(not STOCK.exists(), reason="firmware stock assente")
def test_type_4_reaches_riser(tmp_path):
    import build
    import cli
    import eft
    import engine as eng
    out = tmp_path / "o.syx"
    build.build(STOCK, [ROOT / "mods" / "riser"], out, log=lambda *_: None)
    e = eng.Engine(image=eft.unpack(out, tmp_path / "u", ids=[7])[7].read_bytes())
    e.boot(cold=True)
    e.uc.mem_write(TEMPO, struct.pack(">I", 300 * 120))
    e.uc.mem_write(RUN, struct.pack(">I", 1))
    e.uc.mem_write(0x640, struct.pack(">10h", 44, *[0x4000] * 8, 4 << 8))
    e.uc.mem_write(0x700, struct.pack(">8h", 0, 1 << 8, 1 << 8, 0, ARM << 8, 0, 0, 0))
    p = cli.make_params(44, 60)
    for k in range(8):
        struct.pack_into(">h", p, 2 + 2 * k, 0x4000)
    struct.pack_into(">h", p, 2 + 2 * (0x1A - 0x12), 4 << 8)
    for b in range(40):
        q = bytearray(p)
        q[0x180] = int(b == 1)
        e.render_block(bytes(q))
    pos = e.uc.mem_read(POS, 5)
    assert pos[0] >> 7 and (pos[1] >> 4) & 7 == RISING
    assert any(struct.unpack(">32i", e.uc.mem_read(SYM["rs_acc"], 128)))


# ---- CPU #1

DESC = __import__("idspace_layout").TABLE
OBJS = 0x41BA_0A24


def short(u, i):
    a = struct.unpack(">I", u.uc.mem_read(DESC + 52 * i + 48, 4))[0]
    return bytes(u.uc.mem_read(a, 8)).split(b"\0")[0].decode()


def obj(u, i):
    import idspace_layout as IDL
    return OBJS + 84 * i if i < 505 else u.call(IDL.OBJ_ENTRY, [i])     # idspace: costruito alla prima ricerca


def text(u, i, v):
    buf = 0x4FE0_3000
    u.uc.mem_write(buf, bytes(32))
    fn = obj(u, i) + 20
    if i < 505:
        u.call(u.sym["cm_invoke"], [fn, v, buf])
    else:
        u.call(u.long(fn + 12), [fn, v, buf])
    return bytes(u.uc.mem_read(buf, 16)).split(b"\0")[0].decode()


@pytest.mark.skipif(not STOCK.exists(), reason="firmware stock assente")
def test_machine_menu_and_start_values():
    import screens
    from unicorn.m68k_const import UC_M68K_REG_A0
    u = screens.UI(["riser"])
    out = 0x4FE0_3000
    u.uc.mem_write(out, bytes(12))
    u.uc.reg_write(UC_M68K_REG_A0, out)
    u.call(0x4002_64B6, [0])
    ids = [u.long(a) for a in range(u.long(out), u.long(out + 4), 4)]
    assert 49 in ids and ids[-1] == 49                    # in fondo: la sezione CUSTOM
    assert bytes(u.uc.mem_read(u.call(u.sym["cm_menu_name"], [49]), 8)).split(b"\0")[0] == b"RISER"
    assert u.call(0x4002_EEB4, [49]) == 15 and u.call(0x4002_EEB4, [45]) == 11
    src = u.tab("SRC")
    trk = u.call(0x4001_FF74, [u.long(src + 116)])
    snd = u.call(0x4000_F04C, [u.long(src + 120), trk])
    data = u.call(u.long(u.long(snd) + 40), [snd])
    assert u.call(0x4002_5594, [snd, 49, trk, 0]) & 0xFF
    w = lambda lix, n=1: list(struct.unpack(f">{n}H", u.uc.mem_read(data + 20 + 2 * lix, 2 * n)))   # noqa: E731
    assert u.uc.mem_read(data + 162, 1)[0] == 44 and w(0x1A) == [4 << 8]
    assert w(0x12, 8) == [0x4000] * 8
    assert w(0x36, 8) == [0, 0x1000, 0x400, 0, 0, 0, 0, 0]        # DROP BARS 16 RISE 4 MODE TRIG CHAR FILT GAP
    seq = 0x8000_21B0 + 2 * (0xE + 0x47 * trk + 0x1A)
    assert struct.unpack(">H", u.uc.mem_read(seq, 2))[0] == 4 << 8
    assert u.call(u.sym["cm_menu_cursor_value"], [44]) == 49
    assert u.call(0x4002_5594, [snd, 45, trk, 0]) & 0xFF          # di nuovo SAMPLER: ONESHOT
    assert w(0x1A) == [0]


@pytest.mark.skipif(not STOCK.exists(), reason="firmware stock assente")
def test_pages_texts_and_counter():
    from syn_view import SynView
    import screens
    v = SynView(["riser"], machine=44)
    ui = v.ui
    v.set_value(0, 0x1A, 4 << 8)
    v.set_value(0, 0x37, 16 << 8)
    assert v.knobs() == [0, 0, 0, 0, 539, 540, 541, 542, 10] and v.pages() == 3
    assert v.title() == b"RISER 1/3"
    assert [short(ui, i) for i in (539, 540, 541, 542)] == ["BARS", "RISE", "MODE", "TRIG"]
    v.page(1)
    assert v.knobs() == [543, 497, 498, 499, 544, 501, 502, 500, 10] and v.title() == b"SOUND 2/3"
    assert [short(ui, i) for i in (497, 498, 499, 500, 501, 502, 503, 504)] == \
        ["NOIS", "TONE", "PTCH", "CURV", "FROM", "TO", "GATE", "TAIL"]
    assert [text(ui, 543, k << 8) for k in range(7)] == ["WASH", "REVRS", "SIREN", "LASER", "ROLL", "JET", "BITS"]
    assert [text(ui, 541, k << 8) for k in range(4)] == ["RISE", "DOWN", "R+D", "LOOP"]
    assert [text(ui, 545, k << 8) for k in range(6)] == ["OFF", "1/16", "1/8", "1/4", "1/2", "1BAR"]
    assert text(ui, 539, 16 << 8) == "16" and text(ui, 542, 1 << 8) == "ARM"
    assert text(ui, 497, 0x4000) == "0" and text(ui, 497, 0x4A00) == "+10" and text(ui, 499, 0x3400) == "-12"
    v.page(2)
    assert v.knobs() == [0, 0, 0, 0, 503, 545, 538, 504, 10] and v.title() == b"MOTION 3/3"
    shape = screens.pixels(v.frame())
    assert sum(shape[y][x] for y in range(13, 37) for x in range(16, 128)) > 60
    v.page(0)
    stopped = v.frame()
    ui.put(0x1000_07C8, ">5B", 0x80 | 0x40 | 5, 2 | RISING << 4, 3, 12, 16)   # battuta 6.1, frase 3, riser dalla 13
    running = v.frame()
    rows = screens.pixels(running)
    assert running != stopped and sum(rows[y][x] for y in range(13, 37) for x in range(16, 128)) > 150
    assert not any(rows[y][x] for y in range(13) for x in range(16, 128))
    ui.put(0x1000_07C8, ">5B", 0x80 | 15, 4, 3, 0xFF, 16)                       # ultima battuta: il conto alla rovescia
    count = screens.pixels(v.frame())
    assert sum(count[y][x] for y in range(13, 36) for x in range(16, 128)) > 1500
    ui.put(0x444E_2334, ">I", 0x4FE0_4000)                         # ViewController finto: flag a +96
    ui.uc.mem_write(0x4FE0_4000 + 96, b"\0")
    ui.put(0x1000_07C8, ">5B", 0x80 | 6, 0, 3, 0xFF, 16)
    ui.call(ui.sym["cm_block"], [0])
    assert ui.uc.mem_read(0x4FE0_4000 + 96, 1) == b"\x01"           # nuovo movimento: ridisegna
    assert struct.unpack(">I", ui.uc.mem_read(0x1000_07F4, 4))[0] == 0   # sequencer fermo


@pytest.mark.skipif(not STOCK.exists(), reason="firmware stock assente")
def test_main_cpu_cost_per_block():
    """rs_block a ogni blocco (attraverso cm_block): lo stato del sequencer alla CPU #2, il controllo del ridisegno."""
    import budget
    import screens
    from unicorn import UC_HOOK_CODE
    ui = screens.UI(["riser"])
    n = [0]
    ui.uc.hook_add(UC_HOOK_CODE, lambda *a: n.__setitem__(0, n[0] + 1),
                   begin=ui.sym["rs_block"], end=ui.sym["rs_block"] + 0x200)
    ui.call(ui.sym["rs_block"], [])
    assert 0 < n[0] <= budget.AUDIO_CPU["riser"], n[0]
