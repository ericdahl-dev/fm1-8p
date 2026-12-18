"""Tests for tools/emu_pattern.py, #468's check of a pattern built with the panel keys on fm1-emu and
played (tools/fm1-build.sh emu-pattern; run by `make check-patches`): synthetic logs and audio, no
emulator. The audio is a model of the run: the keys sounding as the steps are written, then the
pattern's loops at its step spacing, each note gated to half a step."""
import math
import os
import struct
import sys
import tempfile
import unittest
import wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import emu_pattern as ep  # noqa: E402

FS = 44100
OFFSET_MS = 400                         # audio starts this long after the log's clock (the host's boot)
FIRST_KEY, PLAY, STOP = 2000, 6000, 9100    # (tools/fm1-build.sh EMU_PATTERN_*)


def log(overruns=0, ready=True, fault=False):
    lines = ["489 fm1-dock boot"]
    if ready:
        lines.append("665 fm1-8p: ready, voices 00000004")
    if fault:
        lines.append("7000 FAULT: bus error at 0x02201234")
    lines += ["---", "active module 1; render: last 3861 ticks (2.8 %%), worst 51283 (36.8 %%), "
              "%d overruns, 2673 blocks" % overruns]
    return "\n".join(lines) + "\n"


def notes(steps, loops=3, start=PLAY):
    """(start ms on the log's clock, length ms, [Hz]) for each sounding step of the plan `steps`, as the
    sequencer plays it: a note or chord gated to half a step, a tie holding the step before it a step
    longer, a rest nothing."""
    out = []
    for k in range(loops):
        for i, (kind, hz) in enumerate(steps):
            t = start + (k * len(steps) + i) * ep.STEP_MS
            if kind == "tie":
                out[-1] = (out[-1][0], out[-1][1] + ep.STEP_MS, out[-1][2])
            elif kind != "rest":
                out.append((t, ep.STEP_MS // 2, hz))
    return out


def typing():
    """The keys sounding as each step is written (one 150 ms press a step, 400 ms apart)."""
    return [(FIRST_KEY + 400 * i, 150, hz) for i, (kind, hz) in enumerate(ep.PLAN) if kind not in ("rest", "tie")]


def audio(path, ms, sounding):
    """A stereo WAV `ms` long of `sounding` (as notes()), each note a sum of sines with a 2 ms attack
    and a 10 ms release; times on the log's clock."""
    n = FS * ms // 1000
    left = [0.0] * n
    for t0, length, hz in sounding:
        a = (t0 - OFFSET_MS) * FS // 1000
        b = a + (length + 10) * FS // 1000
        for i in range(max(0, a), min(n, b)):
            dt = (i - a) / FS
            env = min(1.0, dt / 0.002) * min(1.0, max(0.0, (b - i) / (0.010 * FS)))
            left[i] += env * sum(math.sin(2 * math.pi * f * ep.SOUNDS_AT * dt) for f in hz) * 6000 / len(hz)
    frames = bytearray()
    for v in left:
        s = max(-32767, min(32767, int(v)))
        frames += struct.pack("<hh", s, s)
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(FS)
        w.writeframes(bytes(frames))


class CheckTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.wav = os.path.join(self.dir.name, "audio.wav")

    def tearDown(self):
        self.dir.cleanup()

    def check(self, sounding, text=None, ms=STOP + 1000):
        audio(self.wav, ms - OFFSET_MS, typing() + sounding)
        return ep.check(text if text is not None else log(), self.wav, FIRST_KEY, PLAY, STOP)

    def test_the_pattern_as_written_passes(self):
        self.assertEqual(self.check(notes(ep.PLAN)), [])

    def test_late_by_a_block_still_passes(self):     # (tolerance: two of fm1-dock's 256-frame blocks)
        self.assertEqual(self.check(notes(ep.PLAN, start=PLAY + 6)), [])

    def test_a_dropped_step_fails(self):
        plan = [("rest", ()) if i == 6 else s for i, s in enumerate(ep.PLAN)]
        bad = self.check(notes(plan))
        self.assertTrue(any("step 7" in b for b in bad), bad)

    def test_a_wrong_order_fails(self):
        plan = list(ep.PLAN)
        plan[0], plan[1] = plan[1], plan[0]
        bad = self.check(notes(plan))
        self.assertTrue(any("step 1" in b and "Hz" in b for b in bad), bad)

    def test_a_retriggered_tie_fails(self):
        plan = [("note", ep.PLAN[4][1]) if s[0] == "tie" else s for s in ep.PLAN]
        bad = self.check(notes(plan))
        self.assertTrue(any("tie" in b for b in bad), bad)

    def test_a_sounding_rest_fails(self):
        plan = [("note", (440.0,)) if s[0] == "rest" else s for s in ep.PLAN]
        bad = self.check(notes(plan))
        self.assertTrue(any("rest" in b for b in bad), bad)

    def test_a_step_with_no_clear_pitch_fails(self):  # (noise at step 1: no plan pitch repeats well)
        import random
        rng = random.Random(468)
        hz = tuple(rng.uniform(700.0, 3000.0) for _ in range(24))
        plan = [("note", hz) if i == 0 else s for i, s in enumerate(ep.PLAN)]
        bad = self.check(notes(plan))
        self.assertTrue(any("step 1" in b and "no pitch" in b for b in bad), bad)

    def test_one_loop_only_fails(self):
        bad = self.check(notes(ep.PLAN, loops=1))
        self.assertTrue(any("loop" in b for b in bad), bad)

    def test_wrong_spacing_fails(self):              # (a tempo off by 4 %: 5 ms a step, 40 ms by step 8)
        sounding = [(PLAY + (t - PLAY) * 104 // 100, n, hz) for t, n, hz in notes(ep.PLAN)]
        self.assertNotEqual(self.check(sounding), [])

    def test_overruns_fault_and_no_start_fail(self):
        good = notes(ep.PLAN)
        self.assertTrue(any("overrun" in b for b in self.check(good, log(overruns=2))))
        self.assertTrue(any("FAULT" in b for b in self.check(good, log(fault=True))))
        self.assertTrue(any("never started" in b for b in self.check(good, log(ready=False))))


class CiGateTest(unittest.TestCase):
    """CI's emu-pattern step gates (#474): it passed in 30 CI runs in a row with 0 overruns after
    #473, so a failure now turns CI red instead of only being reported."""

    def ci(self):
        with open(os.path.join(ROOT, ".github", "workflows", "ci.yml")) as f:
            return f.read()

    def steps(self):
        return self.ci().split("\n      - name: ")

    def index(self, text):
        found = [i for i, s in enumerate(self.steps()) if text in s]
        self.assertEqual(len(found), 1, f"one CI step has {text!r}")
        return found[0]

    def step(self):
        return self.steps()[self.index("tools/fm1-build.sh emu-pattern")]

    def test_a_failure_fails_ci(self):
        self.assertNotIn("continue-on-error", self.step())

    def test_it_is_not_called_report_only(self):
        self.assertNotIn("report only", self.step())

    def test_its_run_decides_the_step(self):
        # the report is written whatever happens; the run's own exit code must still end the step
        self.assertIn('exit "$rc"', self.step())

    def test_a_hung_run_fails_in_minutes(self):
        self.assertIn("timeout-minutes:", self.step())

    def test_the_job_is_not_report_only(self):
        job = self.ci().split("\n  fm1-firmware:\n", 1)[1].split("\n    steps:", 1)[0]
        self.assertNotIn("continue-on-error", job)

    def test_what_it_needs_is_in_gating_steps_before_it(self):
        # fm1-emu and the ALSA library it links: a failure there must show where it happens, not be
        # skipped by a report-only step and then fail the pattern run
        gate = self.index("tools/fm1-build.sh emu-pattern")
        for need in ("tools/fm1-build.sh fetch-emu", "libasound2t64"):
            i = self.index(need)
            self.assertLess(i, gate, need)
            self.assertNotIn("continue-on-error", self.steps()[i], need)


    def test_a_failed_emulator_fetch_keeps_the_other_downloads(self):
        # the pinned-inputs cache is saved once the main fetch succeeds, even when the emulator's (which
        # now fails the job) didn't: a pins.env change doesn't download the toolchain again for it
        save = self.steps()[self.index("actions/cache/save@")]
        self.assertIn("!cancelled()", save)  # spelling: ok (GitHub Actions' own function)
        self.assertIn("steps.fetch.outcome == 'success'", save)


if __name__ == "__main__":
    unittest.main()
