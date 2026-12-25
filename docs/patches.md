# Patches: the JX-8P factory tones

fm1-8p ships the 32 factory tones of the Roland JX-8P, with their factory names, as its patches
(Eric's decision in #75: patch data and names only; no Roland logos or panel art, and the README
disclaimer stays). The playable module boots on tone 17, **SOUNDTRACK**.

| Path | What it is |
| --- | --- |
| `data/jx8p-factory-1-32.syx` | the source: the 32 tones as JX-8P SysEx (APR messages), unchanged |
| `tools/jx8p.py` | the converter: SysEx to engine values, and the C table |
| `firmware/patches.c` | the table, generated. Do not edit it |
| `firmware/patches.h` | the table's fields (hand-written; a test checks it against the converter) |
| `tests/test_jx8p.py` | the converter's tests (`make check-patches`, part of `make check`) |
| `tests/test_patches.c` | every patch fits the engine's ranges (`make test`) |

To regenerate the table after changing the converter: `python3 tools/jx8p.py`.
`make check-patches` fails while `firmware/patches.c` is stale.

## Where the data comes from

- File: `JX-8P_Factory_Patches_1_through_32.zip`, from the "Factory JX-8P Patches" entry of the
  Super JX Zone's patch page, <https://llamamusic.com/super-jx/patches.html>, which links it on
  OneDrive: <https://1drv.ms/u/s!Agw-RS0C2EHVjWVD0rQIHzcbZepa?e=rPrO3c>. Downloaded 2026-11-10.
- sha256 of the zip: `1ed096b200176c0482ba736286e5f5f4fd5c5aaafb384778441be3106117814e`.
- It holds one file, `FACTORY BANK 1-32.syx` (2496 bytes), checked in unchanged as
  `data/jx8p-factory-1-32.syx`, sha256
  `afdea5a1ada435dc2e705fe56eb9b2c110772889dc018bd1628d3e70bc37722b`.
- It is 32 pairs of messages: an APR (`F0 41 35 00 21 20 01`, 59 data bytes, `F7`) with the tone,
  then a program write (`F0 41 34 ...`) that stores it in memory slot 1..32. The converter reads
  the APRs and skips the rest.
- The names and order match the factory list (synthmania, <https://www.synthmania.com/jx-8p.htm>):
  PIANO 1 to PSYCHMELLO, SOUNDTRACK at 17.
- License: none is stated. The data is Roland's 1985 factory programming, shared by owners for
  decades. Eric decided to ship it; the source is recorded here.

## The JX-8P tone parameters

An APR's 59 data bytes, numbered 0..58, are the tone: bytes 0..9 the name (ASCII, 10 characters),
10 unused, then the parameters below. The numbers are the SysEx parameter numbers of F. Vecoven's
JX8P manual ("SYSEX IPR and CC parameters", <https://www.vecoven.com/jx8p/downloads8P/files/JX8P.pdf>),
which also gives the PG-800 numbers (11..94) shown in the second column. Bytes 23..25 and 57 are
unused (127 in most factory tones).

Every value is 0..127. The 4-position switches send 0, 32, 64 or 96: the position is the value
divided by 32. The 3-position ones (CHORUS, LFO WAVE) take 0..31, 32..63 and 64..127.

| Byte | PG-800 | Parameter | Values |
| --- | --- | --- | --- |
| 11 | 11 | DCO-1 RANGE | 16', 8', 4', 2' |
| 12 | 12 | DCO-1 WAVEFORM | noise, square, pulse, sawtooth (see below) |
| 13 | 13 | DCO-1 TUNE | -12..+12 semitones (see below) |
| 14 | 14 | DCO-1 LFO | depth 0..127 |
| 15 | 15 | DCO-1 ENV | depth 0..127 |
| 16 | 21 | DCO-2 RANGE | as 11 |
| 17 | 22 | DCO-2 WAVEFORM | as 12 |
| 18 | 23 | CROSS MOD | off, SYNC 1, SYNC 2, X-MOD |
| 19 | 24 | DCO-2 TUNE | as 13 |
| 20 | 25 | DCO-2 FINE TUNE | about -53..+47 cents, 67 center (PG-8X, #256) |
| 21 | 26 | DCO-2 LFO | depth |
| 22 | 27 | DCO-2 ENV | depth |
| 26 | 31 | DCO DYNAMICS | off, 1, 2, 3 |
| 27 | 32 | DCO ENV MODE | ENV-2 inverted, ENV-2, ENV-1 inverted, ENV-1 |
| 28 | 41 | MIX DCO-1 | level |
| 29 | 42 | MIX DCO-2 | level |
| 30 | 43 | MIX ENV | DCO-2 level envelope depth |
| 31 | 44 | MIX DYNAMICS | off, 1, 2, 3 |
| 32 | 45 | MIX ENV MODE | as 27 |
| 33 | 51 | HPF | 0, 1, 2, 3 |
| 34 | 52 | VCF FREQ | cutoff |
| 35 | 53 | VCF RES | resonance |
| 36 | 54 | VCF LFO | depth |
| 37 | 55 | VCF ENV | depth |
| 38 | 56 | VCF KEY | key follow |
| 39 | 57 | VCF DYNAMICS | off, 1, 2, 3 |
| 40 | 58 | VCF ENV MODE | as 27 |
| 41 | 61 | VCA LEVEL | level |
| 42 | 63 | VCA DYNAMICS | off, 1, 2, 3 |
| 43 | 64 | CHORUS | off, I, II |
| 44 | 71 | LFO WAVEFORM | random, square, triangle |
| 45 | 72 | LFO DELAY | time |
| 46 | 73 | LFO RATE | rate |
| 47..50 | 81..84 | ENV-1 A, D, S, R | time, time, level, time |
| 51 | 85 | ENV-1 KEY | off, 1, 2, 3 |
| 52..55 | 91..94 | ENV-2 A, D, S, R | as ENV-1 |
| 56 | 95 | ENV-2 KEY | off, 1, 2, 3 |
| 58 | 62 | VCA MODE | gate (0..63), ENV-2 (64..127) |

Sources for the value ranges: the Vecoven manual (numbers), gravestench's jx8p_patcher definition
file (<https://github.com/gravestench/jx8p_patcher>, `patchDefinition.txt`: the switch ranges, the
cross mod and VCA modes), Roland's JX-08 reference (the JX-8P controls and their positions,
<https://static.roland.com/manuals/jx-08_reference/eng/17811863.html>), and the JX-8P owner's
manual (cross mod modes: sync, sync with cross mod, cross mod, off).

Two encodings are **inferred from the factory data**, not documented in any of these sources:

- **Waveform order.** jx8p_patcher lists 0 noise, 32 sawtooth, 64 pulse, 96 square, and the Kiwi-8P
  manual's CC map (for its own firmware) the same. But with that order the factory strings, brass,
  organs and pianos would all be square waves and SQUARELEAD a sawtooth. Roland lists the
  positions sawtooth, pulse, square, noise from the top, so the converter takes 0 noise, 32
  square, 64 pulse, 96 sawtooth: then the brass and strings are saws and SQUARELEAD is square.
- **TUNE.** 25 semitone steps in 0..127, but not evenly: FAT FIFTH's DCO-2 (97) and ORGAN 1's (96)
  must be a fifth (+7) and the unisons of LO STRINGS (66 and 60), HI STRINGS (69 and 59) and PIPE
  ORGAN (58 and 58) unisons, which no even spacing gives. The converter takes value / 4 with a dead
  band at the center: 56..71 is 0, then one semitone per 4 (72..75 is +1, 96..99 is +7) up to +12,
  and the same down to -12.

## How each parameter maps

Engine units are those of `engine/fm1_8p.h` (cents, ms, per mille, modes). Curves that are an
estimate, not a measurement, are marked *est.*; Eric's listening against PG-8X decides them.

| JX-8P | Engine field | Mapping |
| --- | --- | --- |
| RANGE + TUNE | `osc1_octave`, `osc1_coarse_semis`, `osc2_octave`, `osc2_coarse_semis` | 16' is octave -1, 8' 0, 4' +1, 2' +2; for each DCO, whole octaves of range + tune go to its octave and the rest to its coarse (#108), so every patch plays at its own pitch (before #108, DCO-1 had no coarse and MUSIC BOX played 4 semitones down, WINDCHIMES 9 down) |
| WAVEFORM | `osc1_wave`, `osc2_wave` | noise, square, pulse (25 % wide, *est.*), saw |
| FINE TUNE | `osc2_fine_cents` | (value - 67) x 100 / 127, as PG-8X plays it (#256, measured on PG-8X 3.0 against DCO-1: about 0.787 cents a step, -54.2 / -4.5 / +45.7 cents re A440 at 0 / 64 / 127, DCO-1 itself 1.5 flat there; CHURCHBELL's beat rates in the 2.0.13 reference agree). Before #256 it was (value - 64) x 50 / 64, about 3 cents sharp everywhere |
| MIX DCO-1, DCO-2 | `osc1_level_permille`, `osc2_level_permille` | each byte over 127; the DCOs sum, as PG-8X 2.0.13's mixer does (measured, #102) |
| VCA LEVEL | `amp_level_permille` | 0.30 dB a step below 127, linear in dB down to 0 (−38.1 dB, not silent), as PG-8X 2.0.13 plays it (measured within 0.1 dB at 127, 112, 96, 88, 64, 32, 16, 8, 4, 1, 0). It scales the voices' sum (the output's gain), live: a held note follows a change, gliding with `setting_glide` (#169) |
| MIX ENV, MIX ENV MODE | `osc_mix_env_permille`, `osc_mix_env_source` | depth x envelope is added to DCO-2's level byte (taken away when inverted), clamped to 0..127, as PG-8X 2.0.13 plays it (measured, #102); `osc_mix_env_permille` is the depth over 127, signed. It follows envelope 2 (`osc_mix_env_source` 1) for ENV-2, else the filter envelope, which runs ENV-1's own times (#59). With the VCA on GATE envelope 2 runs apart from the VCA (#63), so this holds there too. 19 of the 32 tones use MIX ENV at full depth on ENV-1, so DCO-2 swells in with the filter envelope and holds at its own level plus the sustain's share. With DCO-1 at 0 osc1 is off |
| CROSS MOD | `osc_sync`, `osc_ring` | `osc_sync` on for SYNC 1 and SYNC 2; `osc_ring` (`PATCH_XMOD_AM`) on for SYNC 2 and X-MOD. The ring is PG-8X 2.0.13's measured law (#105), not the engine's FM (`osc_xmod`): DCO-2's signal becomes x2 (a + b m1) + c m1 before its level into the sum, m1 being DCO-1's wave at peak 1 (b near -1: nearly full AM by an inverted DCO-1). a / b / c are 1.12 / -0.85 / 0.235 for a DCO-1 saw, 1.66 / -1.0 / 0.15 for pulse (fit at PG-8X's 2-3 % pulse), 0.84 / -0.83 / 0.21 for square, and 1.0 / -1.0 / 0 for noise (not measured); b is fitted against the clean wave, as PG-8X's peaks overshoot its plateau. Held to +-4.0, and so is its sum with DCO-1. The law is asymmetric (with squares at full, one of its four levels reaches about -2.46 with DCO-1), so a hold at +-2.0 cut one side and left DC (#266). Every wave pair peaks under 3.9 (3.868 at 44.1 kHz: a ringed pair of spikes), except that at 8 kHz a synced pair of spikes reaches the hold, cross-mod on or off. A product, so no pitch moves; it is PG-8X's +1.9 dB on SYNC 2 and X-MOD. With MIX DCO-2 at 0 it is silent |
| HPF | `highpass_step` | as PG-8X 2.0.13 plays it (2026-11-10 probe, noise against its HPF 1): position 1 is flat, so step 0; 2 and 3 are steps 2 and 3 (PG-8X -17.2 / -27.6 dB at 30 Hz, ours -18.4 / -25.9; within about 2 dB from 60 Hz up). Position 0 is a bass boost on PG-8X (+6.5 dB at 30 Hz, +2 dB from 500 Hz up) the engine lacks, so step 0 (flat) for now: #93. Step 1 (100 Hz) is not used by the converter |
| VCF FREQ | `filter_cutoff_cents` | 0.0988 x value^2 + 115.03 x value - 1474 cents from MIDI note 0 (about 1.2 to 1.4 semitones a step), fitted so the engine's resonant peak lands on PG-8X 2.0.13's (filter sweep 2026-11-11, VCF RES 96-127, noise in, no key follow, C4): within 0.45 semitone over 48..112 by that sweep, the same at each RES. Measured with a sine on the engine's filter (`tests/test_filter.c`, `resonant_peak_lands_on_pg8x_at_each_vcf_freq`), the peak is within 25 cents of PG-8X's over 48..96; at 112 (9.6-9.7 kHz) it is -15 cents at RES 112 and +60 / -50 at RES 96 / 127, where the peak's place near Nyquist is the warp's (#130). Below 13 it clamps to 0 (8.2 Hz). VCF KEY and VCF ENV add to it in knob steps, on this curve (below; #253). The engine keeps the peak the same distance under the cutoff up to near Nyquist (`engine/filter.c`, warp). PG-8X's knee is sharper, so by `match.py --param VCF_FREQ`'s asymptote reading the engine's cutoff reads lower than PG-8X's at the same peak |
| VCF RES | `filter_resonance_permille` | a table (`tools/jx8p.py` `RESONANCE_PERMILLE`, linear between its points) fitted to PG-8X 2.0.13's peak over the passband (`match.py --param VCF_RES`, VCF FREQ 64, 2026-11-10): 64 is 400 (+4 dB), 80 575 (+8), 96 795 (+16), 112 900 (+24), 127 935 (+31). It keeps PG-8X's hump: +6.5 dB at 32, down to +3.7 at 56 (likely PG-8X's own curve, but it is the reference). The filter matches PG-8X's shape with resonance too: the peak's place under the cutoff, the passband level and the treble against the bass (docs/fixed-point.md, Filter, #98) |
| VCF KEY | `filter_key_track_permille`, `filter_cutoff_cents` | 0.0955 knob steps an octave above C2 per KEY unit, added to VCF FREQ before the curve, as PG-8X plays it (#253, measured on PG-8X 3.0: KEY 127 adds 47.9-48.2 steps at C6, KEY 73 27.8-28.2, at FREQ 40 and 70 alike). The engine takes it in linear cents: 115.03 x 0.0955 x value / 1.2 per mille (1163 at 127). That is the 1.29 octaves an octave of `match.py --param VCF_KEY` (#95) on the curve's middle; lower on the curve a step is fewer cents, higher more. PG-8X pivots at C2 and the engine at C4, so `filter_cutoff_cents` is the curve at FREQ plus the key's steps from C2 to C4: every note then gets PG-8X's cutoff |
| VCF ENV, VCF ENV MODE | `filter_env_amount_cents`, `filter_env_source`, `filter_env_*` | one knob step a step at full envelope, added to VCF FREQ before the curve, as PG-8X plays it (#253, measured on PG-8X 3.0: ENV 100 at sustain 65 adds 50.2-50.7 steps at FREQ 19, 30, 40 and 56 alike; 127 at 65 adds 64.3-64.7 at FREQ 0, 10 and 19; 60 and 80 at 100 add 46.8 and 62.2). In linear cents: 115.03 x value (127 is 14609), negative when inverted. The cents it moves the cutoff by depend on where it starts on the curve: from FREQ 56 it is within 3 % of `match.py --param VCF_ENV`'s rise over 8..48 (#253). Before #253 it was 129 cents a step wherever it started. The cutoff follows envelope 2 (`filter_env_source` 1) for ENV-2, with the VCA on GATE too (#63), else the filter envelope, which runs ENV-1's ADSR |
| ENV-2, VCA MODE | `amp_*`, `amp_gate` | ENV-2's ADSR, always. VCA MODE GATE (0-63) sets `amp_gate` (#63): the VCA follows the key, up in about 1.5 ms (PG-8X's fastest attack, #274), held at full, down with a 0.6 ms time constant (PG-8X 2.0.13 falls 20 / 40 dB in 1.4 / 2.6 ms; the engine 1.4 / 2.7), and envelope 2 runs ENV-2's ADSR apart from it, for the cutoff, pitch and mix that name ENV-2 |
| ENV times | ms | attack: the time to the peak of an RC charge toward 1.28 x the peak, as PG-8X 2.0.13's (measured 2026-12-02 in the linear domain: ENV1 to DCO-1 pitch, a fixed note-on, from 0 and from a retake of a releasing voice, which runs the same curve on from its level; its t90 / t50 is 2.448..2.459 from byte 64 up). From 32 up 14.6986 x (2.6985^(value / 16) + 0.2402) ms: PG-8X's t50 and t90 within 1.5 % from 56 up and 5 % at 32..48 (PG-8X from 0, t50 / t90 in s: 48 0.0935 / 0.232, 64 0.254 / 0.624, 80 0.687 / 1.683, 96 1.853 / 4.54, 112 5.003 / 12.25, 124 10.53 / 25.79). To PG-8X's 127 at 38.84 s (124 is 32.26 s): past int16's 32767 ms, so the attack times are carried as unsigned 16-bit ms in the patch table, the device's converter table and the patch store (attack params 0..40000 ms, #437; a record saved before loads as it was). The panel's time table ends at 32 s: a longer attack shows as is, a turn up keeps it and a turn down takes it to 32 s. 12..28 leave that curve (t90 / t50 2.48..2.74) and take PG-8X's own times to the peak, 12.1, 32.3, 53.3, 74.1 and 95.3 ms at 12, 16, 20, 24 and 28, log-interpolated between (29..31 toward 32's). 8..11 are PG-8X's steps measured 2026-11-11 (3, 4, 6, 8 ms) and below 8 it is 1 ms (PG-8X under 2 ms); the engine plays an amp attack under 1.4 ms as 1.4 ms on every key (after ENV-2 KEY, which leaves PG-8X's ATTACK 0 alone), eased in, so it is at full by about 1.5 ms as PG-8X's fastest (#274). Decay and release: pure exponentials on PG-8X, so the engine's decay and release times are the time constant tau: 9.854 x (2.6931^(value / 16) + 0.1883) ms from 17 up, and PG-8X's measured 24 ms at 16, which sits under the curve. Measured 2026-12-02 in the linear domain: ENV1 to DCO-1 pitch (a saw alone, VCF open, DCO1 ENV 64), f0 per 30 ms frame from a fixed note-on, a log-linear fit over 2-95 % of full; ENV2 reads the same, and releases from gate-off too. PG-8X's tau: 16 is 23.7 ms, 24 45.5, 32 73.1, 48 193.5, 64 517.8, 80 1390.5, 96 3755.7, 112 10124.3, 120 16631.6, 127 25663.9 ms; within 1.5 % (or 1 ms) at every measured byte from 17 up. The older fit (2026-11-10, t_20dB / ln 10 on the VCA) read 3-6 % short. Below 16 PG-8X steps in pairs and leaves the curve (sample-accurate probe, 2026-11-11): its decay floors near 4 ms tau, its release goes down to about 1 ms, so `decay_ms` and `release_ms` take its measured steps there (decay 4, 4, 4, 4, 4, 5, 7, 12 ms; release 1, 1, 2, 3, 4, 5, 9, 13 ms for bytes 0-1, 2-3 ... 14-15). Sustain: value x 1000 / 127 |
| ENV-1 KEY, ENV-2 KEY | `filter_env_key_follow_permille`, `amp_key_follow_permille` | as PG-8X 2.0.13 plays them (#60): every stage time x 2^(-follow x octaves above C2), longer below C2; per position 276, 549 and 808 per mille (PG-8X 2.0.13, measured 2026-12-02 through ENV1 and ENV2 to DCO pitch and ENV2 on the VCA, at C2, C4, G4, C6 and C7, decay 48, 80 and 112 and release 80: one constant a position at every note, byte and envelope, within a few per mille; not three times the first). A user patch saved with the earlier 260, 520 or 780 loads as its position's new value (firmware/patch_codec.c), and the panel steps it from that position. The amp settings take ENV-2 KEY (envelope 2's, apart from the gate on GATE, #63); the filter envelope ENV-1 KEY |
| VCA DYNAMICS, MIX DYNAMICS | `amp_dyna`, `osc_mix_env_dyna` | the position, 0 off .. 3: as PG-8X 2.0.13 plays them, the VCA's level, and the MIX ENV depth, times the DYNAMICS share at the note's velocity (`engine/dyna.c`, the curve measured for #8). PG-8X's v40 re v127 is that share within 0.1 dB at every position (VCA -4.1 / -10.2 / -15.5 dB, MIX -2.3 / -5.3 / -6.8). `amp_velocity_pct` is left at 0 |
| CHORUS | `chorus_mode` | off, I slow, II deep (the factory tones use off and I only); I and II play PG-8X 2.0.13's chorus I and II: 0.68 / 1.02 Hz, +-1.38 / +-1.36 ms, dry plus wet (+3 dB) (#104, #312) |
| LFO WAVEFORM | `lfo_wave` | random, square, triangle |
| LFO RATE | `lfo_rate_centihz` | as PG-8X 2.0.13 plays it: 0.537 x 2.664^((value - 64) / 16) Hz, so 0.076 Hz at 32, 0.54 Hz at 64, 3.8 Hz at 96 and 25.4 Hz at 127. The curve holds below 32 too, down to 0: measured flip to flip on a square LFO, PG-8X plays 1.072 centi-Hz at 0 (a 93 s period), 1.730 at 8, 2.847 at 16 and 4.645 at 24. The engine takes whole centi-Hz, so the slow end rounds: 1 at 0 (7 % slow), 2 at 8 (16 % fast) |
| LFO DELAY | `lfo_delay_ms` | linear, 0..1000 ms: PG-8X 2.0.13 holds b/127 s, then fades in over twice that (#384) |
| DCO-1 LFO, DCO-2 LFO | `lfo_pitch_cents`, `lfo_pitch_osc2_cents` | as PG-8X 2.0.13 plays them: linear, 4.72 cents of peak x value (127 = 599 cents), each on its own oscillator (CELLO SECT wobbles DCO-2 only; it's synced, and its depth is a known mismatch, #384). #330: an earlier 4.5 came from a 2..98 % spread, which reads a triangle's peak about 0.95 low |
| DCO-1 ENV, DCO-2 ENV | `pitch_env_osc1_cents`, `pitch_env_osc2_cents` | as PG-8X 2.0.13 plays them (#58): at full envelope 24.8 cents x value less 13 from 2 (3137 at 127), 5 at 1 (#328: PG-8X plays 4.72, the line 11.8), 0 at 0; linear in the envelope's level, the same on every key, each on its own oscillator. Signed by DCO ENV MODE: inverted is the exact mirror. With sync on, DCO-1's moves the heard pitch and DCO-2's only the timbre, as on PG-8X |
| DCO ENV MODE | `pitch_env_source` | ENV-1: the filter envelope; ENV-2: envelope 2, with the VCA on GATE too (#63; as MIX ENV MODE) |
| DCO DYNAMICS | `pitch_env_dyna` | the position, 0 off .. 3: the depth times the DYNAMICS curve's share at the note's velocity (`engine/dyna.c`) |
| (none) | `setting_glide` | 1 for every tone: PG-8X 2.0.13 glides its levels, filter and LFO depths to a new value as a one-pole of about 16 ms (measured mid-note through DawDreamer automation: VCA LEVEL 15.9 ms, MIX DCO-2 16.7 / 15.7, VCF FREQ 16.4 / 15.9; VCF ENV, KEY and RES alike; the LFO depth about 20; DCO tune, DCO ENV, ENV-2 SUS, VCA DYNA and HPF do not glide). The engine glides osc 1 and 2's levels, the cutoff (in cents), resonance, key track, filter envelope depth, both LFO pitch depths and the VCA level (#169), from PG-8X's power-on values (DCO-1 full, the filter open, the VCA level full) when a patch is set before the first render (#146). After a patch load (`fm_engine_patch_loaded`) with no voice sounding they are at the patch's own values at once (#509) |

## What waits for the engine

These fields are in every patch now and do nothing until their feature lands. `patch_param()`
returns `PATCH_NONE` for them; when a feature lands, its field gets the new param in
`PATCH_FIELDS` (`tools/params.py`) and `make generate` writes the tables again. None waits now:
VCF LFO, the last, landed as `LFO_CUTOFF_CENTS` (#172).

| Field | From | Waits for |
| --- | --- | --- |

Aftertouch (#61) and portamento (#62) are not tone data on the JX-8P: they are panel settings
(the AFTER TOUCH buttons and the PORTAMENTO switch and knob), so no factory tone carries them, and
the table has no fields for them.

## Storage

<!-- generated: tools/jx8p.py from tools/params.py (make generate) -->
Each patch is its name (12 characters and the end) and one `uint16_t` per field, 48 fields:
110 bytes, 3520 bytes for the 32.
<!-- end generated -->
A value is stored with a bias of 32768 (`patch_value()` takes
it off; the two attack times are unsigned 16-bit ms, to 65535, stored + bias modulo 2^16 and read back
unsigned, #437, and the generator asserts no stored word is 0xFFCx, which leaves out 32704..32719 ms):
stored as plain `int16_t`, a value of -64..-49 next to another can make a 32-bit word
in 0xFFC00000..0xFFCFFFFF, which fm1-dock rejects as a ROM address (`make check-float-free`
catches it on the desktop).

### Saved patches (`firmware/patch_codec.c` and `patch_store.c`, #3 and #48)

A patch the user saves is a record of at most 248 bytes (`STORE_SLOT_BYTES`), so a flash bank
(fm1-dock's `HB_BANK_MAX`, 8176 bytes) holds 32 of them. The 96 user slots take three of fm1-dock's
banks for this module: 1 and 2 for bank A (A11..A88), 5 for bank B (B11..B48); the patterns have 3 and
4. fm1-dock finds a bank by the module's name and its number, so no other synth takes ours; but its
bank area is 9 banks for every module on the FM-1, so with the area full a save into a bank not yet
in flash fails (`SAVE FAILED`, `IMPORT NOT SAVED`) and leaves the other banks as they were.
Version 1:

| Bytes | What |
| --- | --- |
| 0 | the record's length, header and entries; 0 or 0xFF (erased flash) is an empty slot |
| 1 | version, 1 |
| 2..13 | the name, 12 bytes, `\0`-padded |
| 14 | the entry count |
| 15.. | 3 bytes per param: its tag, then the value as `int16_t` (the two attack times as `uint16_t`, #437: older firmware reads an attack over 32767 ms as negative, clamped to 0, an instant attack), low byte first |

- **Tags** name params for good: the table in `patch_store_tags.h` is append only, and
  `store_tags_keep_their_params` holds every tag to its engine name. Each engine param has exactly
  one tag, so a new param needs one or it is never saved.
- **Older records**, from before a param existed, load that param at its engine default.
- **Newer records** may carry tags this firmware doesn't know: those entries are skipped.
- **A tag there twice:** the last one counts. The firmware never writes one.
- **Out of range:** a value outside the param's range loads clamped into it.
- **Damaged:** a wrong version, a length that disagrees with the count, or a record longer than the
  bytes read is an empty slot.
- **Names** load with the bytes they were saved with, up to the first 0. SAVE writes only A-Z, 0-9, space
  and `-`; an imported patch may have any character the display font has. No name makes a record
  damaged: the screen draws a box for a character it has no glyph for.
- **The codec** (`patch_codec.c`, `patch_codec.h`, `patch_store_tags.h`) needs `engine/` and nothing else
  of `firmware/`, and keeps no state, so another program can take those files (#494,
  `tests/test_patch_codec.sh`). `patch_store.c` has the slots and their flash.
- **As a file**, or as text: [docs/patch-file.md](patch-file.md), with records to test a reader on in
  [tests/vectors](../tests/vectors/README.md).
<!-- generated: tools/jx8p.py from tools/params.py (make generate) -->
- **Room:** 59 params take 192 bytes; a slot has room for 77.
<!-- end generated -->

### Settings (`firmware/settings_store.c`, GLO)

GLO's settings (`firmware/ui_settings.h`) are kept in the FM-1's settings record for this module:
fm1-dock's `load` and `save`, up to 240 bytes. The host keeps the record in RAM and writes it to
flash itself, once 2 s have passed since the last change with no panel key held and no MIDI note
in for 2 s. The module hands it a new record only once nothing sounds (`play_silent`) and 2 s have
passed since the last change (`SET_WAIT_MS`). Version 1:

| Bytes | What |
| --- | --- |
| 0 | the length used, header and entries |
| 1 | version, 1 |
| 2 | the entry count |
| 3.. | 2 bytes per setting: its tag, then the value |
| ..63 | 0 |

- **Always 64 bytes** (`SET_REC_BYTES`): the host loads a record only at the length it was saved,
  so a longer record would load as none. A new setting takes a pair from the room left: 13 settings
  take 29 bytes, and there is room for 30.
- **Tags** name settings for good: the table in `settings_store.c` is append only, and
  `settings_tags_keep_their_fields` holds every tag to its field.
- **No record, or a damaged one** (another version, a length that disagrees with the count): the
  defaults (`UI_SETTINGS_INFO`).
- **Older and newer records:** a setting the record lacks loads at its default; a tag this firmware
  doesn't know is skipped; a value outside its range loads clamped into it.
- **Limits:**
  - The host's flush doesn't see the synth's voices, so a MIDI chord held past 2 s, or a long
    release, can still be sounding when it erases: a short dropout. The host's own settings (OCT and
    the rest) flush the same way.
  - `save` returns nothing: if the host's record table is full, the settings are not kept, and the
    FM-1 can't say so.
  - The record is GLO's alone. The edit buffer (decision Q4) needs a flash bank: 174 bytes for its
    params would leave no room to grow.

### Saved patterns (`firmware/pattern_store.c`, #40)

A sequencer pattern has its own slots, separate from patches (decision Q2): 64 of them, 11..88 on the
screen, in fm1-dock's banks 3 and 4 (the user patches have 1, 2 and 5), a record of at most 248 bytes each
(`STORE_SLOT_BYTES`). Version 1:

| Bytes | What |
| --- | --- |
| 0 | the record's length, header and steps; 0 or 0xFF (erased flash) is an empty slot |
| 1 | version, 1 |
| 2..13 | the name, 12 bytes, `\0`-padded |
| 14 | LENGTH, 1..16 |
| 15..16 | TEMPO, tenths of a BPM, low byte first |
| 17, 18 | SWING and GATE, % |
| 19 | the step count, 16 |
| 20 | bytes per step, 13 (9 in the first records) |
| 21.. | each step: its kind (rest, notes, tie), its note count, its velocity, 6 notes; then its bend (int16, low byte first), its mod wheel and its move, 0 JUMP or 1 GLIDE (#42) |

- **An empty slot**, or a damaged record (another version, a length that disagrees, steps under 9 bytes),
  loads as the empty pattern: 16 rests, LENGTH 16, the default TEMPO, SWING and GATE, and no name.
- **Older and newer steps:** the version changes only when a record can't be read this way. A step may
  grow: the first records' 9-byte steps load at center bend, mod 0 and JUMP, and a newer record's longer
  steps load what this firmware knows of each.
- **Out of range:** values load clamped, as the sequencer's own setters clamp them; an unknown step kind is
  a rest.
- **Room:** 16 steps take 229 bytes; a slot has room for 248.
