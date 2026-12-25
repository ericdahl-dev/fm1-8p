# Fixed-point formats

The engine (`engine/`) uses only integer arithmetic, so it runs on the FM-1's
JieLi AC791N (pi32v2, no FPU usable for this) and renders bit for bit the same
there as on the desktop. `make check-float-free` enforces this (see
[Float-free check](#float-free-check)).

Notation: **Qm.n** is a signed (or, where noted, unsigned) value with `m`
integer bits, including the sign, and `n` fraction bits. Its value is the
integer divided by 2^n.

## Formats

| Quantity | Type | Format | 1.0 is | Range | Why |
| --- | --- | --- | --- | --- | --- |
| Oscillator phase | `uint32_t` | unsigned Q0.32 | one full cycle = 2^32 | 0 to just under 1 cycle | Wraps for free on overflow; 32 bits give a frequency step of rate / 2^32 (about 10 uHz at 44.1 kHz). |
| Phase increment | `uint32_t` | unsigned Q0.32 per sample | | capped at `0x7FFF0000`, just under Nyquist | Same scale as the phase, so one add per sample. |
| Pitch (note plus bend plus tuning) | `int32_t` | Q16.16 semitones | one semitone = 2^16 | any; the table covers notes 0 to 131 | Outside the table the pitch folds back by whole octaves and the increment shifts by the same power of two, so intervals stay exact up to the Nyquist cap. Pitch bend is exact in this format (see [voices.md](voices.md#pitch-bend)). Between semitones the frequency is the note below times 2^(f/12), by the same cubic series as the tuning (under 0.001 cent). |
| Note frequency | `uint32_t` | unsigned Q16.16 Hz | | up to 15.8 kHz (note 131) | A 12-entry table for notes 120 to 131 (`tools/gen_pitch_table.py`); lower octaves are exact right shifts, so no `pow()`. The increment is `(hz_q16 << 16) / rate`, computed once per note on. |
| Audio sample (inside the engine) | `int32_t` | Q8.24 | 2^24 | about -128 to +128 | 24 fraction bits keep far more resolution than the 16-bit output, and 7 bits of headroom above 1.0 leave room to sum voices, filter resonance and chorus in later slices before the final clamp. |
| Envelope level | `int32_t` | Q1.30 | 2^30 (`FM_ENV_FULL`) | 0 to 1.0 | Fine enough for a smooth 10 s segment at 192 kHz (the smallest step is about 560 LSB). |
| Gain | `int32_t` | Q1.30 | 2^30 | 0 to 1.0 | Same as the envelope, so `sample * gain >> 30` keeps Q8.24. |
| polyBLEP correction | `int64_t` | Q16 | 2^16 | -1.0 to +1.0 | Only computed on the two samples around each saw wrap. |
| Pulse width | `uint32_t` | unsigned Q0.32 | one full cycle = 2^32 | 2 increments to 1 cycle minus 2 increments | Same scale as the phase, so the second saw of a pulse is just `phase + width`. Set from `oscN_pulse_width_pct` and limited by the pitch on events (see [Aliasing threshold](#aliasing-threshold)). |
| Tuning | `int32_t` | Q16.16 semitones | one semitone = 2^16 | -25 to +25 semitones (2 octaves and 100 cents) | Set in cents (`octave * 1200 + fine`) and added to the voice's pitch on events, so tuning and bend combine by one add. The fraction of a semitone becomes a ratio 2^(f/12) by a cubic series in Q2.30 (error under 0.001 cent), so no extra table and no `pow()`. |
| Oscillator mix | `int32_t` | Q1.30 | 2^30 (`FM_OSC_MIX_FULL`) | 0 to 1.0 | `a + (b - a) * mix >> 30`: exactly one oscillator at either end. |
| Sync ratio | `uint32_t` | Q16.16 | 2^16 | osc2's increment over osc1's | Worked out on events; at each osc1 wrap osc2 restarts at `t * ratio >> 16`, where `t` is how far osc1 went past the wrap. |
| Cross-mod depth | `int32_t` | Q1.30 | 2^30 | 0 to 1.0 | Times osc2's increment on events (`xmod_inc`), so each sample's bend is one multiply: `xmod_inc * osc1 >> 24`. |
| Noise state | `uint32_t` | xorshift32 | | never 0 | Three shifts and three XORs a sample; the top bits, `>> 7`, are the Q8.24 sample. |
| Filter pitch (cutoff, key tracking, envelope amount) | `int32_t` | cents above MIDI note 0 (8.18 Hz) | | cutoff 0 to 14400 | Cutoff, key tracking and the filter envelope add in this log domain, so one octave is always 1200 whatever the frequency. |
| Filter stage coefficient `g` | `int32_t` | Q1.30 | 2^30 (fully open) | 0 to 1.0 | Same scale as the envelope; a stage is `y += (x - y) * g >> 30`. |
| Resonance feedback `k` | `int32_t` | Q4.28 | 2^28 | 0 to 4.2 | 4.2 at resonance 1000, then scaled by the cutoff (`kcut_tab`): the loop self-oscillates at a feedback of 4.0 at the bottom of the range but 3.44 at Nyquist, so k is scaled by that threshold and every resonance sits as far from self-oscillation at any cutoff as at the bottom. JX-8P RES 127 (935) never oscillates; resonance 1000 always does, except at the lowest cutoffs, where 4.2 is not enough (see Filter). |
| Output | `int16_t` | Q1.15 | 32768 | -32768 to 32767 | What a codec or a WAV file takes. Q8.24 maps to it with `>> 9` and saturation. |

Multiplies of two 32-bit values go through a 64-bit intermediate
(`(int64_t)a * b >> n`). Divisions happen only on events (note on, pitch
bend, a parameter change, an envelope stage change), except the polyBLEP correction, which does
one 64-by-32 division on each of the two samples around every saw wrap. That
is 2 divisions a cycle for a saw and 4 for a pulse or square (two saws, one
per edge), so up to 8 a cycle for a voice with two pulse oscillators. Per
sample that is 2 x increment for a saw and 4 x increment for a pulse, where
the increment is in cycles per sample. High notes add up: the highest pitch
is note 127 (12.5 kHz, an increment of 0.284 at 44.1 kHz), which is above a
quarter of the sample rate, so the pulse is forced to a square and divides on
more than every other sample. The worst case is about 2.28 divisions per
sample per voice (two pulse or square oscillators at note 127). On the JieLi
clang toolchain these compile to the native divide, and the branch links with
no `__*di3` or float helpers (checked by the #12 firmware work). In the
saw's polyBLEP only the divide is 64 bits wide: its result x is under 2^16,
so x^2 and the rest stay in 32 bits, bit for bit the 64-bit sum (#259). The
sync restart's two sums stay in 64: x can be 2^16 there. A
reciprocal of each increment in place of the divide cost more CPU than it
saved in fm1-emu (#263), but fm1-emu has no measured cost for the 64-by-32
divide, so what the divide costs on the FM-1 is still open.

Every divisor is non-zero by construction, because division by zero does not
trap on pi32v2; it returns garbage:

- the sample rate: `fm_engine_init` rejects 0, and the pitch code returns 0
  for a zeroed (uninitialized) engine instead of dividing;
- the oscillator increment: the polyBLEP division runs only when it is
  non-zero;
- envelope times: a 0 ms segment jumps at once instead of dividing by 0
  samples;
- the voice count: `fm_engine_init` rejects 0 before dividing by it for the
  mix gain;
- the remaining divisors are constants (1000).

`extreme_settings_stay_bounded_and_release` and
`uninitialized_engine_is_silent_and_does_not_divide_by_zero` cover these on
the desktop, where a division by zero does trap.

### Gain staging

Each voice is its oscillator mix (every waveform peaks at 1.0 in Q8.24),
through the filter, times its amp envelope (Q1.30). The voices are summed in
Q8.24 and the sum is scaled by `0.72 / voice_count` (Q1.30, with the output's
+6 dB makeup; PG-8X's level, #102), so every voice at full level with
lined-up peaks stays at or below the soft clip's knee (-2.85 dBFS) without
filter resonance. Past the knee the soft clip bends the output short of full
scale. The table and the reasoning are in [voices.md](voices.md#gain-staging).
The chorus (below) adds its wet signal to the dry one, as PG-8X's does (#104),
so it can raise the peak by up to 6 dB; past the knee the soft clip takes it,
and a full chord with the chorus on still never reaches the rails.

The scaled sum then passes the source lowpass (#299 option A, engine/output.h),
before the chorus: PG-8X 2.0.13's fixed top-band roll-off, which every source
carries (saw, square, synced DCO-2, noise) at every pitch. It is the two-tap
lowpass y[n] = a x[n] + (1 - a) x[n-1]. The weight a is fitted at each sample
rate against PG-8X rendered at that rate (PG-8X minus ours, saw and square at
six pitches, harmonics at each render's measured f0, 1 to 20 kHz):

| rate | a | Q15 | rms left | rms with no lowpass |
|---|---|---|---|---|
| 44.1 kHz (the FM-1) | 0.6950 | 22774 | 0.29 dB | 3.67 dB |
| 48 kHz | 0.6525 | 21381 | 0.32 dB | 3.69 dB |

- **One weight does not serve both rates.** A fixed two-tap filter's response
  moves with the rate: 0.66 at both left 0.62 dB rms at 44.1 kHz and read 1.2
  dB dark from 16 to 20 kHz there.
- **Every 1-pole form fits worse**, at 44.1 / 48 kHz: `y += k (x - y)` at 8400
  Hz 0.96 / 0.76 dB, the bilinear 1-pole at 14300 Hz 1.17 / 0.84 dB.
- **Other rates** take a line between fitted points
  (`fm_out_source_lp_weight`, at init, with no divide). At 32 kHz and below
  PG-8X minus ours asks for no lowpass (best a 0.985, 1.09 dB rms against 1.11
  without), so a is 1 there: a wire. At 88.2 kHz and above two taps cannot
  reach the roll-off: a is 0.5, their most, and 3.5 dB rms is still left
  (best 3.49 at 88.2 kHz, 3.68 at 96 kHz). The FM-1 does not run those rates.
- **No peak, no wrap.** Its DC gain is exactly 1, and each output lies between
  the two inputs it weighs, so it adds no peak for the soft clip.
- **Placement.** Everything before it is linear below the filter's hold, but
  not all of it is time-invariant (the amp envelope, a swept VCF). So on the
  sum it plays almost as it would on each voice: on the scorecard MIDI, 28 of
  the 32 factory tones are within 0.13 dB of the per-voice placement in every
  third-octave band, and the other four within 1.4 dB in one band (decays near
  the int16 floor, or a fast attack's first samples, where the amp envelope
  moves within the lowpass's one-sample memory).
- **Cost, per sample:** one 32-bit subtract, one 32 x 32 -> 64 multiply, a
  shift and an add (`fm_out_mix_block`, with the mix gain's multiply). The
  scaled sum is -2^30 or more and under 2^30 for any int32 sum, because the
  mix gain is at most 0.5 (the engine's largest is 0.36; checked at compile
  time), so the difference of two samples fits int32.
- **State:** one int32, cleared at init and on all sound off, and the weight.

The pulse is the difference of two saws, `saw(t) - saw(t + width)`, so it has
no DC (like an AC-coupled analog pulse): it sits at +2(1 - w) for the last
fraction w of the cycle and at -2w for the rest, so a narrow pulse would peak
near +2.0 (a wide one near -2.0), twice the saw. A gain of 1 / (2 max(w,
1 - w)), worked out with the width limit on events, brings every width to a
peak of 1.0, so switching between saw, square and pulse never jumps in level.
At 50 % the gain is 1 (the square is +-1.0). The mix sums the two at their
levels, so both at full peak at 2.0, as on PG-8X's mixer.

The spike (`FM_WAVE_SPIKE`, #150) is PG-8X 2.0.13's PULSE, which is not a
fixed duty. Fitted to #150's measurements (its level against the square at C2
to C6 and its partials at C4, C5 and C6), it is an impulse train of area
2.93e-4 (the square's amplitude times seconds) through two one-pole lowpasses
at 3050 Hz, in its periodic steady state, less its mean. With u the time since
the impulse, tau the lowpasses' time constant, T the period and
q = e^(-T / tau):

    y(u) = (A / tau) e^(-u / tau) (u / tau / (1 - q) + (T / tau) q / (1 - q)^2) - A / T

That's a closed form of the phase, so it has no state: every path that reads
a wave at its phase plays it alike, sync and the ring included. It starts from
0 at each impulse (continuous), so it needs no polyBLEP, and at note 96 its
aliasing is under the limit above.

**The pre-emphasis (#387).** That fit was made on PG-8X's output, which has
PG-8X's top-band roll-off in it, and the source lowpass above now adds that
roll-off to every source. Left alone, the spike would get it twice: 2.47 dB
rms off PG-8X's PULSE at 44.1 kHz and 2.72 at 48 kHz (six pitches, harmonics
from 1 to 20 kHz), where it was 1.80 and 1.41 on main with no lowpass. So the
spike takes part of the lowpass back off itself:

    y'(u) = s ((1 + c) y(u) - c y(u - one sample))
    c = 0.45 (1 - a) / a,  s = 1 - 0.175 c

with a the lowpass's weight at the sample rate: c is 0.197 at 44.1 kHz and
0.240 at 48 kHz, and 0 where the lowpass is a wire, so at 32 kHz and below
the spike, and the whole render, is main's sample for sample. Under the
lowpass the spike is then within 1.07 dB rms of PG-8X's PULSE at both rates,
and from 250 Hz to 8 kHz it reads as it did on main within 0.1 dB a band.

- **Why 0.45 and the trim.** PG-8X's PULSE fits best at 0.62 (0.90 / 0.83 dB
  rms at 44.1 / 48 kHz). But the pre-emphasis sharpens the spike's peak, and
  a ringed pair of spikes then came within 0.05 of the pair's hold (3.950 of
  4.0 at 44.1 kHz, 3.959 at 48 kHz; 3.868 on main). At 0.45, with the level
  trim s (-0.31 dB at 44.1 kHz, -0.37 at 48 kHz), that pair peaks at main's
  3.868 again. The trim leaves the spike 0.14 to 0.25 dB under PG-8X's level
  against the square from C3 to C6 (on main it is within 0.13).
- It is the same closed form: e^(-u / tau) is common to both terms, so only
  the constants change, on events. It is still a function of the phase alone
  (the cross-mod's bent increment included), still continuous, and no less
  band-limited than y, since it is a filter of the samples.
- Only the sample right after the impulse differs: the sample before it came
  before the impulse, so that impulse's own response is taken back off there.
  It is found by the phase (under one sample's decay), not by the increment,
  which the cross-mod bends. One compare a sample, and two more multiplies
  once a cycle.
- Moving the two poles instead (to 1800 and 7453 Hz) fitted the top as well
  (1.12 / 1.18 dB rms) but bent the spike's body: 250 Hz to 8 kHz went from
  1.08 to 1.39 dB rms, and the scorecard's PULSE tones moved away from PG-8X
  (05 ARCOSTRING 1.82 to 2.22, 10 ORGAN 2 1.14 to 1.36).

- **Constants:** from the sample rate, on events (two divides there): the
  decay per sample, the impulse area times the rate, and the pre-emphasis's s,
  s (1 + c - c e^(one sample / tau)) and s c e^(one sample / tau). The rest come from the pitch as played, on
  events and on the pitch modulation's control ticks (only the oscillator
  whose modulation moved), with no division: the decay per 2^32 of phase
  (1 / dt by Newton's reciprocal), 1 / (1 - q) (Newton again), the earlier
  cycles' share, and the mean.
- **Per sample:** three 32 x 32 -> 64 multiplies, one read of a 2^-x table
  (1024 entries, no interpolation) and one compare. Past 30 halvings of the
  decay, only the mean is left.
- **Not band-limited:** a sync restart that lands inside the spike, where the
  wave is far from its start value, steps without a polyBLEP. That's a
  follow-up.
- **Level:** its level rises about 2.8 dB an octave against the square, as
  PG-8X's does, and it peaks at about twice the square's at the same level. One
  voice at full level of it therefore reaches the soft clip.
- **DCO-2:** its spike sits 3.6 dB under DCO-1's.
- **Width:** the pulse width params don't apply to it.

### Filter

`engine/filter.c` is a per-voice filter: a one-pole highpass, then a
resonant 4-pole (24 dB/octave) lowpass.

- **Lowpass.** Four one-pole stages in series with the last stage fed back
  to the input times `-k`. Each stage is `m = x - (x - x1) / 4` (`x1`: its
  input one sample ago), then `y += g * (m - y)`. The `x1` term puts a zero at
  z = -1/3 in each stage. Without it the stages lag too little in phase at
  high cutoffs, so the one-sample delay in the feedback made the loop buzz at
  Nyquist there, and stay below self-oscillation at the bottom. With it,
  resonance 1000 self-oscillates close to the cutoff and never at Nyquist.
  Measured at 44.1 kHz (an impulse, then zero crossings 6 to 8 s later), the
  ringing is within 2 cents of the cutoff from 16 Hz to 440 Hz (+1.7 cents at
  16 Hz, -0.6 at 440 Hz), then increasingly flat: 4 cents at 880 Hz, 12 at
  1.5 kHz, 23 at 2.1 kHz, 63 at 3.5 kHz and 286 at 8.4 kHz (it rings at
  7.1 kHz). The test holds it within a semitone below 4 kHz. Cutoffs
  above Nyquist ring at about fs/4 (11 kHz at 44.1 kHz) until the top-of-range
  fade silences the feedback. At the bottom, the self-oscillation sustains
  from about 15 Hz at 44.1 or 48 kHz and from about 33 Hz at 192 kHz; below
  that, resonance 1000 rings down instead. The resonance's feedback goes
  through a soft clip: a wire up to +-2.0, then a quadratic knee that flattens
  at +-4.0. Only the feedback does: the ladder's input is the signal less the
  clipped feedback, held to +-16.0 (`FM_FILTER_HOLD`). So with no resonance the
  lowpass is linear at any level an oscillator pair reaches. A ring's peaks
  pass +-2.0, and bending them added DC and sub-audio PG-8X doesn't have
  (CHURCHBELL, ORGAN 1). With a quiet input, the loop saturates as it did
  when the clip took the whole sum. `m` is a weighted average of `x` and
  `x1`, and `y` of `m` and the old `y`, so no state can pass the hold. The filter cannot
  overflow or run away at any resonance, for any Q8.24 input (the whole
  +-128.0), and self-oscillation settles at a fixed level (about 0.83 of
  full scale at mid cutoffs).
- **Feedback by cutoff.** The feedback at which the loop oscillates falls
  from 4.0 well below the rate to 3.44 at Nyquist (the stage zeros and the
  one-sample delay add phase up there). A fixed `k` that stays just under it
  at the bottom (JX-8P RES 127, resonance 935, 3.93) self-oscillates from
  about 4.6 kHz up: a steady 12 kHz whistle on BUBBLES at 48 kHz. So
  `apply()` scales `k` by the threshold at the corner over the threshold 6
  octaves under the rate (`kcut_tab`, 21 points a quarter octave apart, from
  `tools/gen_filter_tables.py`, rounded so the interpolated scale never
  exceeds the exact one). Below that the feedback is exactly as before.
  RES 127 rings down at every cutoff (`jx_max_resonance_rings_down_at_every_cutoff`),
  and resonance 1000 still self-oscillates everywhere. The warp table is
  computed with the scaled feedback, so the peak keeps its place.
- **Resonance (#98, #134).** The feedback and three more settings come
  from 9-point tables over the per mille (125 apart, linearly
  interpolated) at control rate, fitted to PG-8X 2.0.13 (`match.py --param
  VCF_RES` and noise sweeps at VCF FREQ 48-112; below 750 refitted in #134
  to PG-8X's response re its open filter, without moving the peak's place
  further from PG-8X's at any resonance):
  - **Feedback.** k is 0.45 at resonance 0 (PG-8X's knee: -8 dB at the
    cutoff, flat to half of it), 2.7 at 625; from 750 up 4.2 x the
    resonance, as before.
  - **Retune.** The coefficient is set for the cutoff plus up to 113 cents
    at low resonance (no peak to place yet: the knee's corner) and less up
    to 190 cents with a peak (-129 at 500, -190 at 1000), so the peak sits under
    the cutoff as on PG-8X (-5 semitones at a peak of +4 dB, -1 to -2 at
    +16 dB and more; the ladder's own peak sits under its corner too).
    Resonance 1000 rings at the cutoff less 190 cents.
  - **Passband level.** The input is scaled by `a` (1.41 at resonance 0,
    up to 1.73 at 500 and 625, down to 0.66 at 1000). The plain ladder's passband is
    `1 / (1 + k)` and its stopband barely moves; PG-8X's passband drops
    less (-3.7 dB at a +4 dB peak, -18 at +31) and its stopband drops
    with it, so the treble does not jump against the bass.
  - **Bass shelf.** The output is `s3 + h * (lp - s3)`, `lp` a one-pole
    lowpass of `s3` at the stage coefficient, `h` up to 0.69. It takes back
    the bass the ladder's own resonance removes, keeping the stopband less
    the passband within about 1.5 dB of PG-8X's (+1 to +7 dB, against
    +8 to +14 for the plain ladder).

  The retune and the level fade with the feedback over the top 600 cents,
  so the open filter is still a wire; the shelf is off there (above
  Nyquist at 44.1 and 48 kHz its weight is under 0.2 dB), which keeps
  step F of the CPU test (it sweeps into the fade) within a point of
  before (fm1-emu strict: 45.0 % on main, 46.0 %). `a * 64.0` plus the feedback stays within the
  32-bit sum (checked at compile time), the shelf is a weighted average of
  two values within the clip's limit, and the output is still bit for bit
  the 64-bit reference's.
- **32-bit sums (#34).** The sums run in 32 bits; only the products need 64
  (one 32x32->64 multiply each). The highpass state stays within the input's
  range, so while the input and that state are within +-32.0 (an oscillator
  stays near +-1.0) the highpass output is within +-64.0 and, times the
  input level (at most 1.7) and less the clipped feedback (within +-4.0), the
  ladder's input still fits 32 bits. Louder, the highpass runs in 64 bits and
  its output is clamped to +-64.0
  (with the highpass off, the input is), which changes nothing: the clamped
  value at the least input level (0.66) less the largest clipped feedback is
  still past the hold (8.0) with the same sign. The output is bit for bit that
  of the same filter in 64 bits over the whole +-128.0
  (`tests/test_filter_oracle.c` holds it to a 64-bit reference).
- **Cutoff.** The voice's cutoff is `C(base + key_track * (note - 60) / 10 +
  mod)`, where `mod` is the voice's cutoff modulation summed in
  `engine/mod.h` (today the filter envelope: `env_amount * env_level`).
  The sources add in *linear cents* and are bent once onto PG-8X's cutoff
  curve (#253): PG-8X 2.0.13 adds VCF ENV and VCF KEY to VCF FREQ in knob
  steps and plays the sum through `cents(K) = 0.0988 K^2 + 115.03 K -
  1474`. A linear cent is 1/115.03 of a knob step, from -1474 at step 0, so
  `C(u) = u + A (u + 1474)^2` with `A = 0.0988 / 115.03^2` (Q32 32070, one
  64-bit multiply), and `C(u) = u` below step 0. The curve is written once,
  in `tools/cutoff_curve.py`; `make generate` writes its constants into
  `engine/cutoff_curve.h` (#344). At or above the open
  cutoff the sum is open either way, and passes without the multiply.
  `base` is the cutoff setting's linear cents (`fm_filter_linear_cents`: an
  integer square root and a divide, once a setting change, then the
  nearest `u`), so a note 60 with no modulation plays the setting within a
  cent. The sum is
  computed every 16 samples (a
  2.8 kHz control rate at 44.1 kHz), not per sample. Key tracking follows the
  MIDI note number only: pitch bend, each oscillator's octave and fine
  tune, and osc2's coarse tune move the oscillators but not the cutoff. The coefficient is the
  matched-pole `g = 1 - e^(-2 pi fc / fs)`, worked out from two small
  tables (`tools/gen_filter_tables.py`): `2^(cents / 1200)` in 16-cent steps,
  and `(1 - e^-x) / x`, both linearly interpolated. The sample rate's own
  pitch in cents is found once at init (`fm_filter_rate_cents`, a binary
  search with no division), so the update needs only multiplies, shifts and
  divisions by the constant 1200. Corners at or above Nyquist use the Nyquist
  coefficient (about 0.957). Across the top 600 cents of the range (13800 to
  14400) the stage zero, the feedback and `1 - g` fade linearly to zero, so
  the maximum cutoff (14400, the default) is an exact wire and the default
  patch sounds exactly as it did before the filter. At resonance 0 the top
  is fitted to PG-8X 2.0.13's (#151, `engine/filter.c`): the sections' f0
  stops at 0.306 of the sample rate, they take 0.5 more damping, and the
  output fades to the input over the top 2210 cents (from 12190). Resonances
  1 to 388 per mille are blended: the f0 stop and the damping fall off as
  `1 - 1.25 w` (w: how much peak), the long fade as `1 - 5 w` (gone by about
  resonance 100), and the stop gives way over the top 600 cents where the
  long fade is not all there. It is all
  control-rate math. **Rates:** this top is fitted at 44.1 and 48 kHz and is
  used only from 44.1 to 48 kHz; every other rate (8 to 192 kHz) keeps the
  top it had, coefficient for coefficient. Per sample, at resonances 0 to
  about 100 the fade's multiply now runs from cutoff 12191 instead of
  13801.
- **The top with resonance (#168).** That top, and its wire at the open
  cutoff, is the filter's up to resonance 90. PG-8X 2.0.13 never becomes a
  wire with resonance: its passband is the resonance's alone at every
  cutoff (VCF RES 64: -4.6 dB, RES 127: -20.0, at VCF FREQ 127 too), its
  peak grows 5 dB from VCF FREQ 100 to 122 and then leaves the band upward,
  and it reads the same in Hz at 44.1 and 48 kHz. The sections as they are
  lower down cannot follow it: section 2's zeros at the origin lift the peak
  by `1 + t^2` (18.7 dB at FREQ 120), section 1's complex zeros cross the
  top band as a notch on their way to Nyquist, f0 stops at 0.425 of the
  rate, and the fade lets the level cut go. So from resonance 112, from
  11500 cents of cutoff up (all of it from 12100), at 44.1 to 48 kHz:
  - the sections' `t`, their damping `k` and section 1's zeros come from
    tables, `engine/res_top_tables.h`: 10 cutoff knots by 9 resonance
    knots, a set for 44.1 kHz and one for 48 kHz, int16, 1080 bytes of
    flash, read bilinearly (and linearly between the two sets for a rate
    between). They are a fit to PG-8X made outside the repository
    (`tools/res_top.py` says how); `make generate` writes the header and
    `tests/test_res_top.py` checks it;
  - section 1's zeros are a real double zero, `(1 + c s)^2`
    (`z3 = 2 c + c^2`, `zt = t c^2`): no notch wherever it sits;
  - the level is PG-8X's passband, `k(resonance) Q0`, and there is no fade:
    the open cutoff (and VCF FREQ 125 and 126, which clamp to it) plays
    PG-8X's VCF FREQ 127, where PG-8X's own sum of cutoff sources stops;
  - past resonance 935 (VCF RES 127; the RES knob and a CC reach 1000)
    `k` falls on as the engine's own does.
  Between resonance 90 and 112 the two tops hand over, every coefficient
  linear in a weight, so none steps. The fade takes the weight `u`; the
  sections take `u / (u + (1 - u) fade)`, which is all of the new top's
  where the old one is faded out and not heard, so that at an open cutoff
  only the fade's share moves. That handover takes the output from a wire
  to a filter in 22 per mille, and a RES knob step is 10, so on a sounding
  voice it does not move at once: `fm_filter_turn_resonance` leaves it
  where it plays (`f->ur`, an int16 in the struct's padding: `fm_filter`
  and `fm_engine` are no larger) and `fm_filter_handover_step` moves it
  1/32 a control point, all of it in 512 samples (11.6 ms at 44.1 kHz).
  The voice keeps its control points coming until it is there
  (`FM_BUSY_CUTOFF`), and a voice that is not sounding takes it at once. A
  knob step through the handover then moves the output's next sample by at
  most 1.2 % of its peak (`res_top_knob_step_makes_no_click`). Everything
  here is control-rate flash code and flash data: nothing is read per
  sample, and the render loop is unchanged.
- **Highpass.** `x - lowpass(x)` with a one-pole lowpass, so it cannot
  resonate. Turning it on clears that lowpass, so the output starts equal to
  the input instead of jumping by whatever it held the last time it was on. Position 0 is off (a wire), 1 to 3 have corners at about 100, 240
  and 560 Hz (6 dB/octave).
- **Bass boost.** Highpass position 4 is not a highpass: it is the JX-8P's
  HPF position 0, a low shelf on 2 dB of gain (#93),
  `1.26 * x + 1.02 * lowpass(x)` with the same one-pole lowpass at 62 Hz.
  Against the flat position it is +6.55 / +5.39 / +3.72 / +2.57 / +2.18 /
  +2.08 dB at 30 / 60 / 120 / 250 / 500 / 1000 Hz (PG-8X 2.0.13: +6.5 /
  +5.4 / +3.7 / +2.6 / +2.1 / +2.0), and 2.28 (+7.2 dB) at DC, so a low
  note can reach the soft clip's knee at +-2.0. Turning it on from off
  starts its lowpass from zero: the output steps by the 2 dB and the bass
  comes in over a few milliseconds.
- **Envelope curves.** Attack charges like an RC toward 1.28 x the peak (as
  PG-8X 2.0.13's, measured from 0 and from a retake of a releasing voice) and
  stops on the peak at the attack time, 1.52 of its tau. It eases in first, as PG-8X's onset does (#274):
  four 2-sample segments at 1/16, 1/8, 1/4 and 1/2 of the curve's slope, which
  add about 6 samples to the time to the peak. The amp attack is at least
  1.4 ms on every key, after key follow (at full by about 1.5 ms with the
  ease-in). Decay (toward sustain) and
  release (toward 0) are exponential, the time setting being the time
  constant tau, drawn as straight segments of at most 64 samples (tau / 8 when
  shorter), each ending on the curve: within 0.02 dB of e^(-t / tau) down to
  -60 dB for tau from 40 samples to 1 s at 48 kHz (`tests/test_filter.c`
  `exponential_release_stays_on_its_curve`). A decay lands on sustain within -80 dB
  (`FM_ENV_FLOOR`). A release goes idle below its floor: -80 dB, and for the
  amp envelope 80 dB under the output, since the VCA LEVEL is a gain after it
  (`fm_env_set_floor`, #169), so a quiet tone frees its voice as soon as a loud
  one would. At a level of 0 the floor is full: a release frees the voice at
  once and does not come back if the level returns.
- **Filter envelope.** A second `fm_env` ADSR, advanced every sample like the
  amp envelope; its amount is -16400 to +16400 linear cents (a JX-8P VCF ENV of 127 is 127 knob steps, 14609 linear cents; #253).
  A note-on never starts it again from 0: it attacks from the level it is
  at, on a retrigger, a steal and an idle voice alike, and on an idle voice
  its release runs on (a count added a chunk, `fm_voice_idle_pass`, nothing
  once it has ended), as PG-8X 2.0.13's does (#396). Envelope 2 under the
  gate does the same. All sound off silences both, and a patch load
  (`fm_engine_patch_loaded`, after the load's all notes off) puts them back
  at 0 on every voice not sounding and marks the sounding ones, whose next
  note starts them from 0 if the voice is idle by then: a new patch's notes
  never start from the last patch's envelopes. The load clears the filter's
  state on the same voices at the same moments (#504): an idle voice's filter
  does not run, so what it held would drain into the next note as a thump. A
  param set alone leaves both as they are. A level carried on is on the
  pitch from the note's first sample (the pitch envelope's source is set at
  the note's start, not at its first control tick).
  On a steal the new note's key-tracked cutoff applies at once, as its pitch
  does.

Measured response (`tests/test_filter.c`, sines at 44.1 kHz, cutoff 440 Hz).
The acceptance tolerance for the 24 dB/octave slope is: at resonance 0, each
octave's drop within +-2 dB of the ideal 4-pole; at resonance 600, the octave
above the cutoff 24 +-3 dB below the cutoff point.

| Measurement | Measured | Ideal 4-pole | Test tolerance |
| --- | --- | --- | --- |
| 3 octaves below cutoff | -0.27 dB | -0.27 dB | above -0.5 dB |
| At cutoff, no resonance, re 55 Hz | -8.34 dB | -8.0 dB (PG-8X) | +-0.7 dB |
| Half the cutoff, no resonance, re 55 Hz | -0.71 dB | -1.0 dB (PG-8X) | +-0.7 dB |
| Drop over the 1st octave above cutoff (880 Hz: -26.7 dB) | 18.1 dB | 19.2 dB (PG-8X) | +-2 dB |
| Drop over the 2nd octave (1760 Hz: -48.9 dB) | 22.3 dB | 20.9 dB (PG-8X) | +-2 dB |
| Drop over the 3rd octave (3520 Hz: -72.9 dB) | 24.0 dB | 24 dB | +-2 dB |
| Peak to the octave above it, resonance 600 | 26.6 dB | | 24 +-3 dB |
| Peak over the passband, resonance 500 / 900 | +6.9 / +23.8 dB | | above 5, and 900 at least 12 dB above 500 |
| Peak under the cutoff, resonance 875 | -2.25 semitones | (PG-8X) | -2.25 +-0.5 |
| Passband (55 Hz) against resonance 0, resonance 375 / 875 | -3.37 / -14.8 dB | -3.7 / -15.1 (PG-8X) | +-1 dB |
| 3 octaves above less 3 below, resonance 375 against 0 | -0.27 dB | (PG-8X: about 0) | 0.3 +-1 dB |

With no resonance the knee is PG-8X 2.0.13's, not four plain poles' (-12 dB
at the cutoff): PG-8X's stays flat to half the cutoff and is -8 dB at it, as
if a little feedback stays on, so the filter keeps some (k 0.45) at
resonance 0 (#134). The slope still approaches 24 dB/octave further up
(24.0 dB over the third octave).
Resonance follows PG-8X 2.0.13 rather than the ideal ladder: its peak sits
under the cutoff, and it lowers the passband and the stopband together
(Resonance, above), so the peak over the passband is the figure to compare
(PG-8X at VCF FREQ 64: +4.2 dB at RES 64, +15.8 at 96, +30.6 at 127; the
converter maps RES onto these, docs/patches.md).

Highpass gains: at 55 Hz, 0 / -6.4 / -13.2 / -20.6 dB for positions 0 to 3;
at 110 Hz, 0 / -2.7 / -7.8 / -14.7 dB.

Cost per sample, per voice: five 32x32->64 multiplies (four stages and the
feedback), three more with resonance on (the input level and the shelf's
lowpass and mix), and about 40 adds, shifts and compares, plus one multiply for the
highpass when it is on (three for the bass boost), one in the clip only above +-2.0, and the filter
envelope step. Inside the top 600 cents of cutoff the stage zero takes a
multiply instead of a shift (four more). Since #151, at 44.1 to 48 kHz and
resonances 0 to about 100 per mille, the fade's one multiply per sample runs
from cutoff 12191 up, where it ran from 13801 (the top 2210 cents instead
of the top 600). With resonance from 112 up the top has no fade (#168), so
from cutoff 12100 that multiply is not run at all. The cutoff update every 16 samples
adds about ten multiplies and three divisions by constants (1200 and 10,
which compile to multiplies), under one multiply per sample on average; it
is skipped when nothing feeding it changed, and the coefficients are not
recomputed when the cutoff comes out the same. There are no per-sample
divisions and no 64-bit divisions in the render path. The four stages form a
serial chain of dependent multiplies, so on the device this is latency more
than throughput. The device numbers come with the CPU spike.

Every voice runs the filter from one control point to the next at once (`fm_filter_block`, up to 16
samples): nothing sets the filter in between, so each stage keeps its states in registers instead of
loading and storing them every sample. That holds with the mix moving (the oscillators render the same
run first) and in the chunk a release ends in: the voice plays up to the sample its amp envelope lands
on (`fm_env_release_plays`) and nothing after it. The output and the state are exactly those of the
filter a sample at a time, which the engine no longer carries: that form is test-only now
(`tests/filter_sample.c`), and the tests hold the two together.

Two cases cost almost nothing, so the default patch costs what it did
before the filter:

- **Wide open** (cutoff at the top, highpass off, resonance up to 90: the
  default). With more resonance the open cutoff is not a wire (#168, at
  44.1 to 48 kHz): PG-8X keeps the resonance's level cut there, and the
  filter runs, at the cost it has one cent lower. Every stage
  passes its input through exactly, so the render skips the filter
  (`render_plain` in `engine/voice.c`: the oscillators straight to the mix,
  `fm_vfilter_pass` for the cadence) and keeps only the last sample.
  When a setting ends that, the stages are filled from it, exactly the state
  running the filter would have left, so the change is bit for bit the same
  as if the filter had run all along.
- **No envelope amount** (the default). The filter envelope cannot change
  the sound, so it is not stepped every sample: it counts the samples it is
  behind and is caught up by `fm_env_advance` (exactly that many steps, with
  one 32-bit division per stage it crosses) before every gate and every
  change to its settings or the amount, and at least every 2^24 samples. So
  turning the amount up mid-note finds it exactly where it would have been.

When both hold for a whole block, nothing about the filter can change in the block, so the
voice renders it with a loop of just the amp envelope and the oscillators
and does the filter's bookkeeping (its last sample, the envelope's lag, the
control phase) once at the end. That loop calls nothing but those two: any
other call in it costs a voice about 15 %, because the compiler must then
reload the voice's fields every sample. It relies on the oscillator pair
peaking within the soft clip's untouched +-2.0 (it peaks at 1.0, with sync
and cross-mod too; `extreme_osc_settings_stay_bounded_and_release` and
`max_xmod_and_sync_stay_in_range` hold it there).
`open_filter_without_envelope_matches_the_full_render` (and
`open_filter_with_sync_and_xmod_matches_the_full_render`, with osc2 synced
and fully cross-modulated) checks it against the full loop bit for bit,
through setting changes on a control tick.

`make bench` on a desktop i5-8350U (default patch, ns per voice and sample,
pinned to one core, the best of seven interleaved runs): before the filter
6.8 at 8 voices, 6.9 at 6 and 8.6 at 1; with the filter 6.7, 6.7 and 8.3.
Without the block loop it was 9.6, 9.8 and 11.3.

### Parameter values

Parameters are plain integers in the unit their name gives, for example
`amp_attack_ms` 0 to 30000 and `amp_sustain_permille` 0 to 1000. The engine
converts them to samples or Q1.30 when they are set, not per sample. The table
is in `engine/params.c`.

Each voice has two oscillators. `osc1_wave` and `osc2_wave` pick 0 saw
(falling from +1 to -1 over its cycle, as PG-8X's: #260), 1 pulse, 2 square,
3 noise or 4 spike; `oscN_octave` (-2 to +2) and `oscN_fine_cents`
(-100 to +100) tune each from the played note; `oscN_pulse_width_pct` (1 to
99) sets the pulse duty; and `osc1_level_permille` (default 1000) and
`osc2_level_permille` (default 0) set each one's level into their sum, 0 off. osc2 also has `osc2_coarse_semis` (-12 to
+12 semitones, on top of its octave and fine tune) for intervals such as a
fifth (+7) or a fourth (+5). For example:

```sh
./build/fm1-8p-render -s osc1_wave=1 -s osc1_pulse_width_pct=25 \
    -s osc2_octave=1 -s osc2_fine_cents=7 -s osc2_level_permille=500 song.mid song.wav
```

### Mix envelope

`osc_mix_env_permille` (-1000 to +1000, default 0) lets an envelope move
osc2's level: each voice's is `osc2_level_permille` plus that share of the
envelope's level, clamped to 0..1000, as PG-8X's MIX ENV adds to DCO-2's
level. Positive depth brings osc2 up as the envelope rises (a swell where the
tone thickens), negative takes it down; osc1 stays at its own level.
`osc_mix_env_source` picks the envelope: 0 the filter envelope (the default),
1 the amp envelope. The amp envelope is read against the note's own peak, so
a soft note gets the same depth as a hard one (velocity changes the
loudness, not the mix). The two parameters set one route in the voices'
summing point (`engine/mod.h`, docs/modulation.md): envelope 1 or 2 to the
mix. For example, a pad whose second oscillator blooms over
two seconds:

```sh
./build/fm1-8p-render -s osc2_fine_cents=-12 -s osc_mix_env_permille=800 \
    -s filter_env_attack_ms=2000 -s filter_env_sustain_permille=1000 song.mid song.wav
```

The mix is worked out at the filter's control rate (every 16 samples) and
glides there a sample at a time, so a change of depth or of `osc2_level_permille`
doesn't click and the envelope doesn't step. No divide runs per sample: the
glide's step is a division by the constant 16, once a tick, and the amp
source's reading against the peak is one divide a tick (`fm_share_q30`: the
FM-1's native 64-by-32 one, and on every other host two 32-bit ones with the
same result, #515). At depth 0 a voice
renders exactly as with the fixed mix, on the same path; after depth goes
back to 0 it glides to `osc2_level_permille` and returns to that path.

Above 0 the voice leaves the plain path for the full one, even in a flat
sustain (left to the speed pass, #34). With the amp source and no filter
envelope amount the filter envelope stays unstepped. In fm1-emu's strict mode
the CPU test's step F (full patch with the filter, 6 voices) measures 77.2 %
on main before this, 79.0 % at depth 0 and 82.5 % with
`osc_mix_env_permille=500`, the same on two code layouts. Of the 1.8 points
at depth 0, about 1.2 is the per-sample glide check and 0.8 the control
tick's (#34).

### Sync and cross-mod

`osc_sync` (0 or 1) restarts osc2 every time osc1 starts a cycle, so the pair
sounds at osc1's pitch and osc2's tuning shapes the tone: sweep `osc2_octave`
and `osc2_fine_cents` for the classic sync sound. The restart falls between
samples, at the point where osc1 wrapped, and osc2's jump there gets a
polyBLEP on the samples either side of it, like a saw's wrap (see
[Aliasing threshold](#aliasing-threshold)).

`osc_xmod_permille` (0 to 1000) is cross-modulation: osc1's output moves
osc2's frequency every sample, by up to +-100 % of it at 1000. That is
frequency modulation, so it adds sidebands at osc2's frequency plus and minus
multiples of osc1's, from a little grit to a clangorous, bell-like tone.
osc2's polyBLEPs follow the bent pitch. Both act on osc2, so they are heard
only when `osc2_level_permille` is above 0, and they can be used together:

```sh
./build/fm1-8p-render -s osc_sync=1 -s osc2_octave=1 -s osc2_fine_cents=-30 \
    -s osc_xmod_permille=200 -s osc1_level_permille=0 -s osc2_level_permille=1000 song.mid song.wav
```

Cost, in fm1-emu's strict mode (the FM-1 CPU test's chord at 8 voices, worst
block of 256 frames; the device reads about 10-15 % higher):

| Setting | before sync and cross-mod | with them |
| --- | --- | --- |
| Default patch (osc1 alone), step 8 | 28.5 % | 27.7 % |
| Full patch (both oscillators, LFO, chorus), step F | 60.5 % | 62.9 % |
| Full patch with sync on and cross-mod 500 | | 77.0 % |

With both off the oscillators take their old path, behind one byte test;
the full patch's difference moves by a point or so with code placement (the
FM-1 runs from a 32 KB flash cache). Sync and cross-mod cost on top of
playing both oscillators, which most patches that use them do anyway.

A restart's position inside the sample (osc1's phase over its increment)
comes from a reciprocal of the increment, kept by Newton steps when the
increments change: no divide on events or at the LFO's control rate, and at
most 1/65536 of a sample from the exact quotient (checked over 10 million
random increments and phases).

## Chorus

`engine/chorus.c` is the last stage of `fm_engine_render`: the mixed voices
(mono Q8.24, after the mix gain) go in a block at a time, left and right
Q8.24 come out, and each is saturated to int16 as before. The `chorus_mode` parameter selects:

| Mode | LFO rate | Center delay | Sweep | Character |
| --- | --- | --- | --- | --- |
| 0 off | | | | input passed to both sides unchanged (bit-exact with the engine before the chorus) |
| 1 slow (I) | 0.68 Hz | 2.15 ms | +-1.38 ms | PG-8X 2.0.13's chorus I (#104, #312) |
| 2 deep (II) | 1.02 Hz | 2.14 ms | +-1.36 ms | PG-8X 2.0.13's chorus II (#312) |
| 3 fast | 6.0 Hz | 3.0 ms | +-0.3 ms | quick, shallow shimmer |

How it works, per sample:

- The input is written to one delay line of 1024 `int32_t` samples, in units
  of Q8.24 >> 6 (1.0 = 2^18), rounded, saturating at +-2.0. That keeps 18
  fraction bits on the wet signal. As `int16_t` with 14 (Q8.24 >> 10, before
  #433) the line's rounding left a floor near -95 dBFS at the output that
  did not fall with the signal: 30 to 40 dB under a patch that sends the
  chorus a low level, and difference tones under its chords.
  `chorus_keeps_a_quiet_chords_wet_clean` holds the floor under a quiet
  chord's wet below -115 dB re 1.0 (now -125.5; -101.8 with the int16 line).
  The chorus takes the mix after the mix gain, which peaks at 0.72 (every
  voice's two oscillators at full with lined-up peaks, 2.0 each, times
  `0.36 / voice_count`; see
  [voices.md](voices.md#gain-staging)), so the line has 9 dB of headroom
  over the loudest mix for the filter's resonance and never clamps today.
- A triangle LFO (Q0.32 phase, one add per sample) sweeps two taps in opposite
  directions: left at center + sweep, right at center - sweep.
  `fm_chorus_init` starts it at the center, rising, and it advances only
  while the chorus is on. So with the chorus on from the start, the left
  delay peaks a quarter cycle in, as PG-8X 2.0.13's does from the start of a
  render, in both modes (#312). With the chorus off and then on again, that
  quarter cycle counts from the turn-on. The phase carries over a switch
  between modes and an all sound off (CC 120). On the device the phase at a note is
  arbitrary anyway; starting where PG-8X does lines our renders up with
  its, so the scorecard's short sections compare like with like. Delays are
  Q16.16 samples; each tap reads two neighbors and interpolates linearly
  (Q0.15 fraction, as before #433; the products are 64-bit, because two
  samples can differ by 2^20 line units and that times the fraction reaches
  2^35. The two weights sum to exactly 1.0. A 32-bit product would leave
  the fraction 11 bits, and a tap error that grows with the level:
  `chorus_taps_follow_the_swept_delay_on_a_loud_bright_input` holds a loud
  5 kHz sine's taps more than 90 dB under the wet against a double-precision
  model; they read 96.1 to 96.7 dB, and 74.4 to 74.5 with 11 bits).
- Each output is the dry input plus its tap's wet path: the tap times 1.21,
  through two 1-poles at 4075 Hz (`y += k (x - y)`, k = 1 - e^-w worked out
  from its series in `fm_chorus_set_mode`, rounded steps). That is PG-8X
  2.0.13's (#104, #312, #299): measured by a least-squares fit of its output
  to the dry and the two taps, the dry is 1.00, there is no cross-feed, and
  the wet is 1.21 times as loud at low notes, falling to -10.2 dB at 7 kHz
  (the two poles fit within 0.13 dB rms). An output never exceeds the input
  peak plus 2.42 (the line's clamp times 1.21; the 1-poles never overshoot).
  The dry part is limited to about +-124.0, so the sum fits in int32 for any
  input (one clamp). On a held C3 saw the chorus raises the RMS level by about 3 dB
  over chorus off (I +2.9, II +3.1; PG-8X +3.0), and the left and right
  correlate at 0.45 (I) and 0.43 (II), against PG-8X's 0.46. The mix gain
  keeps the chorus's input within +-0.72 (-2.85 dBFS), and the soft clip
  takes dry plus wet past the knee: an eight-note chord at full level peaks
  at most 28684 of 32767 with the chorus on (22905 off) and never reaches
  the rails. Before
  #104 each output was half dry plus half wet, which lowered the level by
  3.6 to 4.3 dB.
- The rates, sweeps, centers and start phase were measured on PG-8X 2.0.13
  on 2026-11-20 (#312): the wet tap (chorus on minus chorus off) tracked
  sample by sample against the dry over 20 s. Chorus I: 0.680 Hz, +-1.38 ms
  around 2.17 ms. Chorus II: 1.020 Hz, +-1.36 ms around 2.16 ms. The table
  sets the centers to 2.15 and 2.14 ms, because the same tracking reads ours
  0.02 ms long. Before, I
  swept +-1.6 ms and II ran at I's rate with +-2.0 ms. Lining up the phase
  took the factory scorecard mean from 3.15 to about 2.58 (v5/s10), and the
  sweeps and centers took it to 2.38.
- **The bass stays in phase (2026-11-12).** The delays are short, as on
  PG-8X: its wet is in phase with the dry at a low note's bass (+6.7 dB at
  16-50 Hz, +5.9 at 65, +4.8 at 98, falling to 0 near 200 Hz, measured on
  a held saw against chorus off). Until then the center was 5.5 ms, which
  put a comb notch at 65-100 Hz (one side −3.8 dB at 65 Hz): low notes
  lost their weight, and on PIANO 1's C2 DCO-2's A4 square stuck out. The
  centers and depths are a fit of a model of this chorus to PG-8X's
  per-harmonic gain from 16 Hz to 1 kHz (1.5 and 1.4 dB rms, from 2.8 and
  2.2), held to its L/R correlation and to the depth that the Doppler spread
  of its high harmonics shows. `chorus_keeps_a_low_notes_bass_in_phase`
  holds a 65 Hz sine at +4.5 dB or more through I and II (now +5.9 in
  both, with the wet path's 1.21; PG-8X +5.9).
- Cost, per sample with the chorus on: one 64-bit multiply (the sweep), two
  32x32->64 multiplies (the interpolations; 32-bit before #433, when the
  line was int16), six 32x32->64 multiplies for the
  wet path (two gains, four 1-pole steps: about 2 points of a block on the
  FM-1, measured on fm1-emu's padded rows, #312), a few shifts, adds and
  masks, and four reads and one write of the delay line. The engine runs it over each
  64-frame mix block (`fm_chorus_process_block`, writing the right side to
  `fm_engine.mix_right`); with the chorus off it skips the call entirely and
  the block costs one check. Divisions run only when the mode is set.

Memory: the delay line is 4096 bytes (1024 `int32_t` samples, #433) and the whole
`fm_chorus` struct about 4.1 KiB (4140 bytes), inside `fm_engine`, plus the 256-byte
`mix_right` buffer. `mix_right` doubles as the voices' scratch: before the
chorus writes it, each voice renders its oscillators' chunk there
(`fm_voice_render_add` takes it as `osc`, `fm_osc_pair_render` fills it),
which is safe because the chorus only writes it
(`chorus_block_writes_right_without_reading_it`). With the voices' modulation sources and sums (the pitch envelope among them), their note velocities, their sync and
cross-mod state, their filters (124 bytes each) and their mix envelope
settings, that makes `fm_engine` about 8.8 KiB (9040 bytes on a 32-bit build; at most
`FM_ENGINE_BUDGET_32` bytes on the FM-1 and `FM_ENGINE_BUDGET_64` on x86-64:
a base plus 4 bytes a param, in `engine/fm1_8p.h`), so
static storage is recommended over a task stack. Nothing is allocated and
the render path adds no stack arrays. The line holds 23 ms at 44.1 kHz; the
deepest mode (slow) needs 3.53 ms, so a mode's center and sweep would be
scaled down together to fit (rate and shape kept) only above about 289 kHz,
past the engine's 192 kHz maximum. At very low rates
the center is raised so the nearest tap stays at least one sample back.
Turning the chorus on from off starts from a silent line, so no stale audio
plays. Switching between two "on" modes while sound is playing jumps the tap
delays at once (there is no crossfade), so it can click.

`tests/test_chorus.c` measures each mode's rate, center and sweep by passing a
slow ramp through the module. Linear interpolation of a ramp is exact, so each
tap reads back its own delay up to rounding (under 0.01 sample), and every
sample's delay must stay within 0.05 sample of the ideal triangle (the LFO
increment, rounded down, drifts by about 0.02 sample over the 8 s test).
Without interpolation it would be off by up to half a sample. The tests also
check boundedness with eight summed full-scale voices, and the PG-8X match
on a held C3 saw (level, L/R correlation and sweep rate).

## Assumptions about the C implementation

- `>>` on a negative `int32_t` or `int64_t` is an arithmetic shift. C99 leaves
  this to the implementation; GCC, Clang and the JieLi toolchain all do it.
  `engine/engine.c` fails to compile if it is not true.
- Left shifts of negative values are undefined, so the engine multiplies
  instead (UBSan checks this in the tests).
- `int64_t` exists. On a 32-bit CPU, 64-bit multiplies and divides may become
  library calls such as `__divdi3`; the float-free check allows those.

## Sample rate and block size

- The FM-1 runs at 44.1 kHz with 256-frame blocks, so the host and the tests
  default to 44100 Hz. One block is 5.8 ms of audio, and all the voices plus
  the chorus have to render within that.
- **Confirmed on the device (#13):** 44.1 kHz, measured on the device at
  44117.6 Hz against the 24 MHz tick, ±0.06 % (one block). An FM1_DEBUG build
  counts the frames it renders over about 10 s against `H->ticks()` and logs
  them once (`fm1-8p RATE`): 441088 frames (1723 blocks) in 239951881 ticks
  after a clean start. fm1-dock sets the rate in its source (`FS 44100u`,
  platform.c), and the codec's clock comes from register settings, so the
  measurement is what confirms it. fm1-emu gives the same count within 100
  ticks.
- The sample rate is an argument to `fm_engine_init` (8 kHz to 192 kHz; it
  returns `FM_ERR_ARG` outside that) and is never hardcoded. Below 8 kHz the chorus LFO
  increment and the millisecond conversions lose too much precision to be
  worth supporting. Most tests run at 44.1 kHz; the edge-case tests also use
  8 kHz, 11.025 kHz and 192 kHz.
- `fm_engine_render` takes any number of frames, so the caller (the desktop
  host or the device's audio callback) picks the block size. The engine works
  sample by sample and keeps no block buffers. The host renders between MIDI
  events, so its blocks vary in size. `block_size_does_not_change_output`
  checks that blocks of 1, 255, 256 and 4096 frames give byte-identical
  output.
- Output is interleaved stereo `int16_t` (L, R, L, R ...).
- `fm_engine_render_add` (#500) adds the same mix to the caller's `int32_t`
  buffer (Q8.24, L, R, L, R ...) before the makeup and the soft clip, for a
  program with an output stage of its own. int16 full scale is 2^23 there
  (`FM_RENDER_ADD_FULL_SCALE`). One loop, `mix_chunk`, makes the mix for both.
  The most one call adds to a sample is 8.2 (16.4 times full scale; the
  header says 17): each voice is at most the filter's hold, 16.0, the voices'
  sum times the mix gain at most 5.77, and the chorus adds at most 2.42.
  That is with the spare voice off; on, it is `(voice_count + 1) / voice_count`
  times as much.
  With no voice sounding the mix ends at exactly 0, within
  `FM_RENDER_ADD_TAIL` frames: the source lowpass holds one sample, the
  chorus's taps reach back less than its 1024-frame line, and its 1-poles
  step at least one unit toward 0. At
  worst that is about 210 frames at 48 kHz and 820 at 192 kHz. A tail cut in
  the spare voice ramps down for up to 535 frames after its voice stops: 1355 in
  all, still inside.
- All state lives in the caller-owned `fm_engine` struct; the engine has no
  globals other than `const` tables, and allocates nothing.
- On the device, `fm_engine_render` runs in the audio interrupt, which has
  about 7.75 KiB of stack. Render paths must keep no large locals (no
  per-block arrays on the stack); today they use a few dozen bytes. Scratch
  buffers go in `fm_engine`, like the 64-frame mix buffer.

## Constants the FM-1 build rejects

The fm1-dock image build rejects any 32-bit word in 0xFFC00000..0xFFCFFFFF
because it looks like a ROM address. Q8.24 -0.25 is exactly 0xFFC00000, and
`-32767 << 7` is 0xFFC00080, so such constants are easy to make by accident.
Clamp first and shift after, and don't write negative constants that land in
that range. Layer 4 of the engine check (below) scans for them.

## Aliasing threshold

The saw is a naive ramp with a 2-point polyBLEP correction. The test
`high_saw_note_has_low_aliasing` renders C7 (MIDI 96, 2093 Hz) at 44.1 kHz, takes
a 32768-point Blackman-Harris windowed FFT, and counts as aliasing all energy
more than 6 bins away from a harmonic of the note. The limit is **-25 dB**
relative to the total energy.

| Saw | Aliasing on this test |
| --- | --- |
| Naive ramp | -12.6 dB |
| polyBLEP, this engine | -27.9 dB |
| polyBLEP, double-precision model | -27.9 dB |

The fixed-point saw matches the floating-point model, so the remaining
aliasing is a property of 2-point polyBLEP, not of the number format. A
stronger method (a wider BLEP, or oversampling) can lower the threshold later
if listening tests call for it.

The pulse and square are held to the same **-25 dB** limit with the same
measurement (`high_pulse_and_square_notes_have_low_aliasing` in
`tests/test_osc.c`). Each is two polyBLEP saws, so each edge gets the same
correction as the saw's wrap.

| Wave at C7 | Naive | polyBLEP, double model | This engine |
| --- | --- | --- | --- |
| Square (50 %) | -14.2 dB | -28.6 dB | -28.6 dB |
| Pulse 25 % | -13.3 dB | -29.4 dB | -29.4 dB |
| Pulse 10 % or 90 % | -9.8 dB | -26.4 dB | -26.4 dB |
| Pulse 1 % or 99 %, unlimited | -1.2 dB | -12.9 dB | -12.9 dB |
| Pulse 1 % or 99 %, limited | | | -28.0 dB |

A 1 % pulse at C7 is 0.2 samples wide, inside the two-sample polyBLEP span, so
it is mostly aliasing whatever the precision. The oscillator therefore plays a
width at least two phase increments (two samples) from either edge of the
cycle, worked out when the note or the width changes; above a quarter of the
sample rate only a square fits. At 44.1 kHz the limit reaches a 1 % setting
only above 220 Hz (A3), and a 10 % setting only above 2.2 kHz.

Noise is white and is not measured for aliasing.

Synced osc2 is held to the same **-25 dB** limit
(`synced_osc2_has_low_aliasing`): osc1 at C6 (1047 Hz), osc2 alone and 11
semitones up, so each restart catches it most of the way through its cycle, a
near full-size jump. Aliasing counts against osc1's harmonics, the synced
sound's fundamental.

| Synced osc2 at C6, +11 semitones | No polyBLEP on the restart | Only the sample after it | This engine (both sides) |
| --- | --- | --- | --- |
| Saw | -20.9 dB | -20.3 dB | -29.1 dB |
| Square (50 %) | | | -32.0 dB |
| Pulse 25 % | | | -29.8 dB |

After a restart osc2's phase is under one increment, so its own polyBLEP
already treats the restart as a full wrap (a step of -2.0 for a saw); the
restart's correction replaces that with the real jump.

## Float-free check

`make check-float-free` runs `tools/check-engine.sh` on every `engine/*.c`.
Despite the name, it checks for constants the FM-1 build rejects as well as
for floating point and the heap.
Each layer can fail the check on its own:

1. The sources are compiled with the FPU turned off for code generation
   (`-mgeneral-regs-only`, plus `-mno-sse -mno-mmx -mno-80387` on x86), at
   `-O0` so nothing is folded away, and again at `-O2`. GCC then rejects any
   floating-point operation; Clang turns it into soft-float library calls,
   which layer 3 catches.
2. `float` and `double` are defined to undeclared names, so any
   floating-point type fails to compile, even an unused one. As a result the
   engine can include only headers that never mention them; today it includes
   only `<stdint.h>`.
3. The external symbols the objects reference, apart from those the engine
   defines itself, must be on a short allowlist (memory helpers, stack
   protection, 64-bit integer helpers). That rejects soft-float helpers such as
   `__muldf3`, libm, and the heap (`malloc`, `free` and so on).
4. No instruction immediate (as `objdump -d` prints it) or data word may fall
   in 0xFFC00000..0xFFCFFFFF. Desktop code generation differs from the
   device's, so this catches constants written in the source, not every word
   the device compiler might derive. fm1-dock's own check stays the final
   word.

The target then compiles the canaries in `tests/canary/` (floating-point
arithmetic, a `float` variable, a `malloc` call, and a 0xFFCxxxxx constant as
an immediate and in a table) along with the engine and
fails unless the check rejects each one. The check works on x86-64 and arm64
with GCC or Clang, so it runs on Linux, macOS and in CI.
