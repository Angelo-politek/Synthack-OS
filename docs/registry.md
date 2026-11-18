# Shared resources (OS 1.42)

Generated from `tools/build/registry.py` (`python tools/build/registry.py`); `tests/test_registry.py` checks every `patch.json` against it. **A new mod claims its space there first.**

## Mod area (RAM `0x444e48d0`, offsets)

| From | To | Mod | Use |
|---|---|---|---|
| `0x0000` | `0x2000` | master-comp | code and data |
| `0x2000` | `0x4000` | readable-values | code and data |
| `0x4000` | `0x5000` | perf-fx | code and data |
| `0x5000` | `0x5800` | dual-mono | dualmono2.c; header read by fx3 at +0x5000 (dualmono_layout.py) |
| `0x5800` | `0x6700` | sy-fm4 | main CPU side: pages, algorithm drawings, page 1/3 names |
| `0x6700` | `0x6dc0` | xparams | table (xparams_layout.TABLE), storage tables, sound loader, shared RAM publisher |
| `0x6dc0` | `0x7000` | cpu-meter | code and data: audio interrupt load on screen (diagnostic) |
| `0x7000` | `0x7200` | projstore | code (the bytes saved with the project: +0x58000) |
| `0x7200` | `0x7400` | kitstore | code |
| `0x7400` | `0x7420` | modarea | boot list: 8 pointers, called after unpacking (BOOT_SLOTS) |
| `0x7420` | `0x7e00` | syn-pages | machine table (synpages_layout.TABLE), SRC view: pages, titles, drawing |
| `0x7e00` | `0x8000` | vparams | code |
| `0x8000` | `0x8180` | vparams | table: 32 entries of 12 B, one per virtual parameter (VPARAMS_SLOTS) |
| `0x8180` | `0xa000` | modulation-skip | code (Synfact port), shadow of the machine data; hot data in SRAM (SRAM) |
| `0xa000` | `0xdff0` | fx3 | code and data |
| `0xdff0` | `0xf000` | fx3 | delay line (+0xE000, 4 KB); +0xDFF0..+0xE000 unused since 2026-11-05 |
| `0xf000` | `0xfff0` | fastmix | code and data: faster OS audio routines |
| `0xfff0` | `0x00018000` | long-samples | Synfact HZFS storage, plan and upload of long samples (GPL-2.0-or-later) |
| `0x00018000` | `0x0001b000` | sampler | main CPU side: pages, sample menu, one list of samples, knob graphics, waveform, value texts, tempo |
| `0x0001b000` | `0x0001b020` | sfcore | module table: 8 pointers to Synfact module descriptors, written by each port (SFCORE_SLOTS) |
| `0x0001b020` | `0x0001b040` | **free** |  |
| `0x0001b040` | `0x0001fff0` | sfcore | Synfact core subset: event bus, adapters, native transactions, host API (GPL-2.0-or-later) |
| `0x0001fff0` | `0x00020000` | **free** |  |
| `0x00020000` | `0x00026000` | recorder | Synfact recorder port: code and data (PCM in the OS heap) |
| `0x00026000` | `0x0002a000` | lfo3 | third LFO (Synfact port): engine (source of the SRAM copy), page, actions |
| `0x0002a000` | `0x0002b800` | about | code and data |
| `0x0002b800` | `0x0002e000` | sample-manager | code and data |
| `0x0002e000` | `0x0002e010` | custom-machines | client table (cm_layout.TABLE): 4 pointers, written by each client's cm_register |
| `0x0002e010` | `0x0002ec00` | custom-machines | host on the main CPU: machine menu, value texts and graphics, SYN pages of machine 44 |
| `0x0002ec00` | `0x00031000` | riser | RISER on the main CPU: descriptors, value texts, knob graphics, three SYN pages, the counter's display |
| `0x00031000` | `0x00032000` | **free** | for new mods: code and data |
| `0x00032000` | `0x00038000` | arp | arpeggiator (Synfact port): code and data |
| `0x00038000` | `0x0003e000` | poly | POLY (Synfact port): groups, voice allocation, TRIG page 3 (GPL-2.0-or-later) |
| `0x0003e000` | `0x0003fff0` | idspace | code; descriptors, object definitions and pages the mods write (idspace_layout) |
| `0x0003fff0` | `0x00040000` | **free** |  |
| `0x00040000` | `0x0004c000` | idspace | runtime: descriptor table copy (569 x 52 B), mod parameter objects, packed LFO DEST rows (+0xA000) |
| `0x0004c000` | `0x00058000` | recorder | BSS of the recorder (runtime RAM only, zeroed by the loader) |
| `0x00058000` | `0x00058200` | projstore | the bytes saved with the project (projstore_layout: SIZE, PARTS) |
| `0x00058200` | `0x0005c000` | arp | BSS of the arpeggiator (runtime RAM only, zeroed by the loader) |
| `0x0005c000` | `0x0007fff0` | **free** | for new mods: runtime RAM only |

Boot list (`+0x7400`, 8 pointers called after unpacking): slot 0 sy-fm4, slot 1 sampler, slot 2 xparams, slot 3 sfcore, slot 4 idspace, slot 5 custom-machines, slot 6 riser.

sfcore module table (`+0x1b000`, 8 pointers, initialized in this order): slot 0 modulation-skip, slot 1 about, slot 2 recorder, slot 3 lfo3, slot 4 arp, slot 5 poly, slot 6 sample-manager, slot 7 riser.

New mods claim in `mods/<name>/claims.json` (keys: `boot_slot`, `destx`, `engine`, `ids`, `modarea`, `pages`, `sfcore_slot`, `shared_ram`, `vparams`), inside the free zones marked for new mods. `python tools/new_mod.py <name>` writes it.

## SRAM (CPU #1, internal: never a cache miss)

Free tails that the stock boot zeroes: `0x80007330–0x80008000`, `0x8000f860–0x80010000`.

| From | To | Mod | Use |
|---|---|---|---|
| `0x80007330` | `0x80007780` | lfo3 | copy of the LFO3 kernel (render.s) from +0x10 |
| `0x80007780` | `0x80008000` | modulation-skip | destinations: address, value before and after (6 B each) |
| `0x8000f860` | `0x8000fc20` | lfo3 | LFO3 state, RNG and parameter bank (944 B) from +0x10 |
| `0x8000fc20` | `0x80010000` | modulation-skip | state, input tables, destination bitmap |


## Engine area (CPU #2, `mods/modarea7`, RAM `0x47000000`, offsets)

| From | To | Mod | Use |
|---|---|---|---|
| `0x0000` | `0x4000` | sy-fm4 | voice engine (engine 4) and its state |
| `0x4000` | `0x00020000` | sampler | voice engine (engine 11), interpolation table, zero-crossing grids |
| `0x00020000` | `0x00020400` | long-samples | runtime receiver of long samples (engine/rx.c), end of the audio interrupt |
| `0x00020400` | `0x00020600` | custom-machines | engine 11 prep/render, handed per voice to the client of the sound's type |
| `0x00020600` | `0x00026000` | riser | RISER voice engine (cm_engine_t first, cm_layout.ENGINE_CLIENTS) and its state |

## Shared RAM (CPU #1 at `0x10000000` + offset, CPU #2 at offset)

| From | To | Owner | Use |
|---|---|---|---|
| `0x0000` | `0x01b0` | OS | voice frames: 0x1B0 B from 0x80002000 every block (eDMA ch. 47) |
| `0x01b0` | `0x05b0` | OS | voice output: 8 x 32 x int32 back to CPU #1 |
| `0x05b0` | `0x0630` | sampler | waveform: request +0x5B0, slot +0x5B4, columns done +0x5B6, length +0x5B8, address +0x5BC, 112 peaks +0x5C0 |
| `0x0640` | `0x06e0` | xparams | machine words, logical indices 0x11..0x1a of each digital track as set (locks applied, not smoothed), 20 B a track |
| `0x06e0` | `0x0700` | riser | RISER live actions, 4 B a voice (riser.h), written by the main CPU |
| `0x0700` | `0x0780` | xparams | logical indices 0x36..0x3d of each digital track, locks applied (sy-fm4 pages 2/3 and 3/3, sampler knob H) |
| `0x0780` | `0x07c8` | long-samples | the project's list of long samples: 'LSM1' +0x780, count +0x784, 64 positions +0x788 (index in the CPU #2 table, 0xFF = empty), read by the SAMPLER engine |
| `0x07c8` | `0x07f0` | riser | RISER counter, 5 B a voice (riser.h), written by the voice CPU |
| `0x07f0` | `0x07f4` | sampler | tempo, BPM x 120 |
| `0x07f4` | `0x07f8` | riser | sequencer running, written by RISER's block on the main CPU |
| `0x0800` | `0x1000` | OS | boot-time upload window; after boot 0x800..0xC00 is long-samples' runtime upload window (Synfact's: request +0x800, answer +0x818, data +0x820) |

## Section 3 free fill (`0x40339740–0x4033a000`)

| From | To | Mod | Use |
|---|---|---|---|
| `0x40339740` | `0x40339be0` | splash | code, logo, animation entries |
| `0x40339be0` | `0x40339d80` | dual-mono | dualmono.S (input VCAs, names) |
| `0x40339d80` | `0x4033a000` | modarea | mod-area loader |

## Zero in stock but read by the OS — not free

| From | To | Why |
|---|---|---|
| `0x402abc3c` | `0x402cbc3c` | two 128x128 tables of longs read by 0x400AD480 (conversion of loaded sounds/kits); rows are zero but read |

Zero bytes are not free space: check that no code reads them (pointers, tables indexed from a nearby base) before using them, and register them here.

## vparams slots

| Slot | Mod | Id |
|---|---|---|
| 0 | master-comp | 514 |
| 1 | master-comp | 515 |
| 2 | master-comp | 516 |
| 3 | master-comp | 517 |
| 4 | master-comp | 518 |
| 5 | master-comp | 519 |
| 6 | master-comp | 520 |
| 7 | fx3 | 513 |
| 8 | fx3 | 144 |
| 9 | fx3 | 505 |
| 10 | fx3 | 506 |
| 11 | fx3 | 507 |
| 12 | fx3 | 509 |
| 13 | fx3 | 510 |
| 14 | fx3 | 511 |
| 15 | fx3 | 508 |
| 16 | fx3 | 512 |
| 17 | dual-mono | 129 |
| 18 | dual-mono | 130 |
| 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31 | **free** | |

## Parameter ids

| Id | Mod | Use |
|---|---|---|
| 47 | perf-fx | QNT (Mod A DEST): quantized retrig, Retrig page |
| 48 | perf-fx | Perf FX 1 (Mod A M1) |
| 49 | perf-fx | Perf FX 2 (Mod A M2) |
| 50 | perf-fx | Perf FX 3 (Mod A M3) |
| 51 | perf-fx | Perf FX 4 (Mod A M4) |
| 72 | fx3 | SND3 (amp "Delay Time", saved per track) |
| 125 | dual-mono | IN R: alias of BAL |
| 129 | dual-mono | DEL: R side while the IN R page is open |
| 130 | dual-mono | REV: R side while the IN R page is open |
| 144 | fx3 | FX track SND3, FX track AMP page (was hidden FX amp "Delay Time", NRPN cleared) |
| 190 | sy-fm4 | SYN page 1/3 TUNE (SY TONE's TUNE, renamed) |
| 191 | sy-fm4 | SYN page 1/3 RAT2 (SY TONE's RATIO, renamed) |
| 192 | sy-fm4 | SYN page 1/3 LEV2 (SY TONE's MOD, renamed) |
| 193 | sy-fm4 | SYN page 1/3 FDBK (SY TONE's FDBK, renamed) |
| 194 | sy-fm4 | SYN page 1/3 DEC2 (SY TONE's MENV, renamed) |
| 195 | sy-fm4 | SYN page 1/3 PNCH (SY TONE's PNCH, renamed) |
| 196 | sy-fm4 | SYN page 1/3 OVER (SY TONE's OVER, renamed) |
| 197 | sy-fm4 | SYN page 1/3 DEC1 (SY TONE's DEC, renamed) |
| 497 | sampler | SAMPLER knob A TUNE (was SP TWINSHOT TUN1) |
| 498 | sampler | SAMPLER knob B PLAY (was SP TWINSHOT SMP1) |
| 499 | sampler | SAMPLER knob C BR (was SP TWINSHOT FLT1) |
| 500 | sampler | SAMPLER knob G LOOP/BARS/GRID, lix 0x18 (was SP TWINSHOT MIX) |
| 501 | sampler | SAMPLER knob E STRT/SEG/SLICE (was SP TWINSHOT TUN2) |
| 502 | sampler | SAMPLER knob F LEN/MODE (was SP TWINSHOT SMP2) |
| 503 | sampler | SAMPLER knob H LEV, lix 0x19 (the machine type in lix 0x1A, set from the machine menu) (was SP TWINSHOT OVER) |
| 504 | sampler | SAMPLER knob D SAMP, lix 0x15 (was SP TWINSHOT DEC1) |
| 505 | fx3 | FX3 page (idspace) |
| 506 | fx3 | FX3 page (idspace) |
| 507 | fx3 | FX3 page (idspace) |
| 508 | fx3 | FX3 page (idspace) |
| 509 | fx3 | FX3 page (idspace) |
| 510 | fx3 | FX3 page (idspace) |
| 511 | fx3 | FX3 page (idspace) |
| 512 | fx3 | FX3 page (idspace) |
| 513 | fx3 | external input SND3 (idspace) |
| 514 | master-comp | compressor (idspace) |
| 515 | master-comp | compressor (idspace) |
| 516 | master-comp | compressor (idspace) |
| 517 | master-comp | compressor (idspace) |
| 518 | master-comp | compressor (idspace) |
| 519 | master-comp | compressor (idspace) |
| 520 | master-comp | compressor (idspace) |
| 521 | sy-fm4 | SYN pages 2/3 and 3/3 ALGO (idspace) |
| 522 | sy-fm4 | SYN page 2/3 RAT3 (idspace) |
| 523 | sy-fm4 | SYN page 2/3 LEV3 (idspace) |
| 524 | sy-fm4 | SYN page 2/3 DEC3 (idspace) |
| 525 | sy-fm4 | SYN page 2/3 RAT4 (idspace) |
| 526 | sy-fm4 | SYN page 2/3 LEV4 (idspace) |
| 527 | sy-fm4 | SYN page 2/3 DEC4 (idspace) |
| 528 | sy-fm4 | SYN page 2/3 DET (idspace) |
| 529 | sampler | knob H of page 2/2 (index 0x36) as an LFO destination (idspace) |
| 530 | lfo3 | LFO3 page SPD (idspace, index 0x3e) |
| 531 | lfo3 | LFO3 page MULT (idspace, index 0x3f) |
| 532 | lfo3 | LFO3 page FADE (idspace, index 0x40) |
| 533 | lfo3 | LFO3 page DEST (idspace, index 0x41) |
| 534 | lfo3 | LFO3 page WAVE (idspace, index 0x42) |
| 535 | lfo3 | LFO3 page SPH (idspace, index 0x43) |
| 536 | lfo3 | LFO3 page MODE (idspace, index 0x44) |
| 537 | lfo3 | LFO3 page DEP (idspace, index 0x45) |
| 538 | riser | RISER DROP (idspace, index 0x36) |
| 539 | riser | RISER BARS (idspace, index 0x37) |
| 540 | riser | RISER RISE (idspace, index 0x38) |
| 541 | riser | RISER MODE (idspace, index 0x39) |
| 542 | riser | RISER SYNC (idspace, index 0x3a) |
| 543 | riser | RISER CHAR (idspace, index 0x3b) |
| 544 | riser | RISER FILT (idspace, index 0x3c) |
| 545 | riser | RISER GAP (idspace, index 0x3d) |

Ids without a page often carry a MIDI CC or are aliases: clear the CC, check aliases. Ids 505–568 exist only with [idspace](../mods/idspace). See [ui-parameters.md](ui-parameters.md#hidden-ids-used-by-the-mods).

## Pages

| Page | Mod | Use |
|---|---|---|
| 25 | fx3 | REVERB page 2 (was OB8) |
| 37 | dual-mono | IN R in the MIXER tab (idspace page) |
| 38 | lfo3 | third page of the LFO tab (idspace page) |

## Saved with the kit / project

| Store | Mod | Slots |
|---|---|---|
| kitstore | dual-mono | block 0 word 0, block 0 word 1, block 0 word 2 |
| kitstore | fx3 | block 1 word 0 |
| projstore | long-samples | 0–132 |
| projstore | arp | 132–420 |
| projstore | riser | 420–424 |
