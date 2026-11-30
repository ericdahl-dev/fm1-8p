"""Tests for tools/cutoff_curve.py, VCF FREQ's cutoff curve written once (#344), and the header
generated from it (run by `make check-patches`)."""
import os
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import cutoff_curve  # noqa: E402
import jx8p  # noqa: E402


class CurveTest(unittest.TestCase):
    # the converter plays VCF FREQ through the one curve, rounded, below note 0 too: PG-8X 2.0.13 adds VCF ENV and
    # KEY to a low FREQ in knob steps and clamps only the sum, so FREQ under 13 keeps its value (the engine plays a
    # setting under 0 as 0, but lifts it from there)
    def test_the_converter_plays_the_one_curve(self):
        for v in range(128):
            self.assertEqual(jx8p.cutoff_cents(v), jx8p.rnd(cutoff_curve.cents(v)), v)
        self.assertEqual(jx8p.LINEAR_CENTS_PER_STEP, cutoff_curve.cents_per_step())

    # FREQ 0, the lowest setting, is the engine's lowest cutoff setting (engine/filter.h FM_FILTER_BASE_MIN_CENTS)
    def test_freq_0_is_the_engines_lowest_setting(self):
        self.assertEqual(jx8p.cutoff_cents(0), jx8p.c_constants()["FM_FILTER_BASE_MIN_CENTS"])

    # the header holds the constants it's generated from, by name
    def test_the_header_defines_the_constants(self):
        h = cutoff_curve.emit_h()
        q = cutoff_curve.a_q32()
        for line in ("#define FM_CURVE_ZERO (%d)" % cutoff_curve.zero(), "#define FM_CURVE_A_Q32 %du" % q,
                     "#define FM_CURVE_A_Q32_HALF %du" % (q // 2), "#define FM_CURVE_A2_NUM 247",
                     "#define FM_CURVE_A2_DEN 2500", "#define FM_CURVE_A1_NUM 11503",
                     "#define FM_CURVE_A1_DEN 100"):
            self.assertIn(line, h)
        self.assertIn("engine/cutoff_curve.h", jx8p.generated_params())


if __name__ == "__main__":
    unittest.main()
