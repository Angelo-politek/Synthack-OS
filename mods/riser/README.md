# riser

**RISER**: a bar counter, on its SYN page and small on every screen, and a riser (or a downlifter) of noise and tone in every phrase, landing on the downbeat. One trig on step 1 keeps it in time; its p-locks are the riser's sound. First machine of the **CUSTOM** section of the machine menu ([custom-machines](../custom-machines), type 4).

## Use

1. Pick **RISER** at the end of the machine menu of a digital track (CUSTOM section).
2. Put one trig on step 1. Press play: the counter starts at 1.1 with the drop (`DROP`, `HIT` to start) and counts phrases of `BARS` bars.
3. Every phrase ends with a riser of `RISE` bars, with the sound of the last trig before it. P-lock that trig (with trig conditions, a different riser each time); `MODE OFF` on it skips that phrase.
4. Part mute silences the track; the counter goes on. Stop: the counter stops. With the sequencer stopped a trig plays one riser to hear it (audition), and the counter stays as it is.

| Page | Knobs |
|---|---|
| **RISER 1/3** | The counter. A–D: `SKIP` `NOW` `RSET` `NUDG` (actions). `BARS` 1–64 · `RISE` 1–64 · `MODE` `OFF` `RISE` `DOWN` `R+D` · `SYNC` `BAR` `PHRS` |
| **SOUND 2/3** | `CHAR` archetype · `NOIS` · `TONE` · `PTCH` ±24 semitones · `FILT` `AUTO` `LP` `BP` `HP` `COMB` · `FROM` · `TO` · `CURV` |
| **MOTION 3/3** | The shape around the downbeat. A–D: `SHOW` `AUD` `SKIP` `NOW` (actions). `GATE` · `GAP` `OFF` `1/16` `1/8` `1/4` `1/2` `1BAR` · `DROP` `STOP` `HIT` `BOOM` · `TAIL` |

**Actions** (knobs A–D of pages 1 and 3, one turn = one action, not saved; the label lights while it waits):

| Action | Does |
|---|---|
| `SKIP` | No riser at the end of this phrase (turn again: back). |
| `NOW` | A riser from now to the next downbeat, shorter. |
| `RSET` | Phrase 1 at the next bar line. |
| `NUDG` | One bar on (right) or back (left), when the count is a bar off. |
| `SHOW` | Right: the small counter on every screen; left: hidden. Saved with the project. |
| `AUD` | Hear the riser now, outside the counter. |

- `SYNC BAR`: a trig in the middle of a phrase (a pattern shorter than `BARS`) moves the counter to the nearest bar line and the phrase goes on. `SYNC PHRS`: phrase 1 from that trig (p-lock it at a new section).
- `MODE`: `RISE` a riser at the end of each phrase; `DOWN` a downlifter of `RISE` bars from each downbeat; `R+D` both; `OFF` none.
- Level: AMP `VOL`. The AMP envelope does not act on RISER (its HOLD ends at 10 s); the FILTER page does.
- `NOIS` `TONE` `FROM` `TO` `CURV` `GATE` `TAIL` are offsets from the archetype: 0 (knob at 64) = as it is. The trig's note is the key: `FROM` and `TO` are semitones from it.
- The form (`BARS` `RISE` `MODE` `SYNC` `CHAR` `FILT` `GAP` `DROP`) is the trig's; the colour (`NOIS` `TONE` `PTCH` `FROM` `TO` `CURV` `GATE` `TAIL`) follows the knobs and the LFOs while it plays.

| `CHAR` | Sound |
|---|---|
| `WASH` | Noise, low-pass opening from low to high |
| `REVRS` | High-passed noise swelling late, as a reversed cymbal |
| `SIREN` | Triangle through a band-pass, vibrato speeding up |
| `LASER` | Saw through a resonant low-pass, fast exponential sweep |
| `ROLL` | Band-passed noise chopped faster and faster (1/4 to 1/32) |
| `JET` | Noise through a comb sweeping up, as a flanger |
| `BITS` | Square and noise at a low sample rate that clears as it rises |

## Counter

- **Page 1**: `BAR.BEAT` large; `OF 16` (`OF 16>8`: a new `BARS` waiting for the next phrase); what comes: `RISE IN 3` (bars), `RISING`, `GAP`, `FALLING`, `SKIP`, `NO RISER`; the phrase as a bar with the riser's span over it. The last bar: the box inverted, `DROP IN` 4-3-2-1 with the beats left (`1.1 IN` with no riser landing). Stopped: `--.-` `PRESS PLAY` `TRIG STEP1`.
- **Every other screen**: `BAR.BEAT` in the top right corner with the phrase under it; in the last bar a larger box flashing on each beat with 4-3-2-1. The first RISER track that is counting. Hidden on page 1 and with `SHOW` off.
- **Page 3**: the riser's volume in time up to the downbeat (the vertical line): its shape is `CURV` (and the archetype), `GATE` cuts holes in it, `GAP` hatched; after the downbeat the tail (`TAIL`) or the downlifter. Under it `4 BARS` (`RISE`) and the drop's name. A bar tick every bar; the counter's place inverted.

| Case | Does |
|---|---|
| `BARS` turned mid-phrase | Counts from the next phrase. |
| A trig in the last 16th before the downbeat | Taken as the downbeat: the drop is not lost. |
| A riser cut short (`NOW`, `RSET`, `NUDG`) | Starts on the next 16th, still lands on the downbeat; less than 1/8 left: none. |
| Tempo changes | The counter adds 32 samples × tempo a block: no drift. |

`[!]` Needs [sampler](../sampler): it writes the tempo to the voice CPU, and custom-machines' types live with it.

`[!]` On a RISER track the LFO destination `MPAR` (SAMPLER's knob H, index `0x36`) moves `DROP`.

`[!]` A sound saved with RISER opens on an OS without it as SAMPLER's ONESHOT (type 4 unknown).

`[!]` The small counter sits where the OS writes a value being turned on knobs D and H, and over the RETRIG page's top right.

## How it works

| Part | Detail |
|---|---|
| Parameters | Colour on machine words `0x12`–`0x19` (descriptors 497–504, rewritten by `rs_activate` while a RISER track is shown). Form on [xparams](../xparams) `0x36`–`0x3D`, ids 538–545 ([idspace](../idspace)), with RISER's value texts and graphics. |
| Counter | Voice CPU, per voice: `sub += 32 × tempo` each block, one 16th at 86 400 000 (samples × BPM × 120). The 16ths always run (auditions), the phrase only while counting. Tempo from shared RAM `0x7F0`; the sequencer's state (`0x4008B838`) from RISER's block on the main CPU at `0x7F4`. Position for the display at `0x7C8`, 5 B a voice (`riser.h`). |
| Actions | Main CPU → voice CPU at shared RAM `0x6E0`, 4 B a voice: counters of SKIP, NOW, RSET, AUD and the bars of NUDGE; the voice CPU acts on each change. |
| sfcore | Module 7: the encoder event (knobs A–D of pages 1 and 3, the OS does nothing there), the draw after each frame (the small counter), the UI tick (a redraw when the counter shown moves: each beat, each half beat in the last bar). |
| Sound | White noise and a tone, a state-variable filter (or a comb, 512 samples), level and sweep along `CURV`, resonance rising, gate on the 16th grid, sample hold for `BITS`. Drop: `HIT` differentiated noise, `BOOM` a sine falling from two octaves under the note. No OS envelope: the engine does not call the Syntakt's DEC and VCA. |
| `SHOW` | One byte of [projstore](../projstore). |

## Test

`tests/test_riser.py`: the engine's blob in the emulator (exact 16ths, tempo change, a riser every phrase on the downbeat, `MODE OFF` and a lock per phrase, `SYNC BAR`/`PHRS`, a trig on the downbeat, `GAP`, drops, `R+D`, `DOWN`, `BARS` from the next phrase, audition with the sequencer stopped, stop, the five actions, every `CHAR` and the comb, cost); the build's voice CPU with type 4; the main CPU's menu, start values, pages and texts, knobs A–D, the small counter on the AMP page, the tick's redraws, `SHOW`.

CPU #2, one RISER voice: ~4 000–5 400 instructions per block while it sounds, ~290 counting, ~260 idle (one SAMPLER voice: ~10 500).
