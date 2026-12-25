# LFO and velocity

How the engine (`engine/lfo.c`, `engine/voice.c`, `engine/osc.c`) moves a
sound over time and responds to how hard a key is played. Number formats are
in [fixed-point.md](fixed-point.md); voices, stealing and unison in
[voices.md](voices.md).

| Parameter | Range | Default | What it does |
| --- | --- | --- | --- |
| `lfo_wave` | 0..3 | 0 | 0 triangle, 1 saw (rising), 2 square, 3 random (sample and hold) |
| `lfo_rate_centihz` | 1..3000 | 500 | rate in hundredths of a hertz: 0.01 Hz to 30 Hz (5 Hz) |
| `lfo_delay_ms` | 0..5000 | 0 | after a note starts with no key down, the LFO is held at zero this long for every voice, then fades in over twice as long |
| `lfo_pitch_cents` | 0..1200 | 0 | pitch depth (vibrato) at full LFO, each way: osc 1's, and osc 2's while `lfo_pitch_osc2_cents` is -1 |
| `lfo_pitch_osc2_cents` | -1..1200 | -1 | osc 2's own vibrato depth; -1 takes `lfo_pitch_cents` |
| `pitch_env_osc1_cents` | -3200..3200 | 0 | osc 1's pitch at full envelope, signed (the pitch envelope, #58) |
| `pitch_env_osc2_cents` | -3200..3200 | 0 | osc 2's |
| `pitch_env_source` | 0..1 | 0 | the envelope it follows: 0 envelope 1 (filter), 1 envelope 2 (amp) |
| `pitch_env_dyna` | 0..3 | 0 | DYNAMICS: 0 off, 1..3 scale the depth by velocity (`engine/dyna.c`) |
| `lfo_pw_pct` | 0..49 | 0 | pulse width depth at full LFO, in percent of a cycle, each way |
| `lfo_cutoff_cents` | 0..5600 | 0 | cutoff depth at full LFO, each way, in the filter envelope's cents (the VCF LFO, #172; the converter takes 43 a step, fitted to PG-8X 2.0.13) |
| `wheel_pitch_cents` | 0..1200 | 50 | the mod wheel at full adds a vibrato this deep to both oscillators ([below](#the-mod-wheel)) |
| `wheel_pw_pct` | 0..49 | 0 | the mod wheel at full adds this to `lfo_pw_pct`, at most 49 in all |
| `wheel_cutoff_cents` | 0..5600 | 0 | the mod wheel at full adds this to `lfo_cutoff_cents` (#172; 0: the JX-8P has no wheel) |
| `amp_velocity_pct` | 0..100 | 0 | how much velocity sets the level: 0 ignores it, 100 follows the full curve |
| `amp_gate` | 0..1 | 0 | 1: the VCA is a gate (VCA MODE GATE, #63), up in about 1.5 ms (PG-8X's fastest attack, #274) and down with a 0.6 ms time constant; the `amp_*` settings then run envelope 2 apart from it |

Every depth defaults to 0 and so does `amp_velocity_pct`, so a patch that
does not set them renders byte-identical to an engine without this module
(`zero_pitch_depth_leaves_the_output_untouched`,
`zero_pulse_width_depth_leaves_the_output_untouched`, and the host's demo
render). The LFO reaches the cutoff with `lfo_cutoff_cents` (#172), summed
with the filter envelope's amount before the cutoff curve.

## One LFO, one delay

There is **one LFO for the whole engine**, free-running from
`fm_engine_init` (no key trigger), and **one delay and fade-in for all
voices**, as PG-8X 2.0.13 has (#501). Every voice wobbles in step at the same
depth, so a chord's vibrato or PWM moves as one instead of beating, and a
note added to a held chord joins its vibrato. The random wave is shared too:
every voice takes the same new level each cycle.

A per-voice, key-triggered LFO (each note starting its own phase) would be
an extra parameter later; its cost would be one LFO step per voice per tick
instead of one per tick.

## Control rate

The LFO and everything it modulates update once per **control tick of 32
samples** (`FM_LFO_TICK_FRAMES`, 0.73 ms or 1378 Hz at 44.1 kHz), not per
sample. Ticks are counted from `fm_engine_init`, and `fm_engine_render`
splits its work at tick boundaries, so the caller's block size never moves
them (`block_size_does_not_change_lfo_output` renders blocks of 1, 31, 255,
256 and 4096 frames byte for byte the same). At 30 Hz, the fastest rate, a
cycle still has 46 ticks; the steps of a vibrato are far below what the ear
hears as zipper noise, and the oscillators keep their phase across each step.

With every depth at 0 the ticks change no sample, so the engine does not
split its 64-frame mix chunks at them: the ticks a chunk passes run after it
and only advance the LFO and the tick count, without visiting the voices.
That keeps the default patch's cost where it was before the LFO existed.
Once a depth is set (and for one tick after it goes back to 0, to clear the
offsets) the chunks stop at every tick again. "A depth is set" is one
query, `mod_routed` (the LFO or the pitch envelope reaches any destination, or
the mod wheel's vibrato is up), asked by both the tick and the chunk split, so
a new LFO destination needs no change there.
`block_size_does_not_change_output_as_depths_come_and_go` turns the depths
on and off mid-note and checks blocks of 1, 31, 100 and 4096 frames still
render byte for byte the same.

## Waveforms

The LFO value is Q1.30, -1.0..+1.0. Its phase is unsigned Q0.32 of a cycle,
advanced each tick by an increment computed once per rate change:

    inc = rate_centihz * 2^(32 + 5) / (sample_rate * 100)

(5 is log2 of the tick length; one 64-by-32 divide, on a parameter change
only, and never by zero: `fm_engine_init` rejects a zero rate and the LFO
code returns a stopped LFO for one.) The phase resolution makes the rate
exact to far better than 0.01 %.

| Wave | Starts at | Shape |
| --- | --- | --- |
| triangle | 0, rising | 0 -> +1 -> -1 -> 0 |
| saw | 0, rising | 0 -> +1, jumps to -1, -> 0 |
| square | +1 | +1 for the first half cycle, -1 for the second |
| random | 0 | a new random level (xorshift32) at the start of each cycle, held until the next |

`lfo_rate_matches_the_setting_for_each_waveform` counts cycles of each
waveform at 0.05, 0.5, 5, 10 and 30 Hz over 20 or 200 seconds and checks the
count within one cycle.

## Delay and fade-in

A note played **with no key down** starts the delay for every voice: the LFO's
level drops to zero at the next control tick, for the notes still ringing too,
and is held there for `lfo_delay_ms`, then rises
in a straight line to full over twice `lfo_delay_ms`, so it is full at three
times the delay. That is PG-8X 2.0.13's shape (measured 2026-11-26, #384: the
depth leaves zero at b/127 s and is full at about three times that, read
from the fade curve at bytes 32, 76 and 127; t50 and t90 at bytes 64 and 127
are 2 and 2.8 times the delay; the same at LFO rates of 0.61, 4.04 and
8.86 Hz, and on the filter LFO as on pitch). With a delay of 0 the
LFO is at full depth at once. The delay is counted in ticks (rounded down),
the fade step is `2^30 / (2 x delay_ticks)`, both computed when the parameter is
set, so the tick has no divide. The engine keeps the tick the delay started at,
not a running counter, so ticks without modulation have nothing to count.
The start is the first tick after the note starts, even while every depth
is 0: a depth set later finds the delay already running, or over
(`lfo_delay_counts_from_the_note_even_with_no_depth_set`).

A note played **while a key is down** leaves the delay alone and joins at the
depth the others are at, also when it steals a voice, and in unison. "Down"
goes by voice, as measured on PG-8X 2.0.13 (2026-12-24, #501): a sounding
voice whose key is down. These don't count:

- a note held only by the pedal;
- a key whose voice was stolen;
- a note let go and still ringing, the same key's too.

So all notes off, all sound off or a patch load leaves nothing down, and the
next note starts the delay. A unison legato return is no new key and starts
nothing. `tests/test_lfo_delay.c` has a test for each case.

A note restruck with its key still down keeps its vibrato where it is, so the
pitch never jumps by up to the full depth in one sample.
`restriking_a_sounding_note_keeps_its_vibrato` restrikes a note at
the top of a one-octave vibrato and checks the pitch stays there.

`lfo_delay_holds_modulation_at_zero_then_fades_it_in_over_twice_the_delay`
plays a note with a square vibrato, a 100-cent depth and a 300 ms delay, at
5 Hz and at 2.5 Hz, and checks the pitch is unmodulated (under 0.5 cent) for
300 ms, then grows in a straight line (about 8, 25, 42, 58, 75 and 92 cents in
the 5 Hz half-cycles), then sits at 100 from 900 ms.

The filter has a second control clock: each voice updates its cutoff (and
the mix envelope) every 16 samples, counted from that note's start, so a note
gets its cutoff on its first sample. The two clocks are kept apart on
purpose. A note starts on any sample, so the two have no fixed phase, and
merging them would move one or the other and change the output (see #68).

## Routing

Every route goes through one summing point per voice, `engine/mod.h`:
each source times its route depth, added up per destination and held at
the int32 limits rather than wrapping. The sources are the LFO (after the
shared delay and fade, set every control tick), the note's velocity
(its level from `amp_velocity_pct` and the curve below, set when the note
starts), envelope 1 (the filter envelope's level) and envelope 2 (the amp
envelope's level as a share of the note's peak; with `amp_gate`, #63, the
amp envelope is the VCA's gate and envelope 2 runs the `amp_*` settings
on its own, its level its share), both set at the
16-sample control points, and the pitch envelope (envelope 1 or 2 as
`pitch_env_source` picks, times the DYNAMICS share at the note's velocity
when `pitch_env_dyna` is on, set every control tick); the destinations are each oscillator's pitch
(`FM_MOD_PITCH1` and `FM_MOD_PITCH2`), pulse width, level
(the amp envelope's peak, from velocity at full depth), cutoff (linear cents,
summed before the cutoff curve, #253, docs/fixed-point.md; from the LFO at `lfo_cutoff_cents`, #172, and from envelope 1, or envelope 2 when `filter_env_source` is 1, at
`filter_env_amount_cents`: a negative amount is the inverted mode,
closing the filter at full envelope) and mix (Q1.30 added to
osc2's level, `osc2_level_permille`, from envelope 1 or 2 as `osc_mix_env_source` picks, at
`osc_mix_env_permille`). Each voice keeps its sources as last set. A
destination can be summed alone (`fm_mod_update`): a note start takes
only its level again, so the vibrato carries on
(`restrike_keeps_the_lfo_sums_exactly`), and a control point only its
cutoff and mix. A control tick (`fm_mod_tick`) sums every destination but
those two: envelopes 1 and 2 are one source each for both, scaled by VCF
DYNAMICS for the cutoff and MIX DYNAMICS for the mix just before each is
summed, so a tick would sum one from the other's scaling
(`busy_cutoff_sum_stays_vcf_scaled_through_the_ticks`). A destination is
at rest (`fm_mod_at_rest`) with no route reaching it and its sum at 0; the voice's FM_BUSY_FILTER_ENV bit follows
the cutoff's rest, and FM_BUSY_MIX the mix's (with its glide). The tick's summing
(`fm_mod_tick`, `fm_mod_update`) and the getter are `static inline` in
`mod.h`, so they sit in the voice's code; only `fm_mod_reset` and
`fm_mod_set_route` are in `mod.c`. The depths are one `fm_mod_routes` the
engine owns and every voice shares; each voice keeps only its sums.

At each tick each sounding voice computes `lfo * fade` (Q1.30) and scales
it by each depth. A target whose depth is 0 gets an offset of exactly 0, and
the oscillators are only touched when an offset changes, so zero depth costs
no work and changes no sample.

### Pitch

`lfo_pitch_cents` is kept as Q16.16 octaves (`cents * 65536 / 1200`, exact
for multiples of 75 cents and otherwise off by under 1/65536 of an octave),
the depth of the LFO's route to osc 1's pitch, and to osc 2's unless
`lfo_pitch_osc2_cents` gives osc 2 its own (the JX-8P's DCO-1 and DCO-2 LFO;
PG-8X plays both at 4.72 cents of peak a step, #330).

The pitch envelope routes to each oscillator's pitch the same way, at
`pitch_env_osc1_cents` and `pitch_env_osc2_cents`: linear in the envelope's
level (half the level, half the cents), the same on every key, a negative
depth the exact mirror. The two add with the vibrato in the summing point.
With sync on nothing special happens and PG-8X's behavior follows: osc 1's
envelope moves the heard pitch, osc 2's only its timbre
(`synced_pitch_env_on_osc2_keeps_the_fundamental`). Each oscillator's offset `x` multiplies its
phase increment by `2^x`,
on top of the note, bend, unison detune and each oscillator's tuning:

- whole octaves are shifts, and the fraction `2^f` on [0, 1) is a quartic
  with Q30 coefficients fitted for relative error, under 0.011 cent;
- no divide: the increment for the unmodulated pitch is computed once per note
  or bend as before (a 64-by-32 divide per oscillator), and the tick only
  multiplies it, so vibrato adds no per-sample or per-tick divide;
- a bend, retune or tuning change while the LFO or the pitch envelope runs
  recomputes the base increment and keeps the current offset
  (`pitch_env_adds_to_tuning_and_bend`).

The trade-off: the pulse width limits (at least two samples from each edge)
and the 50 % square above a quarter of the sample rate are worked out from
the unmodulated pitch. A deep vibrato at very high notes can push a narrow
pulse a little past those limits for part of the cycle; the alternative was a
divide per oscillator per tick.

`lfo_to_pitch_moves_the_pitch_by_the_depth` checks a 1 Hz square LFO at
100 cents moves A4 to +100 and -100 cents within 1 cent.

### Pulse width

`lfo_pw_pct` (percent of a cycle, kept as Q0.32) is added to both
oscillators' set pulse widths, then clamped to 1..99 % and to the pitch
limits above. It changes only oscillators playing the pulse wave (the square
stays 50 %). A pulse is scaled to peak 1.0 at any width by a gain of
`1 / (2 max(w, 1 - w))`; set statically that is an exact divide, but under
modulation it is a reciprocal by Newton's method (the seed
`48/17 - 32/17 m` and two steps, good to about 1e-5 or 0.0001 dB), so the tick
has no divide. With a depth of 0 the exact gain is kept, byte for byte.

`lfo_to_pulse_width_moves_the_duty_by_the_depth` checks that a 1 Hz square
LFO at 30 % moves a 50 % pulse to 80 % and 20 % duty within 1 %, at the same
peak level.

## The mod wheel

CC 1 plays a **vibrato of its own** on both oscillators, as PG-8X 2.0.13's
wheel does (measured 2026-12-24, #502; the JX-8P has no wheel):

- it is always a triangle, whatever `lfo_wave` is, at the patch's LFO rate and
  phase (its phase on PG-8X is not measured);
- it ignores the LFO's delay and fade-in, so it works from the note's first
  control tick;
- its depth is `wheel_pitch_cents` in proportion to CC 1, on top of the
  patch's own vibrato, and works with that at 0.

`wheel_pw_pct` and `wheel_cutoff_cents` are different: they deepen the patch's
own LFO, so they follow its wave and wait for its delay. A move of the wheel
is smoothed over 16 control ticks. CC 121 puts the wheel down (PG-8X ignores
that message). With the wheel at 0 the output is the same byte for byte.
`tests/test_wheel.c` has a test for each of these.

## Velocity

Velocity (MIDI 1..127; 0 is a note off) sets the **amp envelope's peak**:

    curve = (velocity / 127)^2
    peak  = 1 - amp_velocity_pct / 100 * (1 - curve)

so velocity 127 is always full level, and at 100 % velocity 64 is about
-12 dB and velocity 32 about -24 dB, which feels even across the keyboard's
range (a squared curve, as on most velocity-sensitive synths). At 50 % the
softest notes are about -6 dB. The sustain level is scaled by the peak too
(a 70 % sustain stays 70 % of the note's own peak), and the attack still takes
its set time to reach the peak. Both are computed per note on (two constant
divides); the sample loop is unchanged, since only the envelope's targets
move.

Because velocity moves the envelope's targets rather than a gain after it,
the level never jumps:

- a **retrigger** of a sounding note (same note in poly, or a new unison
  note) at a softer velocity, while the level is above the new peak, goes
  straight to the decay and glides down from where it is over the decay time;
  a harder one rises from where it is (`softer_retrigger_glides_down_without_a_click`);
- a **stolen** voice starts the new note from silence at the new note's
  velocity, as before;
- a **unison legato return** (releasing the newest key while an older one is
  held) does not retrigger, so it **keeps the velocity of the last strike**:
  the pitch changes and the level carries on. Going back to the older key's
  own velocity would mean a level jump or a new envelope stage on a note
  nobody struck (`unison_legato_return_keeps_the_last_strike_velocity`).

`higher_velocity_gives_louder_output` checks that every step up in velocity
is louder, that the level follows the curve within 1 %, that 50 %
sensitivity goes halfway, and that 0 % ignores velocity.

Filter velocity (velocity also opening the cutoff) lands in #8 after the
filter.

## Cost

Per control tick (every 32 samples), for the whole engine: one LFO step.
Only while a depth is set: the delay and fade from their start tick, once for
all voices (one multiply during the fade), and per sounding voice two
32-by-32 multiplies into 64 bits (pitch and width depth), and only when an offset changes, the
2^x quartic (five multiplies) and one multiply per oscillator, and for a
pulse oscillator the clamp and the Newton reciprocal (five multiplies).
Velocity adds nothing per sample (one multiply per note on and per sustain
change, for the sustain target). No divides on the tick, but for the mod
wheel's vibrato: while the wheel is up its depth is worked out once or twice
a tick for the whole engine, two 32-bit divides by constants each time.

Measured with `make bench` (`host/bench.c`, the FM-1 CPU test's held chord
at 6 voices, 256-frame blocks) on an Intel i5-8350U desktop. The modulated
rows come from a copy of `firmware/cpu_test.c` that sets those parameters.
The machine was shared with other builds, so each figure is the best of
several runs, and runs vary by 10 % or more:

| Workload | ns / block, first run | ns / block, after review fixes (busier machine) |
| --- | ---: | ---: |
| main before #8, defaults (saw) | 10480 | 13996 |
| with #8, defaults (all depths 0) | 9890 | 13115 |
| with #8, osc 1 pulse, depths 0 | 13220 | 18430 |
| with #8, osc 1 pulse, 30-cent vibrato, 30 % PWM at 6 Hz, velocity 100 % | 14090 | 21079 |

With every depth at 0 there is no measurable cost: the default patch renders
as fast as main, within noise. With pitch and pulse width modulated, the LFO
adds about **150 to 450 ns per voice per 256-frame block** on this desktop,
about 7 to 14 % of a pulse voice. The FM-1 CPU test (`firmware/`) runs the
default patch, so its numbers do not change; timing the modulated case on
the device is for the CPU test's next round (#13).

Memory: each voice grows by 36 bytes (its offsets and velocity peak; the oscillator pair's unmodulated increments and offsets; the
envelope's peak and sustain target), and `fm_engine` holds the LFO (20
bytes), its routing (16) and two tick counters. That made `fm_engine` 4056
bytes, 392 more than before; with the filter (#7) and sync and cross-mod (#6) it is 5252. Nothing is allocated and the render path
adds no stack arrays.
