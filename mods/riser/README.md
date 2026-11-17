# riser

**RISER**: a bar counter on the SYN page, and risers, downlifters and drops of noise and tone that land on the phrase's downbeat. One trig starts the counter, another arms a riser; the trig's p-locks keep the riser's sound, so a song can have several. First machine of the **CUSTOM** section of the machine menu ([custom-machines](../custom-machines), type 4).

## Use

1. Pick **RISER** at the end of the machine menu of a digital track (CUSTOM section).
2. Trig on step 1 with `TRIG` = `RSTRT` and the condition `1ST`: the counter starts at 1.1 and counts phrases of `BARS` bars.
3. Trig with `TRIG` = `ARM`, e.g. with the condition `FILL`: a riser of `RISE` bars ends on the next downbeat. P-lock its sound on that trig.
4. Part mute silences the track; the counter goes on. Stop the sequencer and the counter stops; a trig with the sequencer stopped plays one riser to hear it.

| Page | Knobs |
|---|---|
| **RISER 1/3** | The counter over A–D. `BARS` 1–64 (phrase) · `RISE` 1–64 (riser bars) · `MODE` `RISE` `DOWN` `R+D` `LOOP` · `TRIG` `RSTRT` `ARM` |
| **SOUND 2/3** | `CHAR` archetype · `NOIS` · `TONE` · `PTCH` ±24 semitones · `FILT` `AUTO` `LP` `BP` `HP` `COMB` · `FROM` · `TO` · `CURV` |
| **MOTION 3/3** | The shape over A–D. `GATE` · `GAP` `OFF` `1/16` `1/8` `1/4` `1/2` `1BAR` · `DROP` `STOP` `HIT` `BOOM` · `TAIL` |

- Level: AMP `VOL`. The AMP envelope does not act on RISER (its HOLD ends at 10 s); the FILTER page does.
- `NOIS` `TONE` `FROM` `TO` `CURV` `GATE` `TAIL` are offsets from the archetype: 0 (knob at 64) = as it is.
- The note of the trig is the riser's key: `FROM` and `TO` are semitones from it (±48 around the archetype's).
- The form (`BARS` `RISE` `MODE` `TRIG` `CHAR` `FILT` `GAP` `DROP`) is taken at the trig that arms the riser; the colour (`NOIS` `TONE` `PTCH` `FROM` `TO` `CURV` `GATE` `TAIL`) follows the knobs and the LFOs while it plays.

| `CHAR` | Sound |
|---|---|
| `WASH` | Noise, low-pass opening from low to high |
| `REVRS` | High-passed noise swelling late, as a reversed cymbal |
| `SIREN` | Triangle through a band-pass, vibrato speeding up |
| `LASER` | Saw through a resonant low-pass, fast exponential sweep |
| `ROLL` | Band-passed noise chopped faster and faster (1/4 to 1/32) |
| `JET` | Noise through a comb sweeping up, as a flanger |
| `BITS` | Square and noise at a low sample rate that clears as it rises |

| `MODE` | Does |
|---|---|
| `RISE` | `ARM`: a riser ending on the next downbeat |
| `DOWN` | `ARM`: a downlifter of `RISE` bars from the next downbeat |
| `R+D` | `ARM`: a riser, then a downlifter from the downbeat |
| `LOOP` | A riser at the end of every phrase, no `ARM` needed |

## Counter

`BAR.BEAT` large; `/BARS` (`>8`: a new `BARS` waiting for the next phrase); `PH` phrase number, bars left; the state (`ARM`, `RISE`, `GAP`, `DOWN`); the beats; the phrase as a bar with the riser's span dotted over it. In the last bar of the phrase the whole box turns into a 4-3-2-1 countdown.

| Case | Does |
|---|---|
| `BARS` turned mid-phrase | Counts from the next phrase. A p-lock on the `RSTRT` trig counts at once. |
| `ARM` late | The riser starts on the next 16th, shorter, and still ends on the downbeat. Less than 1/8 left: the next phrase. |
| `ARM` with the counter idle | The counter starts with `RISE` bars to go. |
| `ARM` again while armed or rising | Ignored. During `GAP`: arms the next phrase. |
| `RSTRT` in the last 16th before the downbeat, or just after it | Taken as the downbeat itself: the drop is not lost, the count goes on. |
| `RSTRT` elsewhere | Phrase 1 from now; a riser playing fades out in a few ms. |
| Tempo changes | The counter adds 32 samples × tempo a block: no drift. |

`[!]` The counter starts at the trig as it arrives: microtiming moves the whole count.

`[!]` Needs [sampler](../sampler): it writes the tempo to the voice CPU, and custom-machines' types live with it.

`[!]` On a RISER track the LFO destination `MPAR` (SAMPLER's knob H, index `0x36`) moves `DROP`.

`[!]` A sound saved with RISER opens on an OS without it as SAMPLER's ONESHOT (type 4 unknown).

## How it works

| Part | Detail |
|---|---|
| Parameters | Colour on machine words `0x12`–`0x19` (descriptors 497–504, rewritten by `rs_activate` while a RISER track is shown). Form on [xparams](../xparams) `0x36`–`0x3D`, ids 538–545 ([idspace](../idspace)), with RISER's value texts and graphics. |
| Counter | Voice CPU, per voice: `sub += 32 × tempo` each block, one 16th at 86 400 000 (samples × BPM × 120). Tempo from shared RAM `0x7F0`; the sequencer's state (`0x4008B838`) from RISER's block on the main CPU at `0x7F4`. Position for the display at `0x7C8`, 5 B a voice (`riser.h`). |
| Sound | White noise and a tone, a state-variable filter (or a comb, 512 samples), level and sweep along `CURV`, resonance rising, gate on the 16th grid, sample hold for `BITS`. Drop: `HIT` differentiated noise, `BOOM` a sine falling from two octaves under the note. No OS envelope: the engine does not call the Syntakt's DEC and VCA. |
| Display | Rows 13–35 over knobs A–D, as SAMPLER's waveform. Redrawn on each beat while the page is shown. |

## Test

`tests/test_riser.py`: the engine's blob in the emulator (exact 16ths, tempo change, `ARM` on the downbeat, late `ARM`, `GAP`, drops, `R+D`, `DOWN`, `LOOP`, `BARS` from the next phrase, `RSTRT` near the downbeat, stop and preview, every `CHAR` and the comb, cost); the build's voice CPU with type 4; the main CPU's menu, start values, pages, texts, the counter drawn.

CPU #2, one RISER voice: ~4 000–5 400 instructions per block while it sounds, ~290 counting, ~260 idle (one SAMPLER voice: ~10 500).
