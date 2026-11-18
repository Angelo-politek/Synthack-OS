"""RISER (mods/riser): contabattute e un riser a ogni frase, tipo 4 di custom-machines, modulo 7 di sfcore.

- Motore (CPU #2), rs_prep/rs_render chiamati direttamente nell'emulatore sul blob della build: sedicesimi esatti dal
  tempo (anche quando cambia), il trig che avvia e riallinea alla battuta (SYNC BAR) o riparte (PHRS), un riser a ogni
  frase che cade sul battere, MODE OFF/DOWN/R+D, GAP, DROP, BARS dalla frase dopo, le azioni dal vivo (SKIP NOW RSET
  NUDGE AUD), l'ascolto a sequencer fermo che non tocca il contatore, stop, costo per blocco.
- Build vera, interrupt della CPU #2: il tipo 4 arriva a RISER attraverso custom-machines.
- CPU #1: menu (sezione CUSTOM), valori di partenza, testi, pagine con le etichette delle azioni, le manopole A-D, il
  contatore piccolo su un'altra pagina, i ridisegni dal tick, SHOW in projstore.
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
needs_stock = pytest.mark.skipif(not STOCK.exists(), reason="firmware stock assente")

STATE, STATE_SIZE = 0x8000_0000, 0x708
PARAMS, OUT = 0x4FF0_9000, 0x4FF0_A000
STACK, RET = 0x4FF0_8000, 0x4FF0_F000
POS, RUN, TEMPO, ACT = 0x7C8, 0x7F4, 0x7F0, 0x6E0
# indici: DROP BARS RISE MODE SYNC CHAR FILT GAP (xparams 0x36..0x3D, RAM condivisa 0x700)
XP = ["drop", "bars", "rise", "mode", "sync", "char", "filt", "gap"]
OFF, RISE, DOWN, RD = range(4)
BAR, PHRS = 0, 1
STOP, HIT, BOOM = range(3)
IDLE, ARMED, RISING, GAP, DOWNING, TAIL = range(6)
NO_START = 0x3F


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
        self.xp = {"drop": STOP, "bars": 4, "rise": 2, "mode": RISE, "sync": BAR, "char": 0, "filt": 0, "gap": 0}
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
        """Un blocco; con hit un trig, e i valori xp (come p-lock) valgono da questo trig."""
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

    def to(self, n16, extra=1):
        """Fino a n16 sedicesimi dal primo blocco (piu' extra blocchi)."""
        return self.run(n16 * BLOCKS16 - self.n + extra)

    def act(self, what, n=1):
        """Un'azione dalla CPU #1 (riser.h): SKIP NOW RSET AUD +1 al loro contatore, NUDGE n battute."""
        a = bytearray(self.uc.mem_read(ACT + 4 * self.v, 4))
        if what == "skip":
            a[0] = (a[0] + 0x10) & 0xFF
        elif what == "now":
            a[0] = (a[0] & 0xF0) | ((a[0] + 1) & 0x0F)
        elif what == "rset":
            a[1] = (a[1] + 0x10) & 0xFF
        elif what == "aud":
            a[1] = (a[1] & 0xF0) | ((a[1] + 1) & 0x0F)
        elif what == "nudge":
            a[2] = (a[2] + n) & 0xFF
        self.uc.mem_write(ACT + 4 * self.v, bytes(a))

    def pos(self):
        b = self.uc.mem_read(POS + 5 * self.v, 5)
        return {"run": b[0] >> 7, "waiting": (b[0] >> 6) & 1, "bar": b[0] & 63, "s16": b[1] & 15,
                "state": (b[1] >> 4) & 7, "aud": b[1] >> 7, "phrase": b[2], "start": b[3] & NO_START,
                "skip": (b[3] >> 6) & 1, "rset": b[3] >> 7, "bars": b[4]}

    def at(self):
        p = self.pos()
        return p["phrase"], p["bar"], p["s16"]


BLOCKS16 = 75                            # 300 BPM: un sedicesimo = 2400 campioni = 75 blocchi


def rms(x):
    return (sum(v * v for v in x) / max(len(x), 1)) ** 0.5


def loud(x):
    return rms(x) > 0.01 * 2 ** 31


def test_counter_counts_exact_16ths():
    r = Riser()
    r.block(hit=True, bars=2, mode=OFF)
    for n16 in (1, 5, 16, 31):                           # dopo n16 sedicesimi esatti: battuta e sedicesimo
        r.to(n16)
        p = r.pos()
        assert (p["run"], p["bar"], p["s16"], p["phrase"], p["bars"]) == (1, n16 // 16, n16 % 16, 1, 2), (n16, p)
    r.to(32)
    assert r.at() == (2, 0, 0)


def test_tempo_changes_without_drift():
    """Il contatore integra il tempo blocco per blocco: 4 battute a 300 poi 2 a 150 BPM, nessuna deriva."""
    r = Riser()
    r.block(hit=True, bars=8, mode=OFF)
    r.run(16 * 4 * BLOCKS16 - 1)
    assert r.at()[1:] == (4, 0)
    r.tempo(150)
    r.run(16 * 2 * BLOCKS16 * 2)
    assert r.at()[1:] == (6, 0)


def test_a_riser_every_phrase_lands_on_the_downbeat():
    """BARS 4, RISE 2: silenzio fino alla battuta 3, il riser sale e cade sul battere; di nuovo nella frase dopo."""
    r = Riser()
    r.block(hit=True, bars=4, rise=2)
    quiet = r.to(32, -1)
    assert max(map(abs, quiet)) == 0 and r.pos()["state"] == IDLE and r.pos()["start"] == NO_START
    r.block()
    assert r.pos()["state"] == RISING and r.pos()["start"] == 2
    rise = r.to(64, -1)
    q = len(rise) // 4
    levels = [rms(rise[k * q:(k + 1) * q]) for k in range(4)]
    assert levels == sorted(levels) and levels[3] > 10 * levels[0] and levels[3] > 0.05 * 2 ** 31, levels
    r.block()
    assert r.at() == (2, 0, 0) and r.pos()["state"] == TAIL
    r.to(64 + 32, 2)
    assert r.pos()["state"] == RISING and r.pos()["phrase"] == 2


def test_mode_off_and_a_lock_per_phrase():
    r = Riser()
    r.block(hit=True, bars=2, rise=1, mode=OFF)
    r.to(16, 5)
    assert r.pos()["state"] == IDLE
    r.to(32, -2)
    r.block(hit=True, mode=RISE)                         # il trig della frase 2 (bloccato a RISE)
    assert r.pos()["phrase"] == 2
    r.to(48, 5)
    assert r.pos()["state"] == RISING


def test_trig_aligns_to_the_nearest_bar():
    """SYNC BAR: un trig nella prima meta' della battuta torna alla sua riga, nella seconda va alla prossima; la
    frase continua (un pattern di una battuta con BARS 4)."""
    r = Riser()
    r.block(hit=True, bars=4, mode=OFF)
    r.to(16 + 3)
    r.block(hit=True)
    assert r.at() == (1, 1, 0)
    r.to(16 + 3 + 16 + 12)                               # 12 sedicesimi nella battuta 2 (contati dal riallineamento)
    r.block(hit=True)
    assert r.at() == (1, 3, 0)
    r.run(15 * BLOCKS16 + 10)
    r.block(hit=True)                                    # l'ultimo sedicesimo: e' il battere
    assert r.at() == (2, 0, 0)


def test_sync_phrs_starts_phrase_1():
    r = Riser()
    r.block(hit=True, bars=4, mode=OFF)
    r.to(20)
    r.block(hit=True, sync=PHRS)
    assert r.at() == (1, 0, 0)


def test_trig_on_the_downbeat_keeps_the_drop():
    """Il trig del giro dopo arriva un po' prima del nostro battere: la caduta non si perde."""
    for sync in (BAR, PHRS):
        r = Riser()
        r.block(hit=True, bars=1, rise=1, drop=HIT, sync=sync)
        r.to(16, -5)
        r.block(hit=True)
        assert r.pos()["bar"] == 0 and r.pos()["s16"] == 0 and r.pos()["state"] in (TAIL, RISING), sync
        assert rms(r.run(20)) > 0.02 * 2 ** 31


def test_gap_is_silent_before_the_drop():
    r = Riser()
    r.block(hit=True, bars=2, rise=1, gap=3, drop=HIT)  # GAP 1/4: l'ultimo movimento muto
    r.to(32 - 4, 20)
    assert r.pos()["state"] == GAP
    assert max(map(abs, r.run(4 * BLOCKS16 - 25))) == 0
    r.run(10)
    assert r.pos()["phrase"] == 2 and rms(r.run(20)) > 0.02 * 2 ** 31


def test_drop_boom_and_stop():
    for drop, sounds in ((BOOM, True), (STOP, False)):
        r = Riser()
        r.block(hit=True, bars=1, rise=1, drop=drop, gap=1, mode=RISE)
        r.to(16, 30)
        r.xp["mode"] = OFF                               # la frase dopo senza riser
        assert (rms(r.run(200)) > 0.02 * 2 ** 31) == sounds, drop



def test_play_starts_with_the_drop():
    """Play con il trig sullo step 1: il drop subito, come su ogni battere; MODE OFF e STOP no."""
    for drop, mode, sounds in ((HIT, RISE, True), (BOOM, DOWN, True), (HIT, OFF, False), (STOP, RISE, False)):
        r = Riser()
        out = r.block(hit=True, bars=4, rise=1, drop=drop, mode=mode)
        out += sum((r.block() for _ in range(20)), [])
        assert r.at() == (1, 0, 0)
        assert (loud(out) if mode != DOWN else rms(out) > 0.02 * 2 ** 31) == sounds, (drop, mode)

def test_rise_and_down():
    r = Riser()
    r.block(hit=True, bars=2, rise=1, mode=RD)
    r.to(32, 2)
    assert r.pos()["state"] == DOWNING and r.pos()["phrase"] == 2
    down = r.run(16 * BLOCKS16 - 4)
    q = len(down) // 4
    levels = [rms(down[k * q:(k + 1) * q]) for k in range(4)]
    assert levels == sorted(levels, reverse=True), levels


def test_down_mode_on_every_downbeat():
    r = Riser()
    r.block(hit=True, bars=2, rise=1, mode=DOWN)
    assert r.pos()["state"] == DOWNING
    r.to(16, 300)
    assert r.pos()["state"] in (IDLE, TAIL)
    r.to(32, 2)
    assert r.pos()["state"] == DOWNING


def test_bars_change_counts_from_the_next_phrase():
    r = Riser()
    r.block(hit=True, bars=2, mode=OFF)
    r.run(BLOCKS16 * 4)
    r.xp["bars"] = 1                                     # girata la manopola a meta' frase
    r.run(BLOCKS16 * 4)
    assert r.pos()["bars"] == 2
    r.to(32, 2)
    assert (r.pos()["bars"], r.pos()["phrase"]) == (1, 2)


def test_trig_with_the_sequencer_stopped_is_an_audition():
    """Il 14.1 della prima prova: a sequencer fermo un trig fa sentire un riser e il contatore resta fermo."""
    r = Riser()
    r.running(False)
    r.block(hit=True, rise=1)
    p = r.pos()
    assert (p["run"], p["aud"], p["state"]) == (0, 1, RISING)
    assert loud(r.run(16 * BLOCKS16 - 10)) and r.pos()["run"] == 0
    r.run(1600)
    assert r.pos()["aud"] == 0 and r.pos()["state"] == IDLE
    r.running(True)
    r.block(hit=True)
    assert r.at() == (1, 0, 0) and r.pos()["run"]


def test_stop():
    r = Riser()
    r.block(hit=True, bars=2, rise=2)
    r.run(10)
    r.running(False)
    r.run(30)
    assert r.pos()["run"] == 0 and max(map(abs, r.run(5))) == 0


def test_actions():
    r = Riser()
    r.block(hit=True, bars=2, rise=1)
    r.act("skip")                                        # SKIP: il riser di questa frase non c'e'
    r.block()
    assert r.pos()["skip"]
    r.to(16, 5)
    assert r.pos()["state"] == IDLE and not r.pos()["skip"]
    r.to(48, 5)
    assert r.pos()["state"] == RISING                    # la frase dopo si'
    r.to(64, 300)
    r.act("now")                                         # NOW: un riser da subito al prossimo battere
    r.run(BLOCKS16 + 2)
    assert r.pos()["state"] == RISING and r.at()[1] == 0
    r.to(96, 2)
    assert r.pos()["phrase"] == 4 and r.pos()["state"] == TAIL
    r.to(96 + 5)
    r.act("rset")                                        # RSET: frase 1 alla prossima riga di battuta
    r.block()
    assert r.pos()["rset"]
    r.to(96 + 16, 2)
    assert r.at() == (1, 0, 0) and not r.pos()["rset"]
    r.act("nudge", 1)                                    # NUDGE: una battuta avanti, poi indietro
    r.block()
    assert r.at() == (1, 1, 0)
    r.act("nudge", -1)
    r.block()
    assert r.at() == (1, 0, 0)
    r.running(False)
    r.run(5)
    r.act("aud")                                         # AUD: anche a sequencer fermo
    r.block()
    assert r.pos()["aud"] and r.pos()["state"] == RISING


def test_actions_seen_at_start_are_old():
    r = Riser()
    r.act("skip")
    r.act("rset")
    r.block(hit=True, bars=1, rise=1)
    assert not r.pos()["skip"] and not r.pos()["rset"] and r.pos()["state"] == RISING


def test_every_character_sounds():
    for ch in range(7):
        for filt in (0, 4):
            r = Riser()
            r.block(hit=True, bars=1, rise=1, char=ch, filt=filt)
            r.run(12 * BLOCKS16)
            assert loud(r.run(3 * BLOCKS16)), (ch, filt)


def test_cost_per_block():
    """Istruzioni per voce e blocco (prep + render): a riposo, mentre conta, mentre sale (ogni carattere)."""
    def cost(r):
        before = r.steps
        r.block()
        return r.steps - before
    worst = {}
    for ch in range(7):
        for filt in (0, 4):
            r = Riser(count=True)
            r.block(hit=True, bars=1, rise=1, char=ch, filt=filt)
            r.run(8 * BLOCKS16)
            worst[ch, filt] = cost(r)
    idle, counting = Riser(count=True), Riser(count=True)
    counting.block(hit=True, mode=OFF)
    assert cost(idle) < 400 and cost(counting) < 500, (cost(idle), cost(counting))
    assert max(worst.values()) < 7000, worst             # una voce SAMPLER: ~10 500


# ---- build vera: interrupt della CPU #2

@needs_stock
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
    e.uc.mem_write(0x700, struct.pack(">8h", 0, 1 << 8, 1 << 8, RISE << 8, 0, 0, 0, 0))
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
SHARED = 0x1000_0000


def short(u, i):
    a = struct.unpack(">I", u.uc.mem_read(DESC + 52 * i + 48, 4))[0]
    return bytes(u.uc.mem_read(a, 8)).split(b"\0")[0].decode()


def text(u, i, v):
    import idspace_layout as IDL
    buf = 0x4FE0_3000
    u.uc.mem_write(buf, bytes(32))
    if i < 505:
        u.call(u.sym["cm_invoke"], [OBJS + 84 * i + 20, v, buf])
    else:
        fn = u.call(IDL.OBJ_ENTRY, [i]) + 20             # idspace: l'oggetto si costruisce alla prima ricerca
        u.call(u.long(fn + 12), [fn, v, buf])
    return bytes(u.uc.mem_read(buf, 16)).split(b"\0")[0].decode()


def riser_on_track_1(u):
    src = u.tab("SRC")
    trk = u.call(0x4001_FF74, [u.long(src + 116)])
    snd = u.call(0x4000_F04C, [u.long(src + 120), trk])
    assert u.call(0x4002_5594, [snd, 49, trk, 0]) & 0xFF
    return trk, snd


@needs_stock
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
    trk, snd = riser_on_track_1(u)
    data = u.call(u.long(u.long(snd) + 40), [snd])
    w = lambda lix, n=1: list(struct.unpack(f">{n}H", u.uc.mem_read(data + 20 + 2 * lix, 2 * n)))   # noqa: E731
    assert u.uc.mem_read(data + 162, 1)[0] == 44 and w(0x1A) == [4 << 8]
    assert w(0x12, 8) == [0x4000] * 8
    assert w(0x36, 8) == [0x100, 0x1000, 0x400, 0x100, 0, 0, 0, 0]    # DROP HIT BARS 16 RISE 4 MODE RISE SYNC CHAR FILT GAP
    assert u.call(u.sym["cm_menu_cursor_value"], [44]) == 49
    assert u.call(0x4002_5594, [snd, 45, trk, 0]) & 0xFF          # di nuovo SAMPLER: ONESHOT
    assert w(0x1A) == [0]


def close_frame(ui):
    """Come la fine di un frame dell'OS: il draw di sfcore (rs_overlay) dopo la vista."""
    import screens
    ui.call(ui.sym["rs_overlay"], [screens.BM, 0])
    return screens.frame_bytes(bytes(ui.uc.mem_read(screens.FB, screens.W * screens.H // 8)))


def enc(ui, n, steps):
    ev = 0x4FE0_2800
    ui.uc.mem_write(ev, bytes(32))
    ui.put(ev + 12, ">ii", n, steps)
    return ui.call(ui.sym["rs_enc"], [0, ev])


def tick(ui):
    ctrl = 0x4FE0_4000
    ui.uc.mem_write(ctrl + 0x20, b"\0")
    ui.call(ui.sym["rs_tick"], [ctrl])
    return ui.uc.mem_read(ctrl + 0x20, 1)[0]


@needs_stock
def test_pages_texts_and_counter(tmp_path):
    from syn_view import SynView
    import screens
    v = SynView(["riser"], machine=44)
    ui = v.ui
    v.set_value(0, 0x1A, 4 << 8)
    v.set_value(0, 0x37, 16 << 8)
    assert v.knobs() == [0, 0, 0, 0, 539, 540, 541, 542, 10] and v.pages() == 3
    assert v.title() == b"RISER 1/3"
    assert [short(ui, i) for i in (539, 540, 541, 542)] == ["BARS", "RISE", "MODE", "SYNC"]
    v.page(1)
    assert v.knobs() == [543, 497, 498, 499, 544, 501, 502, 500, 10] and v.title() == b"SOUND 2/3"
    assert [short(ui, i) for i in (497, 498, 499, 500, 501, 502, 503, 504)] == \
        ["NOIS", "TONE", "PTCH", "CURV", "FROM", "TO", "GATE", "TAIL"]
    assert [text(ui, 543, k << 8) for k in range(7)] == ["WASH", "REVRS", "SIREN", "LASER", "ROLL", "JET", "BITS"]
    assert [text(ui, 541, k << 8) for k in range(4)] == ["OFF", "RISE", "DOWN", "R+D"]
    assert [text(ui, 542, k << 8) for k in range(2)] == ["BAR", "PHRS"]
    assert [text(ui, 545, k << 8) for k in range(6)] == ["OFF", "1/16", "1/8", "1/4", "1/2", "1BAR"]
    assert text(ui, 539, 16 << 8) == "16"
    assert text(ui, 497, 0x4000) == "0" and text(ui, 497, 0x4A00) == "+10" and text(ui, 499, 0x3400) == "-12"
    v.page(2)
    v.set_value(0, 0x39, RD << 8)
    v.set_value(0, 0x38, 4 << 8)
    assert v.knobs() == [0, 0, 0, 0, 503, 545, 538, 504, 10] and v.title() == b"MOTION 3/3"
    shape = screens.pixels(v.frame())
    assert sum(shape[y][x] for y in range(13, 31) for x in range(16, 128)) > 150
    assert sum(shape[y][x] for y in range(31, 38) for x in range(16, 128)) > 40     # le etichette di A..D
    screens.png(v.frame(), tmp_path / "motion.png")
    v.page(0)
    stopped = v.frame()
    ui.put(SHARED + 0x7C8, ">5B", 0x80 | 5, 2 | RISING << 4, 3, 12 | 0x40, 16)   # 6.1, frase 3, riser dalla 13, SKIP
    running = v.frame()
    rows = screens.pixels(running)
    assert running != stopped and sum(rows[y][x] for y in range(13, 31) for x in range(16, 128)) > 150
    assert not any(rows[y][x] for y in range(13) for x in range(16, 128))
    screens.png(running, tmp_path / "counter.png")
    ui.put(SHARED + 0x7C8, ">5B", 0x80 | 15, 4, 3, 0x3F, 16)                      # ultima battuta: 4 3 2 1
    count = screens.pixels(v.frame())
    assert sum(count[y][x] for y in range(13, 31) for x in range(16, 128)) > 1300
    screens.png(screens.frame_bytes(bytes(ui.uc.mem_read(screens.FB, screens.W * screens.H // 8))),
                tmp_path / "countdown.png")


@needs_stock
def test_knobs_a_to_d_are_actions():
    """A..D delle pagine 1 e 3 scrivono le azioni per la CPU #2 (0x6E0) e consumano l'evento; una per giro;
    su un'altra pagina (o un altro encoder) non fanno nulla."""
    from syn_view import SynView
    v = SynView(["riser"], machine=44)
    ui = v.ui
    v.set_value(0, 0x1A, 4 << 8)
    act = lambda: bytes(ui.uc.mem_read(SHARED + 0x6E0, 4))   # noqa: E731
    v.page(0)
    v.frame()
    close_frame(ui)
    assert enc(ui, 1, 1) == 1 and act()[0] == 0x10          # A: SKIP
    assert enc(ui, 1, 1) == 1 and act()[0] == 0x10          # lo stesso giro: niente di piu'
    for _ in range(8):
        tick(ui)
    assert enc(ui, 1, 1) == 1 and act()[0] == 0x20          # un giro nuovo
    assert enc(ui, 2, -1) == 1 and act()[0] == 0x21         # B: NOW
    assert enc(ui, 3, 1) == 1 and act()[1] == 0x10          # C: RSET
    assert enc(ui, 4, -1) == 1 and act()[2] == 0xFF         # D: NUDGE -1
    assert enc(ui, 5, 1) == 0                               # E: BARS, dell'OS
    v.page(2)
    v.frame()
    close_frame(ui)
    shown = ui.sym["rs_module"]                             # il byte di projstore
    import projstore_layout as PS
    flag = PS.DATA + PS.PARTS["riser"][0]
    assert enc(ui, 1, -1) == 1 and ui.uc.mem_read(flag, 1)[0] == 1     # A: SHOW a sinistra = nascosto
    for _ in range(8):
        tick(ui)
    assert enc(ui, 1, 1) == 1 and ui.uc.mem_read(flag, 1)[0] == 0
    assert enc(ui, 2, 1) == 1 and act()[1] == 0x11          # B: AUD
    v.page(1)
    v.frame()
    close_frame(ui)
    assert enc(ui, 1, 1) == 0                               # SOUND: A e' CHAR
    assert shown


@needs_stock
def test_small_counter_on_other_pages_and_redraws(tmp_path):
    import screens
    u = screens.UI(["riser"])
    trk, _ = riser_on_track_1(u)
    amp = u.tab("AMP")
    u.draw(amp)
    plain = close_frame(u)
    assert not any(screens.pixels(plain)[y][x] for y in range(9) for x in range(100, 128))
    u.put(SHARED + 0x7C8 + 5 * trk, ">5B", 0x80 | 2, 9, 1, 0x3F, 4)            # 3.3 di 4
    u.draw(amp)
    mini = close_frame(u)
    px = screens.pixels(mini)
    assert sum(px[y][x] for y in range(9) for x in range(100, 128)) > 20
    screens.png(mini, tmp_path / "mini.png")
    u.put(SHARED + 0x7C8 + 5 * trk, ">5B", 0x80 | 3, 1, 1, 0x3F, 4)            # ultima battuta: lampeggia
    u.draw(amp)
    last = close_frame(u)
    assert sum(screens.pixels(last)[y][x] for y in range(15) for x in range(94, 128)) > 200
    screens.png(last, tmp_path / "mini_last.png")
    tick(u)
    assert tick(u) == 0                                     # niente di nuovo
    u.put(SHARED + 0x7C8 + 5 * trk, ">5B", 0x80 | 3, 2, 1, 0x3F, 4)            # mezzo movimento dopo, ultima battuta
    assert tick(u) == 1
    u.put(SHARED + 0x7C8 + 5 * trk, ">5B", 0x80 | 3, 3, 1, 0x3F, 4)            # lo stesso mezzo movimento
    assert tick(u) == 0
    u.put(SHARED + 0x7C8 + 5 * trk, ">5B", 0x80 | 3, 4, 1, 0x3F, 4)            # movimento dopo
    assert tick(u) == 1
    import projstore_layout as PS
    u.uc.mem_write(PS.DATA + PS.PARTS["riser"][0], b"\x01")                     # SHOW spento
    u.draw(amp)
    assert close_frame(u) == plain or not any(
        screens.pixels(close_frame(u))[y][x] for y in range(9) for x in range(100, 128))


@needs_stock
def test_main_cpu_cost_per_block():
    """rs_block a ogni blocco (attraverso cm_block): lo stato del sequencer alla CPU #2."""
    import budget
    import screens
    from unicorn import UC_HOOK_CODE
    ui = screens.UI(["riser"])
    n = [0]
    ui.uc.hook_add(UC_HOOK_CODE, lambda *a: n.__setitem__(0, n[0] + 1),
                   begin=ui.sym["rs_block"], end=ui.sym["rs_block"] + 0x40)
    ui.call(ui.sym["rs_block"], [])
    assert 0 < n[0] <= budget.AUDIO_CPU["riser"], n[0]
    ui.call(ui.sym["cm_block"], [0])
    assert struct.unpack(">I", ui.uc.mem_read(SHARED + 0x7F4, 4))[0] == 0   # sequencer fermo


@needs_stock
def test_full_build_binds_riser_and_routes_knobs_a_to_d():
    """La seconda prova: nella build intera le liste di sfcore erano piene e il modulo 7 non era legato (stato 4),
    quindi niente A-D, niente contatore piccolo, niente ridisegni. Ora: tutti legati, e A-D attraverso core_enc."""
    from syn_view import SynView
    import screens
    v = SynView(screens.with_deps(["modulation-skip", "about", "recorder", "lfo3", "arp", "poly", "sample-manager",
                                   "riser"]), machine=44)
    ui = v.ui
    ctrl = 0x4FE0_4000
    ui.uc.mem_write(ctrl, bytes(0x40))
    ui.call(ui.sym["core_tick"], [ctrl])
    st = struct.unpack(">8I", ui.uc.mem_read(ui.sym["sfcore_status"], 32))
    assert st == (1,) * 8, st
    v.set_value(0, 0x1A, 4 << 8)
    v.page(0)
    v.frame()
    ui.call(ui.sym["rs_overlay"], [screens.BM, 0])
    ev = 0x4FE0_2800
    for n in (1, 2, 3, 4):
        ui.uc.mem_write(ev, bytes(32))
        ui.put(ev + 12, ">ii", n, 1)
        assert ui.call(ui.sym["core_enc"], [0x4FE0_6000, ev]) == 1, n
    assert bytes(ui.uc.mem_read(SHARED + 0x6E0, 3)) == bytes([0x11, 0x10, 0x01])
