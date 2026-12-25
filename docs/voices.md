# Voices, stealing, sustain, bend and unison

How the engine (`engine/engine.c`, `engine/voice.c`) turns notes into
voices. Everything up to [Unison](#unison) is poly mode, the default. The
number formats are in [fixed-point.md](fixed-point.md).

## Voice count

`fm_engine_init(e, sample_rate, voice_count)` sets the voice count, 1 to
`FM_MAX_VOICES` (8). The FM-1 plays 4 voices (`PLAY_VOICES` in `firmware/play.h`):
Eric's decision on 2026-11-15, final. 6 voices are not being pursued. The device
measurements behind it are in [device-test.md](device-test.md#results-13). The
desktop render tool takes `-v VOICES` (default 6); the scorecard renders at
the device's 4 (schema s15, #466), against PG-8X at 6, its fewest. The tones
whose scorecard notes steal a voice at 4 are listed in #471. The scorecard
also scores every tone at 6 voices and reports it beside the 4-voice headline,
with each tone's 4-voice cost (#484), so a change to a tone isn't hidden by a
note stealing a voice whose release is still sounding. The
render tool plays one MIDI channel, `-c CHANNEL` (default: the channel of the
first note on); the engine itself has no notion of channels.
All voice state is in the caller's `fm_engine`; nothing is allocated.

## Which voice a note gets

On a note on, in this order:

1. **Same note.** If a voice is already sounding that note (held, held by
   the pedal, or releasing), it plays it again: its attack restarts from the
   current level, so there is no click and no second voice. So at most one
   voice ever has a given note.
2. **Its last voice.** Otherwise, if the voice that last played this note is
   idle and no other note has played on it since, it gets that voice back, as
   PG-8X 2.0.13 does ([#164](https://github.com/ericdahl-dev/fm1-8p/issues/164),
   measured 2026-11-19). A voice keeps its oscillators' phase while idle, so a
   key played again starts where it left off, as on PG-8X.
3. **Idle voice.** Otherwise an idle voice takes it: the one whose last note
   on or off was longest ago (least recently used). A voice never played
   counts as the longest ago, so new notes use every voice before reusing one.
   An idle voice's filter envelope and envelope 2 keep releasing, and its
   next note, this key or another, attacks from where they then are, as on
   PG-8X 2.0.13 ([#396](https://github.com/ericdahl-dev/fm1-8p/issues/396),
   measured 2026-11-26): a tone with a short amp release and a long filter
   release starts a note on a played voice as open as that release has left
   it. All sound off starts them from 0 again, and so does loading a patch:
   the new patch's first note on a voice starts both from 0, unless that
   voice was still sounding at the load and is struck again before it has
   gone quiet (then it carries on, as any note struck again). Turning a
   knob does not: PG-8X carries the level on through a parameter change
   (1308.7 cents against a first note's 27.4, the host stepping ENV-1's
   times mid-render), and so do we. What PG-8X does on a program change is
   not measured; starting from 0 is what the FM-1 did before #396.
4. **Steal.** Otherwise a sounding voice is stolen. The engine takes the
   first non-empty group, and within it the voice whose last note on or off
   was longest ago:
   1. released voices (key up, in their release),
   2. voices held only by the sustain pedal,
   3. held voices (key down).

   So the quietest, least-needed note goes first: an old release before a
   recent one, any release before a pedal-held note, and a held note only when
   every voice is held, the oldest first.

A stolen voice starts the new note **at once, from the levels its envelopes
are at**, as PG-8X 2.0.13 does. The amp envelope restarts its attack from its
current level, toward the new note's peak. The filter envelope does the same,
so the new note is as bright as the stolen one was, and goes on from there.
This is the same as playing a note again on its own voice, only with a new
pitch, except that the LFO's delay starts again, as on PG-8X (a stolen
voice's vibrato drops away for the new note and builds back over the delay).

There is no fade and no gap, and the oscillators keep their phase, so the
level and the waveform carry straight on (`a_steal_does_not_click`). The
filter's key tracking and the pitch move to the new note at once. The LFO
starting again moves a pulse width the LFO was sweeping back to its center
at once, as on PG-8X, whose LFO starts again too (that step itself is not
measured on PG-8X).

PG-8X 2.0.13 was measured on 2026-11-20 (SELFNOISE 0, 6 voices all busy,
chorus off, the stolen voice alone through a 700 Hz highpass). A releasing
voice that gets stolen keeps its level through the steal with no dip, and the
new note's first 20 ms are as bright as the old note's: −6.6 dB against
−6.3 dB, where a fresh voice is at −15.9 dB. PG-8X takes the same voice the
rules above take: a released voice before a held one, the one released
longest ago, and among held voices the oldest.

Until this change, the engine faded the old note out over 3 ms and then
started the new note from silence, with both envelopes at 0. On a chord
change, SOUNDTRACK came out about 19 dB darker than PG-8X above 1 kHz.

A note played again right after another note stole its voice is not on any
voice, so it gets one by the rules above: on a 1-voice engine it steals it
back and carries on from the level there.

Ages are kept as a counter of note ons and offs (`stamp`), compared as a
wrapping 32-bit difference, so they never overflow in practice (2^31 events).

## The spare voice

With 4 voices, a chord change often steals voices whose releases still sound,
and those tails stop short. `fm_engine_set_spare_voice(e, 1)` gives one of them
a voice of its own to end in. It is off unless the host asks: the FM-1 does
(`play_init`), and the render tool does with `-S`.

- **What it saves:** when a new note would take a **releasing** voice, that
  voice trades places with the spare one, which is idle. The tail plays on
  sample for sample, and the note starts as it would on any idle voice: with
  one tail saved, 4 voices and the spare play exactly what 5 voices play at the
  same mix gain (`tests/test_spare.c`).
- **What it leaves alone:** a held or pedal-held note is stolen as above. So is
  a second releasing voice while the spare still plays a tail: the first tail
  plays on, and the second note starts at once from the level it cuts, so
  neither clicks.
- **The same key again** takes its tail back from the spare voice, as a key
  struck again always does. One exception: with every other voice held, the
  note steals a held voice and the tail ends beside it.
- **Who gets it** is decided by the patch's settings and the keys, never by a
  measured load, so the module, a render and the gate play alike. Sync,
  cross-mod and a spike wave on either oscillator cost too much for one voice
  more: no tail is saved. The same goes for a filter resonance of 91 to 111
  per mille, where every voice works out both tops of the cutoff range, and for
  a pulse wave on either oscillator with the ring and a moving mix below
  resonance 150. A
  resonance gliding over or into that range counts as in it, since it could get
  there within a block; so does a sounding filter still leaving it. Nor is a
  tail saved with the gate on, or while the new note's
  or any sounding note's amp release is under 50 ms: such a tail is hardly
  missed, and voices ending together cost more than held ones. That is the
  release the key really gets: key follow shortens it up the keyboard, so a
  patch can save tails low down and not at the top.
- **If that changes while a tail plays** (a patch load, a control, a high key),
  the spare voice stops before the next sample. A ramp takes the tail's last
  sample down to 0, by 1/32 of what is left each sample (a time constant of
  0.7 ms at 44.1 kHz, gone within 535 samples), so there is no click and no
  block with five costly voices. No tail is saved until the ramp ends. Turning
  the spare voice off ends its tail the same way.
- **Level:** each voice stays at `1 / voice_count`, so nothing changes until a
  release would have been cut. A full chord and a tail, all in phase at the
  loudest, can reach the soft clip, as 5 voices at that level would.
- No note is ever given to the spare voice, unison leaves it out, and it isn't
  in `voice_count`. It does follow the bend, the controls and CC 120, and
  `fm_engine_active_voices()` counts it, so a caller doesn't stop under a tail.
- It is `voices[voice_count]`, a voice `fm_engine` already has, so it needs
  `voice_count` below `FM_MAX_VOICES`.

## Release and idle

A note off starts the release (unless the pedal holds the note). When the
release reaches zero the voice goes idle: it costs nothing to render and is
the first choice for the next note. `fm_engine_active_voices()` counts
voices that are sounding, so a caller (or the CPU test) can see voices free
up.

## Sustain pedal (CC 64)

- Value 64 or more is down, below 64 is up.
- While the pedal is down, a key that comes up leaves its note sounding at
  its sustain level, whether the note started before or after the pedal went
  down.
- Playing a pedal-held note again restarts it on the same voice and it is
  held by its key again.
- When the pedal comes up, every note it was holding releases. Notes whose
  keys are still down keep sounding.
- CC 123 (all notes off) releases every note, including pedal-held ones.
  CC 120 (all sound off) silences every voice at once.

## Pitch bend

`fm_engine_pitch_bend(e, value)` takes the MIDI 14-bit value, 0 to 16383,
with 8192 as center (the host builds it from the message's two data bytes,
least significant first). Values above 16383 are ignored.

- **Range:** the `bend_range_semitones` parameter, 0 to 24, default 2. Full
  down (0) is exactly `-range` semitones; full up (16383) is `8191/8192` of
  `+range`, as MIDI defines it.
- **Format:** the bend is kept as Q16.16 semitones,
  `(value - 8192) * range * 8`. That equals
  `(value - 8192) / 8192 * range * 65536` exactly, so there is no rounding,
  and the largest value (24 semitones) is about 1.6 million, far inside
  `int32_t`.
- **Pitch:** each voice's pitch is `note << 16` plus the bend, in Q16.16
  semitones; each oscillator adds its own tuning (octave and fine) to it.
  A pitch outside the table's notes 0 to 131 folds back by whole octaves,
  with the increment shifted by the same power of two, so intervals stay
  exact up to the cap just under Nyquist. Between semitones the frequency is
  the note below times 2^(f/12), by a cubic series (under 0.001 cent off),
  and it is exact on whole notes (see
  [fixed-point.md](fixed-point.md#formats)).
  `pitch_bend_shifts_pitch_by_its_range` checks full down, full up, a
  semitone and an in-between value within 1 cent;
  `tuned_increment_matches_exact_pitch` checks every cent over two octaves
  each way within 0.01 cent.
- A bend retunes every sounding note at once and applies to new notes.
- Changing `bend_range_semitones` applies the last bend value again with the
  new range.

## Portamento (#62)

`portamento_ms` is the glide's time constant, tau; 0 is off. As on PG-8X
2.0.13 (measured 2026-11-18), a glide is exponential in pitch: the distance
left falls by 1/e every tau, the same tau for any interval, up or down. Each
control tick (32 samples) a gliding voice's offset falls by
`1 - exp(-tick / tau)`, rounded up on its size so it always ends; under
1/1000 semitone it lands exactly.

- **From the last note played**, also one let go (Eric's rule). Notes struck
  together each glide from the one before. The engine keeps one last note
  for everything it is sent, so sequencer notes and live keys glide from
  each other (`porta_sequencer_and_keys_share_the_last_note`).
- **The same note struck again mid-glide lands at once:** the last note
  played is itself (`porta_same_note_again_mid_glide_lands`).
- **A note that steals a voice** glides from the last note played
  (`porta_stealing_note_glides_from_the_last_note`), and keeps gliding when
  the stolen key comes back on another voice
  (`porta_stealing_note_keeps_its_glide_when_the_stolen_key_comes_back`).
- **Unison:** the voices glide on from where they are, for a new note and
  for the legato return.
- A voice that goes quiet stops gliding.
- **Unmeasured on PG-8X:** which note it glides from for a chord, or for a
  new note while two are held. The rule above covers both.

## Unison

The `voice_mode` parameter picks how notes get voices: 0 is poly (the
default, everything above), 1 is unison. In unison every voice plays the
same note, detuned, for big mono leads and basses. Exactly `voice_count`
voices stack (the voices past it in `fm_engine` never sound), and the
render still skips voices that are idle, so a unison note costs the same as
a chord of `voice_count` notes and silence costs nothing.

Each unison voice has its own filter and filter envelope, as in poly. A new
note retriggers both envelopes of every voice; a legato return leaves both
running. The filter's key tracking follows the note number, not each
voice's detuned pitch (nor the bend or the oscillators' octave, coarse and
fine tune), so every voice of a unison note has
the same cutoff. A voice left sounding by a mode switch keeps tracking the
key it was playing while it releases.

### Detune

`unison_detune_cents`, 0 to 100, default 20, is the spread from the lowest
voice to the highest. The voices sit evenly across it, centered on the note:
voice `i` of `n` is offset by `cents * (i / (n - 1) - 1/2)`. With 4 voices
and 60 cents they are at -30, -10, +10 and +30 cents; one voice has no
detune. The offsets are kept per voice in `fm_engine.detune` as Q16.16
semitones, the same format as the bend, and added to the note and bend
before the pitch-to-increment lookup:

    detune[i] = cents * 65536 * (2i - (n - 1)) / (200 * (n - 1))

The product is at most 100 * 65536 * 7 (about 46 million), inside
`int32_t`; the divisor is at least 200 because one voice skips the divide;
the division truncates toward zero, so the spread stays symmetric, and it is
off by under 1/65536 of a semitone. The offsets are computed when
`voice_mode` or the detune changes (a detune change retunes a sounding
unison note at once), never per note or per sample. The pitch error between
semitones (under 0.8 cents, see [Pitch bend](#pitch-bend)) applies to each
voice. `detune_spreads_voice_pitches_by_the_set_amount` checks each voice's
frequency for 2, 4 and 8 voices.

### Which note plays: last-note priority

Unison is monophonic. The engine remembers which keys are down, oldest
first (up to 16, `FM_HELD_MAX`; past that the oldest is forgotten):

- **Note on: retrigger.** The new note always wins. Every voice moves to it
  and its envelope restarts its attack from the current level, the same as
  playing a note again in poly. Nothing fades: the oscillators keep
  their phase and only their increment changes, so the waveform has no jump
  and the level only rises from where it was.
- **Note off of the sounding note: legato.** If other keys are still down,
  the voices go back to the newest of them without retriggering: the pitch
  changes, the envelope carries on where it is. If no key is down, every
  voice releases, or is held by the sustain pedal.
- **Note off of any other key** just forgets that key.
- **Sustain pedal:** it holds the note once the last key is up, and a new
  note on while it holds retriggers as above. Pedal up releases it. A key
  released while others are down does not stay as a pedal-held fallback.
- **CC 123 / CC 120** release or silence every voice, as in poly, and forget
  the keys that were down.
- **Portamento** ([above](#portamento-62)) glides the voices on from where they are, for a
  new note and for the legato return alike.

`new_note_retriggers_and_release_returns_legato_to_held_note` checks the
retrigger, the legato return and both pitches, and
`unison_note_changes_do_not_click` checks a start, a retrigger, a legato
return and a release for jumps, as the poly click test does.

### Switching modes

Changing `voice_mode` releases every note (as CC 123 does) and forgets the
held keys, so each mode starts clean: the next poly note gets a voice by the
usual rule, in tune, and the next unison note takes every voice. Notes that
were sounding fade out with their release; a key that was down at the
switch does nothing when it comes up. The voices still sounding belong to
no note from then on: a note on never reuses one (it takes a voice by the
usual rule, which may steal it), and a bend does not retune it, so a unison
tail ends at its own detuned pitch instead of collapsing onto the new note.
Setting the mode to the value it already has changes nothing, and neither
does changing the detune in poly mode. In poly every voice's detune is 0.

### Gain

Unison changes no gain. Each voice is still mixed at `0.72 / voice_count`,
so a unison note at full level peaks exactly where a full chord does: at
most the knee, 23600 (-2.85 dBFS), when the saws line up, which they do at 0 cents (all
voices start a unison note from the same phase on a fresh engine). With
detune the saws drift in and out of phase and the peak moves between that
ceiling and well below it. That makes one unison note `voice_count` times
(at 6 voices, 15.6 dB) louder than one poly note, as stacking oscillators
on a real synth does. `unison_at_full_velocity_never_clips` checks 1 to 8
voices at 0, 7 and 100 cents, through a retrigger, with the default patch
(filter open). As with a chord, high filter resonance can lift a unison
note past that ceiling to full scale, where the int16 conversion
saturates (see [Gain staging](#gain-staging) and #24).

## Gain staging

| Stage | Format | Peak |
| --- | --- | --- |
| Saw | Q8.24 | 1.0 (polyBLEP keeps it within +-1.0) |
| Oscillator mix | Q8.24 | 2.0 (every waveform peaks at 1.0; the mix sums the two at their levels) |
| Filter output | Q8.24 | the input's level with the filter open or no resonance (linear, to the hold's +-16.0, `FM_FILTER_HOLD`); with high resonance about the feedback clip's +-4.0 |
| Voice: filter output times amp envelope | Q8.24 | as the filter output |
| Sum of voices (`fm_engine.mix`) | Q8.24 | 2 x `voice_count` with no resonance (both oscillators full); at most the filter's hold, 16.0 x 8 = 128.0, all of Q8.24's range (eight voices at +16.0 on one sample would be one step past it; nothing measured comes near) |
| Mix gain | Q1.30 | `FM_MIX_GAIN_Q30 / voice_count` (`engine/fm1_8p.h`: 386669466, about 0.36), rounded down: 0.25 times 3.17 dB, PG-8X's level (#102); times the VCA LEVEL in Q30 (`level_gain`, exact at full, live and gliding, #169) |
| Output before conversion | Q8.24 | 0.72 with no resonance; more with high resonance |
| Chorus, when on (dry plus wet, #104) | Q8.24 | up to the output plus its delayed copy at 1.21 times the dry's level (#312), so in phase at most 2.21 times the output; an eight-note chord at full level, all in phase, peaks at 28684 after the soft clip (-1.16 dBFS; 22905 with the chorus off, `tests/test_chorus.c`) |
| Output makeup and soft clip (#24, #102; `engine/output.c`) | Q8.24 to `int16_t` | x 2 (+6 dB), a pure gain up to the knee at 23600 (-2.85 dBFS); above it the soft clip bends toward full scale and holds at 0.966 of it (31642, -0.3 dBFS), so at output shift 0 the output never reaches the rails |
| Output gain (`fm_engine_set_output_shift`, #342; `engine/output.c`) | `int16_t` | x 2^shift, then a hard clamp at +-32767. Shift 0 (the default) is the engine's own level. At shift 1 and up the soft clip never shapes a sample: anything at its knee is past the clamp after one doubling, so the device hard-clips (at shift 2, everything over 8191 at the engine's level, -12 dBFS), and the stage computes it as the makeup's plain shift, doubled and clamped. The FM-1 module plays at `FM_OUT_SHIFT_DEVICE`, 0 (#320): the engine's own level, so the device plays the soft clip and never reaches the clamp. There SOUNDTRACK's velocity-127 chords (4 voices, held 34 s) peak at -0.92 to -1.51 dBFS and saturate nothing, and one C4 at velocity 100 peaks at -11.5 dBFS (`tests/test_headroom.c`) |
| To the DAC | `int32_t` | `play_render` adds the engine's samples, as they are, into fm1-dock's output buffer (`firmware/fm1_8p/fm1_8p.c`); what fm1-dock does after that is outside this repo |

Every stage up to the output gain is in the engine, so every render path
runs it: the device (`play_render`, at `FM_OUT_SHIFT_DEVICE`), the render
tool (`fm1-8p-render`: the engine's level, or the device's with `-d`), the
gate and `cpu_test`. The scorecard renders at the engine's level and never
takes `-d` (`tools/scorecard_cmd.py`, pinned by a test), so its PG-8X
comparisons don't move with the module gain.

Each voice is scaled by `1 / voice_count`, then a fixed -8.83 dB: the
-12 dB of #24 (a voice's two oscillators at full peak at 2.0, as they sum on
PG-8X, and the chorus adds up to +5.9 dB to voices in phase) plus 3.17 dB,
which puts a voice at PG-8X 2.0.13's level (#102). That match was made at 6
voices, on both sides. At the device's 4 voices each voice plays 6/4 louder,
20 log10(1.5) = 3.5 dB over PG-8X's level, and the scorecard (s15, at 4
voices against PG-8X at its fewest, 6) reads it as about +3.5 LU of loudness
gap on every tone. That is expected: it is the device's real level. Eric chose
the scorecard at 4 voices (#466), so the device keeps 1 / voice_count, and
the +3.5 LU must not be "fixed" by quieting the device. PG-8X was 3.2 dB louder on
every path measured (one DCO or two, one note or six, filter, highpass, VCA
modes), and it stays linear: a six-note two-DCO chord at 1 and at 6 notes
keeps the same ratio and peaks at -0.5 dBFS. So the soft clip's knee moved
up by the same 3.17 dB, from -6 dBFS to -2.85: everything that was linear
before is still linear, 3.17 dB louder. The output gives 6 dB back (+6 dB
makeup) and bends anything past the knee with a soft clip. The worst case
short of self-oscillation, 8 voices in unison with no detune at velocity
127, both oscillators full, resonance up to 700 at any cutoff, in any chorus
mode, peaks at -0.3 dBFS and never at the rails
(`the_worst_case_chord_stays_below_full_scale`). The soft clip is
knee + h d / (h + d) past the knee by d (h = full scale - knee), read from a
129-entry table (`tools/gen_softclip_table.py`) with linear interpolation,
so the render path has no divide. The filter (#7) uses the same
headroom: at high resonance its peak near the cutoff lifts a voice above the
saw's level, up to the feedback clip's +-4.0 in theory (4x what the mix gain
budgets; the filter's hold is +-16.0). Measured at resonance 1000, cutoff 13700 cents and highpass 3, one
note on a 1-voice engine peaks at about 27100 (-1.6 dBFS) before the trim and
makeup. High resonance, even self-oscillation, now goes through the output
soft clip, which holds at 0.9 of full scale, so the conversion never
saturates.

The cost of this is level: one note on a 6-voice engine peaks at
`16384 / 6` = 2731, about -21.6 dBFS (-18 dBFS for 4 voices). That is normal
for a polysynth without a limiter. Velocity
([modulation.md](modulation.md#velocity)) only lowers a note from there. Once
a patch level exists, the output gain can be revisited with real patches and
the CPU test's final voice count.

`full_chord_at_max_velocity_never_clips` plays every voice count from 1 to 8
in octaves (whose saws wrap together, the worst case) with the default patch
(filter open) and checks no sample reaches +-32767, and that the peak stays at
or below 16384.

## Clicks

`no_click_when_a_voice_starts_is_stolen_or_ends` plays notes 0 to 4 (8 to
10 Hz, whose saws change by under 2 LSB per sample) on a 4-voice engine
through starts, a steal and two releases, and checks that no sample differs
from the one before by more than **128 LSB** (about -48 dBFS). A cut or an
instant restart anywhere but the start of a cycle would jump by hundreds to
thousands of LSB. Starts and ends are click-free with any attack or release
of a few ms; a 0 ms attack or release is a deliberate hard edge.

## Cost

Per sounding voice, per sample: one envelope step, one sample of the
oscillator pair (a saw has a 64-by-32 divide on the two samples around each
wrap, a pulse or square on both edges, and the mix adds a multiply when both
oscillators sound; see [fixed-point.md](fixed-point.md)), the filter (a
filter-envelope step, five 32x32->64 multiplies for the 4-pole lowpass plus
one for the highpass when it is on, and a cutoff update every 16 samples;
wide open, as by default, it is four compares, and with no envelope amount
the envelope is not stepped; see [fixed-point.md](fixed-point.md#filter)),
one 64-bit multiply for the amp, and
an add into the mix buffer. The oscillator pair and the filter are most of a voice's
per-sample cost; a unison note pays both once per voice, like a chord. The
LFO and velocity add nothing per sample; their per-tick cost is in
[modulation.md](modulation.md#cost). Idle voices are skipped. Per sample for
the whole engine: one
64-bit multiply (the mix gain) and the int16 conversion.

The mix buffer is 64 frames of `int32_t` inside `fm_engine` (256 bytes), so
the audio interrupt's stack holds only a few locals whatever the block size.
The voices take about 2.4 KiB with room for 8 (312 bytes each on x86-64,
288 on the FM-1: the oscillator pair is 96 with its sync and cross-mod
state, and the filter 124, its state and its envelope). The envelopes'
times and sustain are not in the voices: the engine keeps one set for the
amp envelopes and one for the filter envelopes, and every voice's
envelope points at it (#19), so a setting change is written once and
retimes only the envelopes that are running. Unison adds 49 bytes (8
detune offsets and the 16 held keys). With the chorus (its 4 KiB delay
line and a 256-byte right-side buffer) `fm_engine` is about 8.8 KiB (at
most `FM_ENGINE_BUDGET_32` bytes on the FM-1 and `FM_ENGINE_BUDGET_64` on
x86-64: a base plus 4 bytes a param, in `engine/fm1_8p.h`), so static
storage is recommended.

Divisions all happen on events. A note on costs two 64-by-32 divides per
voice (one per oscillator's pitch, plus one more for each pulse oscillator's
gain), and a pitch bend message the same per sounding voice. In unison a note
on or a legato return costs that for every voice (up to 32 divides at 8
voices with two pulse oscillators); a detune or mode change adds one 32-by-32
detune divide per voice, and the device CPU test should time a burst of these.
Sync adds none on events: where a restart falls inside the sample comes from
a reciprocal of osc1's increment, worked out by Newton steps (no divide)
whenever the increments change while sync or cross-mod is on. A restart
divides only when osc2's own wrap lands in the same sample, like a saw's
polyBLEP around a wrap: one divide when osc2 wrapped first (in place of the
one its saw would make on the next sample), two when the restart came first.
Rendering in unison is no different from rendering the same number of poly
voices. A fast bend sends a few hundred messages a second, so a few dozen
divides each is far below the render's cost, but they run wherever the caller
applies MIDI events.
