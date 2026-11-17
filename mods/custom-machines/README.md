# custom-machines

Machines added to the machine menu without replacing a stock one: they are **types** of machine 44, as SAMPLER's ONESHOT, WERP, REPITCH and SLICE. Types 0–3 are SAMPLER's; from type 4 they go in a **CUSTOM** section at the end of the menu. Used by [sampler](../sampler) and [riser](../riser) (type 4).

## How it works

| Part | Detail |
|---|---|
| Type | Logical index `0x1A` of the sound (the overdrive's word), `type << 8`: saved with the sound. Menu value = 45 + type (45–52). The OS only ever stores machine 44. |
| Menu | The hooks SAMPLER had until 2026-11-17: list (`0x400264B6`, bound 53), names, category (`0x4002EEB4`; 15 = CUSTOM, no stock icon), cursor, opening, confirm, machine knob, `0x40025594`. Picking a type sets machine 44, the type, and the client's start values. |
| Descriptors 497–504 | Value texts and knob graphics (`+20`, `+36`) go to the client of the active track's type; an id it does not handle gets SP TWINSHOT's stock prototype. The client's `activate` rewrites names, ranges and logical indices. |
| SYN pages | One [syn-pages](../syn-pages) entry for machine 44; page count, records, titles and drawing from the type's client. |
| Voice CPU | Engine 11's prep and render: the type from the machine words as set ([xparams](../xparams), shared RAM `0x640`), the type word zeroed in the frame (the overdrive runs after the engines), the client's prep/render. |
| Without SAMPLER | Type 0 has no client: machine 44 is SP TWINSHOT again (its `0x1A` is OVER, not a type) and no type is shown. |

## Writing a client

1. Claim mod area, engine area, a boot slot and, if needed, parameter ids (`claims.json`).
2. Main CPU: a `cm_client_t` (`cm.h`): types, menu names, category, pages, `activate`, value texts, graphics, page callbacks, start values, per-block function. `cm_register(&client)` from the boot list (`-DCM_TABLE=` from `tools/build/cm_layout.py`).
3. Voice CPU: a `cm_engine_t` first in the engine blob (`'CMEN'`, types, prep, render), at an offset listed in `cm_layout.ENGINE_CLIENTS`.
4. Parameters: 8 machine words (`0x12`–`0x19`, descriptors 497–504; smoothed in the frame, as set at shared RAM `0x640`) and 8 xparams indices (`0x36`–`0x3D`, shared RAM `0x700`): 16, saved and p-lockable.

`[!]` Elsewhere in the OS (machine name, LFO destination names of 497–504 when another type is active) machine 44 shows as `SAMPLER`.

## Test

`tests/test_sampler.py` (menu, texts, pages and engine of the four types through the host); `tests/test_riser.py` (type 4: CUSTOM category, start values, pages, the engine reached through engine 11).
