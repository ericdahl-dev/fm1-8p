"""Tests for tools/jx8p.py, the JX-8P factory patch converter (run by `make check-patches`)."""
import functools
import os
import re
import sys
import tempfile
import math
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import cutoff_curve  # noqa: E402
import jx8p  # noqa: E402

SYX = os.path.join(ROOT, "data", "jx8p-factory-1-32.syx")


@functools.lru_cache(maxsize=None)
def factory():
    with open(SYX, "rb") as f:
        return tuple(jx8p.parse_syx(f.read()))


class ParseTest(unittest.TestCase):
    def test_the_factory_dump_holds_32_tones_in_panel_order(self):
        tones = factory()
        self.assertEqual(len(tones), 32)
        self.assertEqual(tones[0].name, "PIANO 1")
        self.assertEqual(tones[16].name, "SOUNDTRACK")
        self.assertEqual(tones[31].name, "PSYCHMELLO")

    # a cut-off dump: the message that has no F7 is named by file and offset
    def test_a_message_without_f7_names_the_file_and_offset(self):
        data = b"\xf0\x7d\x01\xf7" + b"\xf0\x41\x35\x00\x21"
        with self.assertRaisesRegex(ValueError, r"cut\.syx: the SysEx message at offset 4 has no F7"):
            jx8p.parse_syx(data, "cut.syx")


def patch(name):
    for t in factory():
        if t.name == name:
            return jx8p.to_engine(t)
    raise KeyError(name)


def patch_with(name, **data):
    """The factory tone name with some data bytes changed (by their jx8p constant name)."""
    for t in factory():
        if t.name == name:
            params = bytearray(t.params)
            for k, v in data.items():
                params[getattr(jx8p, k)] = v
            return jx8p.to_engine(jx8p.Tone(t.name, bytes(params)))
    raise KeyError(name)


class MapTest(unittest.TestCase):
    # engine/osc.h fm_wave: 0 saw, 1 pulse, 2 square, 3 noise
    def test_waveform_switch_positions_map_to_engine_waves(self):
        self.assertEqual(patch("POLY BRASS")["OSC1_WAVE"], 0)    # 96: sawtooth
        self.assertEqual(patch("SQUARELEAD")["OSC1_WAVE"], 2)    # 32: square
        self.assertEqual(patch("BUBBLES")["OSC1_WAVE"], 4)       # 64: pulse, PG-8X's spike (#150)
        self.assertEqual(patch("T O M S")["OSC2_WAVE"], 3)       # 0: noise

    # the JX-8P's pulse is PG-8X's narrow spike, the engine's FM_WAVE_SPIKE (#150), which has no
    # width: the pulse width params stay at the engine's default, for the rectangle pulse alone
    def test_pulse_is_the_spike(self):
        for name, dcos in (("BUBBLES", (1, 2)), ("ARCOSTRING", (2,)), ("ORGAN 2", (2,)),
                           ("RES LEAD", (1,)), ("SYNC LEAD", (1,))):
            e = patch(name)
            for n in dcos:
                self.assertEqual(e["OSC%d_WAVE" % n], 4, (name, n))
                self.assertEqual(e["OSC%d_PULSE_WIDTH_PCT" % n], 50, (name, n))
        self.assertNotIn(1, [jx8p.to_engine(t)[f] for t in factory() for f in ("OSC1_WAVE", "OSC2_WAVE")])

    # range (16' is octave -1, 8' is 0) plus tune: the pitch of each oscillator in semitones
    def test_range_and_tune_set_each_oscillators_pitch(self):
        def pitch(e, n):
            return 12 * e["OSC%d_OCTAVE" % n] + e["OSC%d_COARSE_SEMIS" % n]
        e = patch("FAT FIFTH")                  # DCO1 16' tune 62, DCO2 16' tune 97
        self.assertEqual(pitch(e, 1), -12)
        self.assertEqual(pitch(e, 2) - pitch(e, 1), 7)
        e = patch("LO STRINGS")                 # DCO1 16' tune 66, DCO2 16' tune 60: unison
        self.assertEqual(pitch(e, 2), pitch(e, 1))
        e = patch("SOUNDTRACK")                 # DCO1 8' tune 0, DCO2 8' tune 2: both -12
        self.assertEqual((pitch(e, 1), pitch(e, 2)), (-12, -12))

    # DCO-1 TUNE is osc1's own coarse tune (#108): each DCO plays its own pitch, nothing folded into
    # osc2 (which had moved a whole patch, WINDCHIMES 9 semitones down).
    def test_dco1_tune_is_osc1s_coarse_and_each_dco_keeps_its_pitch(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["OSC1_COARSE_SEMIS"].param, "OSC1_COARSE_SEMIS")
        def sounding(e):                        # each oscillator's pitch as the engine plays it
            return (12 * e["OSC1_OCTAVE"] + e["OSC1_COARSE_SEMIS"], 12 * e["OSC2_OCTAVE"] + e["OSC2_COARSE_SEMIS"])
        self.assertEqual(sounding(patch("MUSIC BOX")), (28, 32))      # DCO-1 2' +4, DCO-2 2' +8
        self.assertEqual(sounding(patch("WINDCHIMES")), (21, 36))     # DCO-1 2' -3, DCO-2 2' +12

    def test_dco2_fine_tune_is_100_cents_around_67(self):
        # PG-8X centers FINE at 67, 100 cents over 0..127 (#256)
        self.assertEqual(patch("HI STRINGS")["OSC2_FINE_CENTS"], 13)    # 83
        self.assertEqual(patch("SOUNDTRACK")["OSC2_FINE_CENTS"], -15)   # 48
        self.assertEqual(patch("PIANO 3")["OSC2_FINE_CENTS"], -35)      # 22
        self.assertEqual(patch("CHURCHBELL")["OSC2_FINE_CENTS"], -12)   # 52: its beat rates on PG-8X

    # PG-8X 2.0.13 sums the DCOs, each at its level byte over 127 (measured, #102)
    def test_each_dco_level_is_its_byte_over_127(self):
        e = patch("ORGAN 2")                    # 105 and 0
        self.assertEqual((e["OSC1_LEVEL_PERMILLE"], e["OSC2_LEVEL_PERMILLE"]), (827, 0))
        e = patch("LO STRINGS")                 # 127 and 127, MIX ENV 0
        self.assertEqual((e["OSC1_LEVEL_PERMILLE"], e["OSC2_LEVEL_PERMILLE"]), (1000, 1000))

    # VCA LEVEL, as PG-8X 2.0.13 plays it: 0.30 dB a step below 127, linear in dB down to 0
    # (-38.1 dB, not silent), measured at 127/112/96/88/64/32/16/8/4/1/0 within 0.1 dB.
    def test_vca_level_is_0_30_db_a_step_into_the_amp_level(self):
        self.assertEqual(patch("PIANO 1")["AMP_LEVEL_PERMILLE"], 1000)    # 127
        self.assertEqual(patch("FAT FIFTH")["AMP_LEVEL_PERMILLE"], 260)   # 88: -11.7 dB
        self.assertEqual(jx8p.amp_level_permille(0), 12)                  # -38.1 dB
        self.assertEqual(jx8p.amp_level_permille(64), 114)                # -18.9 dB
        field = next(f for f in jx8p.FIELDS if f.name == "AMP_LEVEL_PERMILLE")
        self.assertEqual(field.param, "AMP_LEVEL")

    # CROSS MOD: off, 1 (SYNC 1), 2 (SYNC 2: sync and the ring), 3 (X-MOD: the ring). The JX-8P's
    # cross mod is a ring (osc_ring, #105), not the engine's FM (osc_xmod), so XMOD_AM sets osc_ring.
    def test_cross_mod_sets_sync_and_the_ring(self):
        def xm(name):
            e = patch(name)
            return e["OSC_SYNC"], e["XMOD_AM"]
        self.assertEqual(xm("PIANO 1"), (0, 0))      # 0
        self.assertEqual(xm("T O M S"), (1, 0))      # 32
        self.assertEqual(xm("SYNC LEAD"), (1, 1))    # 64
        self.assertEqual(xm("RES BELL"), (0, 1))     # 96
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["XMOD_AM"].param, "OSC_RING")

    # VCF FREQ puts the resonant peak where PG-8X 2.0.13's is. Its peak at VCF RES 127, noise in,
    # C4, no key follow, as a MIDI note (filter sweep, 2026-11-11). The engine's peak at resonance
    # 935 (RES 127) sits ENGINE_PEAK_UNDER semitones under its cutoff, the same up the range
    # (test_filter.c, resonance_peak_keeps_its_place_up_the_range). The peak, not the asymptote:
    # PG-8X's knee is sharper than the engine's, so the same 24 dB/oct asymptote reads about a
    # semitone lower on the engine (match.py --param VCF_FREQ judges that one).
    PG8X_PEAK_NOTE = {48: 40.73, 64: 61.22, 80: 81.84, 96: 102.43}
    ENGINE_PEAK_UNDER = 1.96

    def test_cutoff_puts_the_resonant_peak_on_pg8x(self):
        for v, note in self.PG8X_PEAK_NOTE.items():
            got = jx8p.cutoff_cents(v) / 100 - self.ENGINE_PEAK_UNDER
            self.assertLess(abs(got - note), 0.5, (v, round(got, 2), note))

    def test_key_follow_is_its_knob_steps_in_linear_cents(self):
        # key follow 93: 0.0955 x 93 knob steps an octave, at 115.03 linear cents each (#253)
        self.assertEqual(patch("PSYCHMELLO")["FILTER_KEY_TRACK_PERMILLE"], 851)
        self.assertEqual(jx8p.key_track_permille(127), 1163)

    # VCF RES follows PG-8X 2.0.13's peak heights (VCF FREQ 64, noise in): +4 dB at 64, +8 at 80,
    # +16 at 96, +24 at 112, +31 at 127 (#98), including PG-8X's hump at 32 (+6.5 dB, more than 56)
    def test_resonance_follows_pg8x_peak_heights(self):
        r = jx8p.resonance_permille
        self.assertEqual([r(v) for v in (0, 64, 80, 96, 112, 127)], [0, 400, 575, 795, 900, 935])
        self.assertGreater(r(32), r(56))
        self.assertEqual(patch("PSYCHMELLO")["FILTER_RESONANCE_PERMILLE"], 928)     # resonance 122
        self.assertEqual(patch("SOUNDTRACK")["FILTER_RESONANCE_PERMILLE"], 0)

    # HPF as PG-8X 2.0.13 plays it (2026-11-10 probe, docs/patches.md): 0 is a bass boost, the
    # engine's step 4 (#93); 1 is flat, step 0; 2 and 3 are the engine's steps 2 and 3 (within
    # about 2 dB). The engine's step 1 (100 Hz) is no JX-8P position.
    def test_hpf_step_per_position(self):
        self.assertEqual([jx8p.hpf_step(v) for v in (0, 32, 64, 96)], [4, 0, 2, 3])
        self.assertEqual([jx8p.hpf_step(v) for v in (31, 63, 95, 127)], [4, 0, 2, 3])

    def test_hpf_positions_are_the_engines_highpass_steps(self):
        self.assertEqual(patch("SOUNDTRACK")["HIGHPASS_STEP"], 4)   # 0: the bass boost
        self.assertEqual(patch("PIANO 1")["HIGHPASS_STEP"], 0)      # 32: flat on PG-8X
        self.assertEqual(patch("WINDCHIMES")["HIGHPASS_STEP"], 2)   # 64

    # VCA mode ENV-2: ENV-2 is the amp envelope. Decay and release are cubic,
    # 2..10000 ms.
    def test_env2_is_the_amp_envelope(self):
        e = patch("SOUNDTRACK")                 # ENV-2: 80, 109, 57, 77
        self.assertEqual(e["AMP_ATTACK_MS"], 2107)   # attack_ms(80)
        self.assertEqual(e["AMP_DECAY_MS"], 8410)   # tau (decay_ms)
        self.assertEqual(e["AMP_SUSTAIN_PERMILLE"], 449)
        self.assertEqual(e["AMP_RELEASE_MS"], 1161)   # tau
        self.assertEqual(e["AMP_GATE"], 0)

    # Attack as PG-8X 2.0.13 plays it, measured 2026-12-02 in the linear domain (ENV1 to DCO pitch, a fixed
    # note-on): an RC charge toward 1.28 x the peak (engine/env.c), so from 0 it is at half the peak at 0.326 of
    # the attack time and at 0.9 at 0.799. PG-8X's times from 0 (s): bytes 48..124 on C5 (20 ms frames), 32..40
    # on C8 (1.5 ms frames). Within 1.5 % from 56 up; 48 (PG-8X's curve there is 1.26 x, its t50 1.7 % early) and
    # 32..40 within 5 %
    PG8X_ATTACK_T50_T90_S = {56: (0.1542, 0.3804), 64: (0.2539, 0.6243),
                             72: (0.4175, 1.025), 80: (0.6865, 1.683), 88: (1.127, 2.765), 96: (1.853, 4.54),
                             104: (3.046, 7.457), 112: (5.003, 12.25), 120: (8.218, 20.12), 124: (10.53, 25.79),
                             127: (12.69, 31.06)}
    PG8X_ATTACK_T50_T90_SHORT_S = {32: (0.03523, 0.08558), 36: (0.0452, 0.1105), 40: (0.05559, 0.1406),
                                   48: (0.09354, 0.232)}
    # 12..28 leave the 1.28 curve (t90 / t50 2.48..2.74): their time to the peak, each from its own RC fit (ms)
    PG8X_ATTACK_PEAK_MS_LOW = {12: 12.11, 16: 32.26, 20: 53.33, 24: 74.11, 28: 95.29}
    ATTACK_K = 1.28

    def attack_t(self, v, share, from_level=0.0):
        """the curve's time (s) from from_level to share of the way to the peak, at attack_ms(v)"""
        k = self.ATTACK_K
        tau = jx8p.attack_ms(v) / 1000 / math.log(k / (k - 1))
        return tau * math.log((k - from_level) / (k - from_level - share * (1 - from_level)))

    def test_attack_follows_pg8x_measured_times(self):
        self.assertEqual(jx8p.attack_ms(0), 1)                    # at least 1 ms: a ramp, not a click
        self.assertEqual(jx8p.attack_ms(0), patch("E. BASS")["AMP_ATTACK_MS"])   # ENV-2 ATTACK 0
        for table, tol in ((self.PG8X_ATTACK_T50_T90_S, 0.015), (self.PG8X_ATTACK_T50_T90_SHORT_S, 0.05)):
            for v, (t50, t90) in table.items():
                self.assertLess(abs(self.attack_t(v, 0.5) / t50 - 1), tol, (v, self.attack_t(v, 0.5), t50))
                self.assertLess(abs(self.attack_t(v, 0.9) / t90 - 1), tol, (v, self.attack_t(v, 0.9), t90))
        for v, ms in self.PG8X_ATTACK_PEAK_MS_LOW.items():
            self.assertLess(abs(jx8p.attack_ms(v) / ms - 1), 0.15, (v, jx8p.attack_ms(v), ms))
        # the whole range is PG-8X's, to its 127 (38.84 s: past int16's 32767 ms, so the attack is carried as an
        # unsigned 16-bit ms, #437)
        self.assertLess(abs(jx8p.attack_ms(124) / 32260 - 1), 0.015, jx8p.attack_ms(124))
        self.assertLess(abs(jx8p.attack_ms(127) / 38840 - 1), 0.015, jx8p.attack_ms(127))
        times = [jx8p.attack_ms(v) for v in range(128)]
        self.assertEqual(times, sorted(times))
        self.assertLessEqual(times[127], 65535)

    # A retake of a releasing voice runs the same curve on from its level: PG-8X at byte 80 from 0.697 reached half
    # the way left in 0.4223 s and 0.9 of it in 0.8786 s
    def test_attack_retake_follows_pg8x(self):
        self.assertLess(abs(self.attack_t(80, 0.5, 0.697) / 0.4223 - 1), 0.02)
        self.assertLess(abs(self.attack_t(80, 0.9, 0.697) / 0.8786 - 1), 0.02)

    # ENV DECAY and RELEASE as PG-8X 2.0.13 plays them: exponential, the engine's time the time constant
    # tau. Measured 2026-12-02 in the linear domain: ENV1 to DCO-1 pitch (a saw alone, VCF open, DCO1 ENV 64),
    # f0 per 30 ms frame from a fixed note-on, a log-linear fit of the offset over 2..95 % of full, one note
    # per render off the control cadence. ENV2 reads the same, and so do releases from gate-off. The older
    # figures (t_20dB / ln 10 of the VCA, 2026-11-10) read 3..6 % short
    PG8X_DECAY_TAU_MS = {16: 23.7, 17: 29.3, 18: 32.2, 19: 34.1, 20: 36.1, 21: 38.2, 22: 40.5, 23: 43.0,
                         24: 45.5, 32: 73.1, 40: 118.5, 48: 193.5, 56: 321.1, 64: 517.8, 72: 856.1, 80: 1390.5,
                         88: 2289.2, 96: 3755.7, 104: 6165.8, 112: 10124.3, 120: 16631.6, 124: 21319.9,
                         127: 25663.9}
    PG8X_RELEASE_TAU_MS = {16: 23.5, 40: 118.5, 64: 517.7, 88: 2288.6, 112: 10124.8, 127: 25680.2}
    TAU_TOLERANCE = 0.015   # or 1 ms, the table's step, where that is more

    # Bytes below 16, sample-accurate (2026-11-11: a C7, |analytic signal|, t_20dB after the peak or
    # note-off / ln 10). PG-8X steps in pairs there; its decay floors near 4 ms, its release does not
    PG8X_LOW_DECAY_TAU_MS = {0: 4.1, 2: 4.1, 4: 4.1, 6: 3.7, 8: 3.5, 10: 4.9, 12: 6.8, 14: 12.0}
    PG8X_LOW_RELEASE_TAU_MS = {0: 0.8, 2: 1.2, 4: 2.4, 6: 2.6, 8: 4.5, 10: 4.9, 12: 8.9, 14: 13.1}

    def test_short_decay_and_release_follow_pg8x_below_16(self):
        for table, f in ((self.PG8X_LOW_DECAY_TAU_MS, jx8p.decay_ms), (self.PG8X_LOW_RELEASE_TAU_MS, jx8p.release_ms)):
            for v, ms in table.items():
                for b in (v, v + 1):                       # PG-8X steps in pairs
                    self.assertLessEqual(abs(f(b) - ms), max(1, 0.15 * ms), (f.__name__, b, f(b), ms))
        e = patch("SOUNDTRACK")                            # ENV-2 release 77: the long curve
        self.assertEqual(e["AMP_RELEASE_MS"], jx8p.release_ms(77))
        times = [jx8p.release_ms(v) for v in range(128)]
        self.assertEqual(times, sorted(times))

    def test_decay_and_release_are_pg8x_time_constants(self):
        for table, f in ((self.PG8X_DECAY_TAU_MS, jx8p.decay_ms), (self.PG8X_RELEASE_TAU_MS, jx8p.release_ms)):
            for v, ms in table.items():
                self.assertLessEqual(abs(f(v) - ms), max(1, self.TAU_TOLERANCE * ms), (f.__name__, v, f(v), ms))
        e = patch("SOUNDTRACK")                 # ENV-2: decay 109, release 77
        self.assertEqual((e["AMP_DECAY_MS"], e["AMP_RELEASE_MS"]), (jx8p.decay_ms(109), jx8p.release_ms(77)))
        times = [jx8p.decay_ms(v) for v in range(128)]
        self.assertEqual(times, sorted(times))
        self.assertLessEqual(times[127], 32000)

    # VCA mode GATE (#63) is the engine's amp_gate: the VCA follows the key, and the amp settings
    # carry ENV-2's times all the same, which run envelope 2 for whatever names it (E. BASS's VCF)
    def test_gate_mode_is_the_engines_gate_and_env2_still_runs(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["AMP_GATE"].param, "AMP_GATE")
        t = next(t for t in factory() if t.name == "E. BASS")    # VCA mode 0
        e = jx8p.to_engine(t)
        self.assertEqual(e["AMP_GATE"], 1)
        self.assertEqual((e["AMP_ATTACK_MS"], e["AMP_DECAY_MS"], e["AMP_SUSTAIN_PERMILLE"],
                          e["AMP_RELEASE_MS"]), jx8p.env(t.params, jx8p.ENV2))

    # The engine's cutoff as it plays it (engine/filter.c, #253): its sources add in linear cents, then
    # bend once onto cutoff_cents's curve. curve() and linear() are fm_filter_voice_cents's curve and
    # fm_filter_linear_cents, in floating point, from tools/cutoff_curve.py's coefficients (#344).
    CURVE_A = float(cutoff_curve.A2) / float(cutoff_curve.A1) ** 2
    CURVE_ZERO = cutoff_curve.zero()

    @classmethod
    def curve(cls, u):
        d = u - cls.CURVE_ZERO
        return u + cls.CURVE_A * d * d if d > 0 else u

    @classmethod
    def linear(cls, cents):
        y = cents - cls.CURVE_ZERO
        return cls.CURVE_ZERO + ((1 + 4 * cls.CURVE_A * y) ** 0.5 - 1) / (2 * cls.CURVE_A) if y > 0 else cents

    @classmethod
    def cutoff_at(cls, e, note, env_cents=0):
        return cls.curve(cls.linear(e["FILTER_CUTOFF_CENTS"]) + e["FILTER_KEY_TRACK_PERMILLE"] * (note - 60) / 10
                         + env_cents)

    # VCF KEY as PG-8X plays it (#95, #253): it pivots at C2 (note 36) and adds 0.0955 knob steps an
    # octave per KEY unit to VCF FREQ, on the curve. The engine pivots at C4, so the cutoff setting is the
    # curve at FREQ plus the key's steps from C2 to C4. Every note then gets the curve at FREQ plus its own
    # steps: about 1.29 octaves an octave at KEY 127 in the curve's middle, as match.py measured.
    def test_vcf_key_pivots_at_c2_and_adds_knob_steps(self):
        d = bytearray(next(t.params for t in factory() if t.name == "SOUNDTRACK"))
        d[jx8p.VCF_KEY] = 127
        e = jx8p.to_engine(jx8p.Tone("KEY 127", bytes(d)))
        f, k = d[jx8p.VCF_FREQ], jx8p.key_steps(127)
        for note, octaves in ((36, 0), (60, 2), (84, 4)):
            want = cutoff_curve.cents(f + octaves * k)
            self.assertLess(abs(self.cutoff_at(e, note) - want), 5, note)
        self.assertLess(abs((self.cutoff_at(e, 60) - self.cutoff_at(e, 36)) / 2400 - 1.29), 0.05)

    # VCF ENV depth as PG-8X 2.0.13 plays it (match.py --param VCF_ENV, 2026-11-10): the cutoff's
    # rise at the envelope's peak, in semitones, about 1.25 a step
    PG8X_ENV_SHIFT = {8: 9.86, 16: 19.90, 24: 29.99, 32: 40.28, 40: 51.28, 48: 62.24}

    # (from VCF FREQ 56, the probe's base). The engine adds the depth in linear cents on that base and
    # bends the sum onto the curve (#253), so its rise there:
    def test_filter_env_depth_follows_pg8x(self):
        base = jx8p.cutoff_cents(56)
        for v, st in self.PG8X_ENV_SHIFT.items():
            got = (self.curve(self.linear(base) + jx8p.filter_env_cents(v)) - base) / 100
            self.assertLess(abs(got / st - 1), 0.05, (v, got, st))

    # VCF ENV MODE picks the envelope (ENV-1 or ENV-2) and its polarity: the cutoff follows the
    # engine envelope running it (below), the amount takes its sign.
    def test_vcf_env_mode_picks_the_filter_envelope_and_its_sign(self):
        e = patch("SOUNDTRACK")                 # ENV-1 normal; depth 60; ENV-1 127, 83, 54, 91
        self.assertEqual(e["FILTER_ENV_SOURCE"], 0)
        self.assertEqual(e["FILTER_ENV_AMOUNT_CENTS"], jx8p.filter_env_cents(60))
        self.assertEqual((e["FILTER_ENV_ATTACK_MS"], e["FILTER_ENV_DECAY_MS"],
                          e["FILTER_ENV_SUSTAIN_PERMILLE"]), (38846, 1683, 425))   # attack_ms(127), PG-8X's 38.84 s (#437); decay: tau
        e = patch("VOICES")                     # ENV-1 inverted, depth 5
        self.assertEqual(e["FILTER_ENV_SOURCE"], 0)
        self.assertEqual(e["FILTER_ENV_AMOUNT_CENTS"], -jx8p.filter_env_cents(5))
        e = patch("PIANO 1")                    # ENV-2 normal, VCA on ENV-2: the amp envelope
        self.assertEqual(e["FILTER_ENV_SOURCE"], 1)

    # #59: the cutoff follows the engine envelope that runs the JX-8P one VCF ENV MODE names: the
    # amp envelope (filter_env_source 1) for ENV-2 when the VCA follows ENV-2, else the filter
    # envelope (0). Inverted stays the amount's sign
    def test_vcf_env_mode_sets_the_filter_envelope_source(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["FILTER_ENV_SOURCE"].param, "FILTER_ENV_SOURCE")
        got = {m: patch_with("SOUNDTRACK", VCF_ENV_MODE=m, VCA_MODE=127)["FILTER_ENV_SOURCE"]
               for m in (0, 32, 64, 96)}
        self.assertEqual(got, {0: 1, 32: 1, 64: 0, 96: 0})
        self.assertEqual(patch_with("SOUNDTRACK", VCF_ENV_MODE=32, VCA_MODE=0)["FILTER_ENV_SOURCE"], 1)
        self.assertEqual(patch_with("SOUNDTRACK", VCF_ENV_MODE=0, VCA_MODE=127)["FILTER_ENV_AMOUNT_CENTS"],
                         -jx8p.filter_env_cents(60))

    # #60: ENV KEY is a 4-position switch: PG-8X 2.0.13 shortens every time by a share of an octave an
    # octave above C2, the same at every note (an exponential per octave), decay byte, envelope, decay and
    # release. Measured 2026-12-02 (ENV1 and ENV2 to DCO pitch, and ENV2 on the VCA; C2, C4, G4, C6, C7;
    # decay 48, 80, 112 and release 80): per mille an octave per position, not a multiple of one step.
    # The amp settings take ENV-2's (on GATE too: they run envelope 2 apart from the gate, #63); the
    # filter envelope ENV-1's
    PG8X_KEY_FOLLOW_PERMILLE = {0: 0, 32: 276, 64: 549, 96: 808}
    def test_env_key_switch_is_each_envelopes_key_follow(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["AMP_KEY_FOLLOW_PERMILLE"].param, "AMP_KEY_FOLLOW")
        self.assertEqual(fields["FILTER_ENV_KEY_FOLLOW_PERMILLE"].param, "FILTER_ENV_KEY_FOLLOW")
        got = {v: patch_with("SOUNDTRACK", ENV2_KEY=v, ENV1_KEY=127 - v, VCA_MODE=127)
               for v in (0, 32, 64, 96)}
        for v, e in got.items():
            for got_pm, pg in ((e["AMP_KEY_FOLLOW_PERMILLE"], self.PG8X_KEY_FOLLOW_PERMILLE[v]),
                               (e["FILTER_ENV_KEY_FOLLOW_PERMILLE"], self.PG8X_KEY_FOLLOW_PERMILLE[96 - v])):
                self.assertLessEqual(abs(got_pm - pg), 0.015 * pg, (v, got_pm, pg))
        gate = patch_with("SOUNDTRACK", ENV2_KEY=96, ENV1_KEY=0, VCA_MODE=0, VCF_ENV_MODE=32)
        self.assertEqual(gate["AMP_KEY_FOLLOW_PERMILLE"], jx8p.key_follow_permille(96))   # envelope 2, apart (#63)
        self.assertEqual(gate["FILTER_ENV_KEY_FOLLOW_PERMILLE"], 0)    # envelope 1 runs ENV-1

    # VCA DYNAMICS and MIX DYNAMICS are the engine's DYNAMICS positions (engine/dyna.c, PG-8X 2.0.13's
    # curve): the VCA's level, and the MIX ENV depth, times the share at the velocity
    def test_vca_and_mix_dynamics_are_dynamics_positions(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["AMP_DYNA"].param, "AMP_DYNA")
        self.assertEqual(fields["OSC_MIX_ENV_DYNA"].param, "OSC_MIX_ENV_DYNA")
        got = {v: patch_with("SOUNDTRACK", VCA_DYNA=v, MIX_DYNA=96 - v) for v in (0, 32, 64, 96)}
        self.assertEqual({v: e["AMP_DYNA"] for v, e in got.items()}, {0: 0, 32: 1, 64: 2, 96: 3})
        self.assertEqual({v: e["OSC_MIX_ENV_DYNA"] for v, e in got.items()}, {0: 3, 32: 2, 64: 1, 96: 0})

    # LFO: random, square, triangle (2 positions); rate as PG-8X (below); delay linear to 1 s (below);
    # depth to pitch linear to 599 cents (below), one per oscillator
    def test_lfo_shape_rate_delay_and_vibrato_depth(self):
        e = patch("SOUNDTRACK")                 # triangle, delay 78, rate 103, depths 0
        self.assertEqual((e["LFO_WAVE"], e["LFO_RATE_CENTIHZ"], e["LFO_DELAY_MS"]), (0, 585, 614))
        self.assertEqual(e["LFO_PITCH_CENTS"], 0)
        self.assertEqual(patch("CLAV")["LFO_WAVE"], 3)          # 0: random (engine FM_LFO_RANDOM)
        self.assertEqual(patch("ORGAN 2")["LFO_WAVE"], 2)       # 32: square
        self.assertEqual(patch("BUBBLES")["LFO_PITCH_CENTS"], 599)
        e = patch("CELLO SECT")                 # DCO-1 2 (a trace), DCO-2 34: mostly DCO-2 wobbles
        self.assertEqual((e["LFO_PITCH_CENTS"], e["LFO_PITCH_OSC2_CENTS"]), (9, 160))

    # LFO DELAY as PG-8X 2.0.13 plays it (#384): it holds the LFO at zero for b/127 of a second, then the
    # engine fades it in over twice that (engine/engine.c). Measured, t50 and t90 of the depth after the
    # note: byte 64 0.98 / 1.43 s, byte 127 2.00 / 2.79 s, against 2H / 2.8H = 1.01 / 1.41 and 2.00 / 2.80
    def test_lfo_delay_is_linear_to_one_second_as_pg8x_plays_it(self):
        delay = {b: patch_with("SOUNDTRACK", LFO_DELAY=b)["LFO_DELAY_MS"] for b in (0, 64, 76, 127)}
        self.assertEqual(delay, {0: 0, 64: 504, 76: 598, 127: 1000})

    # DCO-1 LFO as PG-8X 2.0.13 plays it: linear, 4.72 cents of peak per step (127 = 599 cents; #330: the
    # 2..98 % depth read 4.5 a step, but that reads a triangle's peak 0.95 low on both synths, and ours with
    # 4.5 read 0.952 of PG-8X's on the same measure, at bytes 32, 64 and 127)
    def test_vibrato_depth_is_linear_as_pg8x_plays_it(self):
        depth = {b: patch_with("SOUNDTRACK", DCO1_LFO=b)["LFO_PITCH_CENTS"] for b in (0, 16, 64, 127)}
        self.assertEqual(depth, {0: 0, 16: 76, 64: 302, 127: 599})
        lo, hi = jx8p.engine_ranges()["LFO_PITCH_CENTS"]
        self.assertTrue(lo <= 0 and 599 <= hi, (lo, hi))

    # DCO-2 LFO the same (PG-8X 2.0.13: 4.72 cents of peak a step, 599 at 127, #330), on osc 2 alone
    def test_dco2_vibrato_depth_is_linear_on_osc2(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["LFO_PITCH_OSC2_CENTS"].param, "LFO_PITCH_OSC2_CENTS")
        depth = {b: patch_with("SOUNDTRACK", DCO1_LFO=0, DCO2_LFO=b)["LFO_PITCH_OSC2_CENTS"]
                 for b in (0, 16, 64, 127)}
        self.assertEqual(depth, {0: 0, 16: 76, 64: 302, 127: 599})

    # LFO RATE as PG-8X 2.0.13 plays it: 0.537 Hz at 64, x 2.664 every 16 steps, from 32 up
    # (0.076 Hz at 32, 25.4 Hz at 127)
    def test_lfo_rate_follows_pg8x_from_32_up(self):
        rate = {b: patch_with("SOUNDTRACK", LFO_RATE=b)["LFO_RATE_CENTIHZ"] for b in (32, 64, 96, 127)}
        self.assertEqual(rate, {32: 8, 64: 54, 96: 381, 127: 2544})

    # below 32 too: PG-8X 2.0.13 measured flip to flip on a square LFO (5 to 7 flips each, 2026-12-02) plays
    # 1.072 centi-Hz at 0, 1.730 at 8, 2.847 at 16, 4.645 at 24 and 7.569 at 32, the same curve with no floor.
    # The engine takes whole centi-Hz, so each is the nearest
    def test_lfo_rate_below_32_follows_pg8x_down_to_0(self):
        rate = {b: patch_with("SOUNDTRACK", LFO_RATE=b)["LFO_RATE_CENTIHZ"] for b in (0, 8, 16, 24, 32)}
        self.assertEqual(rate, {0: 1, 8: 2, 16: 3, 24: 5, 32: 8})
        lo, hi = jx8p.engine_ranges()["LFO_RATE_CENTIHZ"]
        self.assertTrue(lo <= 1 and 2544 <= hi, (lo, hi))

    # CHORUS off, 1, 2 -> the engine's off, slow, deep; VCA DYNAMICS off, 1, 2, 3 -> its position
    def test_chorus_and_vca_dynamics(self):
        e = patch("SOUNDTRACK")                 # chorus 32, VCA dynamics 64
        self.assertEqual((e["CHORUS_MODE"], e["AMP_DYNA"]), (1, 2))
        e = patch("PIANO 2")                    # chorus 0, VCA dynamics 96
        self.assertEqual((e["CHORUS_MODE"], e["AMP_DYNA"]), (0, 3))

    # DCO-1 and DCO-2 ENV as PG-8X 2.0.13 plays them (#58): at full envelope 24.8 cents a step
    # less 13 from byte 2 (3137 at 127), byte 1 its own 5 (#328), 0 at 0; each moving its own
    # oscillator, signed by DCO ENV MODE
    def test_dco_env_depth_is_linear_as_pg8x_plays_it(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        for n in (1, 2):
            self.assertEqual(fields["PITCH_ENV_OSC%d_CENTS" % n].param, "PITCH_ENV_OSC%d_CENTS" % n)
        for b, want in ((0, 0), (1, 5), (2, 37), (64, 1574), (127, 3137)):
            e = patch_with("SOUNDTRACK", DCO1_ENV=b, DCO2_ENV=0, DCO_ENV_MODE=96)
            self.assertEqual((e["PITCH_ENV_OSC1_CENTS"], e["PITCH_ENV_OSC2_CENTS"]), (want, 0))
            e = patch_with("SOUNDTRACK", DCO1_ENV=0, DCO2_ENV=b, DCO_ENV_MODE=64)
            self.assertEqual((e["PITCH_ENV_OSC1_CENTS"], e["PITCH_ENV_OSC2_CENTS"]), (0, -want))
        lo, hi = jx8p.engine_ranges()["PITCH_ENV_OSC1_CENTS"]
        self.assertTrue(lo <= -3137 and 3137 <= hi, (lo, hi))

    # DCO ENV against PG-8X 2.0.13 (#328: one DCO, the envelope at full, C3, SELFNOISE 0; DCO-1 in
    # ENV MODE 96, cents). Byte 1 plays 4.72, not the line's 11.8; from byte 2 the line is within 1.5
    def test_dco_env_depth_is_pg8xs_from_byte_1(self):
        pg = {1: 4.72, 2: 36.94, 3: 61.81, 4: 87.03, 8: 185.88, 16: 384.55, 32: 780.64, 64: 1574.27,
              127: 3136.79}
        for b, cents in pg.items():
            tol = 0.5 if b == 1 else 1.5
            e = patch_with("SOUNDTRACK", DCO1_ENV=b, DCO2_ENV=0, DCO_ENV_MODE=96)
            self.assertLessEqual(abs(e["PITCH_ENV_OSC1_CENTS"] - cents), tol, (b, e["PITCH_ENV_OSC1_CENTS"]))
            e = patch_with("SOUNDTRACK", DCO1_ENV=0, DCO2_ENV=b, DCO_ENV_MODE=64)    # inverted, DCO-2
            self.assertLessEqual(abs(e["PITCH_ENV_OSC2_CENTS"] + cents), tol, (b, e["PITCH_ENV_OSC2_CENTS"]))

    # DCO ENV MODE: 0 ENV-2 inverted, 32 ENV-2, 64 ENV-1 inverted, 96 ENV-1 (inverted the exact
    # mirror). Like MIX ENV it follows the engine envelope that runs the JX-8P one it names: amp
    # for ENV-2 when the VCA follows ENV-2, else filter
    def test_dco_env_mode_sets_the_source_and_the_sign(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["PITCH_ENV_SOURCE"].param, "PITCH_ENV_SOURCE")
        got = {}
        for mode in (0, 32, 64, 96):
            e = patch_with("SOUNDTRACK", DCO1_ENV=64, DCO_ENV_MODE=mode, VCA_MODE=127)
            got[mode] = (e["PITCH_ENV_SOURCE"], e["PITCH_ENV_OSC1_CENTS"])
        self.assertEqual(got, {0: (1, -1574), 32: (1, 1574), 64: (0, -1574), 96: (0, 1574)})
        e = patch_with("SOUNDTRACK", DCO1_ENV=64, DCO_ENV_MODE=32, VCA_MODE=0)    # VCA on GATE
        self.assertEqual(e["PITCH_ENV_SOURCE"], 1)                  # envelope 2 runs apart (#63)

    # DCO DYNAMICS off, 1, 2, 3 -> the engine's pitch_env_dyna position, which scales the depth
    # by the curve PG-8X shares across its DYNAMICS (engine/dyna.c)
    def test_dco_dynamics_is_the_dyna_position(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["PITCH_ENV_DYNA"].param, "PITCH_ENV_DYNA")
        got = {b: patch_with("SOUNDTRACK", DCO_DYNA=b)["PITCH_ENV_DYNA"] for b in (0, 32, 64, 96, 127)}
        self.assertEqual(got, {0: 0, 32: 1, 64: 2, 96: 3, 127: 3})

    # VCF DYNAMICS off, 1, 2, 3 -> the engine's filter_env_dyna position: the same shared curve
    # (engine/dyna.c) on the filter envelope's cutoff depth (#8)
    def test_vcf_dynamics_is_the_dyna_position(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["FILTER_ENV_DYNA"].param, "FILTER_ENV_DYNA")
        got = {b: patch_with("SOUNDTRACK", VCF_DYNA=b)["FILTER_ENV_DYNA"] for b in (0, 32, 64, 96, 127)}
        self.assertEqual(got, {0: 0, 32: 1, 64: 2, 96: 3, 127: 3})

    # PG-8X 2.0.13 glides its levels, filter and LFO depths to a new value (#146): every tone has it
    def test_every_tone_glides_its_settings_as_pg8x(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["SETTING_GLIDE"].param, "SETTING_GLIDE")
        self.assertEqual({jx8p.to_engine(t)["SETTING_GLIDE"] for t in factory()}, {1})

    # The pitch envelope (#58) on factory tones: DCO-1 and DCO-2 ENV depth (above), the mode and
    # DCO DYNAMICS
    def test_pitch_envelope_is_kept_for_later(self):
        e = patch("T O M S")                    # DCO-1 ENV 51, ENV-2 normal
        self.assertEqual((e["PITCH_ENV_OSC1_CENTS"], e["PITCH_ENV_OSC2_CENTS"]), (1252, 0))
        self.assertEqual(e["PITCH_ENV_SOURCE"], 1)            # the amp envelope (VCA on ENV-2)
        e = patch("BUBBLES")                    # both 127, ENV-1 inverted
        self.assertEqual((e["PITCH_ENV_OSC1_CENTS"], e["PITCH_ENV_OSC2_CENTS"]), (-3137, -3137))
        self.assertEqual(e["PITCH_ENV_SOURCE"], 0)
        self.assertEqual(patch("PIANO 3")["PITCH_ENV_DYNA"], 3)             # DCO DYNAMICS 96

    # MIX ENV (#33): PG-8X 2.0.13 adds depth x envelope to DCO-2's level byte, clamped to 0..127
    # (measured, #102), so osc_mix_env is the depth over 127, added to osc2's level; inverted, taken
    # away. It follows the engine envelope that runs the JX-8P one it names: amp for ENV-2 when the
    # VCA follows ENV-2, else filter
    def test_mix_env_adds_to_dco2_level(self):
        fields = {f.name: f for f in jx8p.FIELDS}
        self.assertEqual(fields["OSC_MIX_ENV_PERMILLE"].param, "OSC_MIX_ENV")
        self.assertEqual(fields["OSC_MIX_ENV_SOURCE"].param, "OSC_MIX_ENV_SOURCE")
        e = patch("SOUNDTRACK")                 # 109 and 109, MIX ENV 58, ENV-2 normal
        self.assertEqual((e["OSC2_LEVEL_PERMILLE"], e["OSC_MIX_ENV_PERMILLE"]), (858, 457))
        self.assertEqual(e["OSC_MIX_ENV_SOURCE"], 1)
        e = patch("PIANO 1")                    # 90 and 85, MIX ENV 127, ENV-1 normal
        self.assertEqual((e["OSC2_LEVEL_PERMILLE"], e["OSC_MIX_ENV_PERMILLE"]), (669, 1000))
        self.assertEqual(e["OSC_MIX_ENV_SOURCE"], 0)
        e = patch("VOICES")                     # 123 and 127, MIX ENV 71, ENV-1 inverted
        self.assertEqual((e["OSC2_LEVEL_PERMILLE"], e["OSC_MIX_ENV_PERMILLE"]), (1000, -559))
        self.assertEqual(patch("ORGAN 2")["OSC_MIX_ENV_SOURCE"], 0)         # ENV-1 (MIX ENV MODE 96)

    # MIX ENV MODE names ENV-1 but VCF ENV MODE names ENV-2 (PIANO 1, PIANO 3, TIMBALES, WINDCHIMES,
    # E. BASS, SOFT BRASS, CHURCHBELL): the mix follows the filter envelope, which runs ENV-1's
    # times (#59), and the cutoff envelope 2 (with the VCA on GATE, E. BASS, it runs apart: #63).
    def test_mix_env_on_env1_while_the_filter_runs_env2_takes_the_filter_envelope(self):
        e = patch("PIANO 1")                    # MIX ENV MODE ENV-1, VCF ENV MODE ENV-2
        self.assertEqual(e["OSC_MIX_ENV_SOURCE"], 0)
        self.assertEqual(e["FILTER_ENV_SOURCE"], 1)

    # After #59 the engine's envelope 1 (the filter envelope) runs ENV-1's own times, so PIANO 1's
    # MIX ENV (ENV-1, while its VCF names ENV-2 and follows the amp envelope) gets its real
    # envelope. With the VCA on GATE too: envelope 2 then runs apart from the VCA (#63), so
    # envelope 1 keeps ENV-1's times and a VCF on ENV-2 follows envelope 2 (E. BASS)
    def test_envelope_1_runs_env1s_own_times(self):
        def times(e):
            return tuple(e["FILTER_ENV_%s" % k] for k in ("ATTACK_MS", "DECAY_MS", "SUSTAIN_PERMILLE",
                                                         "RELEASE_MS"))
        for name in ("PIANO 1", "STAB BRASS"):
            t = next(t for t in factory() if t.name == name)
            e = jx8p.to_engine(t)
            self.assertEqual(times(e), jx8p.env(t.params, jx8p.ENV1), name)
        e = patch("PIANO 1")
        self.assertEqual((e["OSC_MIX_ENV_SOURCE"], e["FILTER_ENV_SOURCE"]), (0, 1))
        t = next(t for t in factory() if t.name == "E. BASS")    # VCA on GATE, VCF ENV-2
        e = jx8p.to_engine(t)
        self.assertEqual(times(e), jx8p.env(t.params, jx8p.ENV1))
        self.assertEqual(e["FILTER_ENV_SOURCE"], 1)

    # DCO-1 at 0 is osc1 off: only DCO-2 sounds, at its level plus MIX ENV, so with the envelope
    # at rest and DCO-2's byte 0 the tone is silent, as on PG-8X
    def test_with_dco1_off_osc1_is_silent_and_dco2_keeps_its_envelope(self):
        for name in ("TIMBALES", "MUSIC BOX", "WINDCHIMES", "SYNC LEAD"):
            e = patch(name)                     # DCO-1 0, MIX ENV 127
            self.assertEqual(e["OSC1_LEVEL_PERMILLE"], 0, name)
            self.assertEqual(abs(e["OSC_MIX_ENV_PERMILLE"]), 1000, name)

    # VCF LFO (#172): the LFO at full moves the cutoff 43 cents a step each way. PG-8X 2.0.13's swing is
    # 1.16 times 37 cents a step's (the match harness on 25ff44a, FREQ 64 and 80, bytes 16..64: 1.160,
    # sd 0.017), where VCF ENV already matches within about 1 % (so the cutoff curve isn't it)
    def test_vcf_lfo_moves_the_cutoff_43_cents_a_step(self):
        depth = {b: patch_with("SOUNDTRACK", VCF_LFO=b)["LFO_CUTOFF_CENTS"] for b in (0, 16, 24, 127)}
        self.assertEqual(depth, {0: 0, 16: 688, 24: 1032, 127: 5461})


class RangeTest(unittest.TestCase):
    # the ranges of the fields the engine has come from engine/params.c, not copies of it
    def test_engine_ranges_are_read_from_params_c(self):
        ranges = jx8p.engine_ranges()
        self.assertEqual(ranges["OSC1_WAVE"], (0, 4))                       # FM_WAVE_COUNT - 1
        self.assertEqual(ranges["FILTER_CUTOFF_CENTS"], (0, 14400))         # FM_FILTER_OPEN_CENTS
        self.assertEqual(ranges["HIGHPASS_STEP"], (0, 4))                     # FM_FILTER_HIGHPASS_STEPS - 1
        self.assertEqual(ranges["OSC_MIX_ENV"], (-1000, 1000))
        for f in jx8p.FIELDS:
            if f.param:
                self.assertEqual((f.lo, f.hi), ranges[f.param], f.name)

    # every tone sets every field, in the field's range (the engine's range from engine/params.c
    # for the fields it has)
    def test_every_field_of_every_tone_is_in_range(self):
        names = [f.name for f in jx8p.FIELDS]
        for t in factory():
            e = jx8p.to_engine(t)
            self.assertEqual(sorted(e), sorted(names), t.name)
            for f in jx8p.FIELDS:
                self.assertTrue(f.lo <= e[f.name] <= f.hi, (t.name, f.name, e[f.name]))
                if f.name in jx8p.ATTACK_FIELDS:    # unsigned 16-bit ms in the table (#437)
                    self.assertTrue(0 <= e[f.name] <= 65535)
                else:
                    self.assertTrue(-32768 <= e[f.name] <= 32767)    # int16_t in the table


class TableTest(unittest.TestCase):
    # the generated C table reads back as the same names and values
    def test_the_c_table_round_trips(self):
        tones = factory()
        back = jx8p.read_c(jx8p.emit_c(tones))
        self.assertEqual(len(back), 32)
        for t, (name, values) in zip(tones, back):
            self.assertEqual(name, t.name)
            self.assertEqual(values, jx8p.to_engine(t))

    # firmware/patch_fields.h's patch_field enum (generated) lists the converter's fields, in order
    def test_the_header_lists_every_field(self):
        with open(os.path.join(ROOT, "firmware", "patch_fields.h")) as f:
            text = f.read()
        body = text[text.index("typedef enum {"):text.index("} patch_field;")]
        names = re.findall(r"^\s*PATCH_(\w+),", body, re.M)
        self.assertEqual(names, [f.name for f in jx8p.FIELDS] + ["FIELD_COUNT"])

    # a dump the converter refuses leaves the output as it was (generated first, then written)
    def test_a_bad_dump_leaves_the_output_untouched(self):
        with tempfile.TemporaryDirectory() as d:
            bad, out = os.path.join(d, "bad.syx"), os.path.join(d, "patches.c")
            with open(bad, "wb") as f:
                f.write(b"")                    # no tones
            with open(out, "w") as f:
                f.write("before")
            with self.assertRaises(ValueError):
                jx8p.main(["jx8p.py", bad, out])
            with open(out) as f:
                self.assertEqual(f.read(), "before")

    # firmware/patches.c is checked in: it must be what the converter makes from the dump now
    def test_the_checked_in_table_is_up_to_date(self):
        with open(os.path.join(ROOT, "firmware", "patches.c")) as f:
            self.assertEqual(f.read(), jx8p.generate(SYX),
                             "firmware/patches.c is stale: run python3 tools/jx8p.py")


if __name__ == "__main__":
    unittest.main()
