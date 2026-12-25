"""Tests for tools/gate_stage.py, the CPU rows' staging edits (#335): what GNU sed did, on macOS too."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "tools"))

import gate_stage as S  # noqa: E402

CPU_TEST = "firmware/cpu_test.c"
CPU_MOD = "firmware/fm1_8p_cpu/fm1_8p_cpu.c"
HP = "    {FM_PARAM_HIGHPASS_STEP, FM_FILTER_HIGHPASS_BOOST},\n"
HN = ("static const uint8_t CHORD[FM_MAX_VOICES] = {115, 117, 119, 121, 122, 123, 124, 125};"
      "   /* #269: the high notes */\n")


# Step F's hold on the host: prints how many of its 86 blocks end with every voice's mix still gliding
GLIDING = """
#include <stdio.h>
#include "cpu_test.h"
static cpu_test t;
static int32_t out[2 * CT_BLOCK];
int main(void)
{
    int b, i, all = 0;
    if (cpu_test_init(&t)) return 1;
    cpu_test_request_voices(&t, (int32_t)CT_FULL);
    for (b = 0; b < 86; b++) {
        int n = 0;
        cpu_test_render(&t, out, CT_BLOCK);
        for (i = 0; i < CT_FULL_VOICES; i++) n += t.engine.voices[i].mix_step != 0;
        all += n == CT_FULL_VOICES;
    }
    printf("%d\\n", all);
    return 0;
}
"""


# Step F on the host: what its engine plays once the count has started (a later line of the patch wins): real
# cross-mod's depth, each oscillator a pulse, the resonance, sync and the ring
PARAMS = """
#include <stdio.h>
#include "cpu_test.h"
static cpu_test t;
static int32_t out[2 * CT_BLOCK];
int main(void)
{
    const fm_engine *e = &t.engine;
    if (cpu_test_init(&t)) return 1;
    cpu_test_request_voices(&t, (int32_t)CT_FULL);
    cpu_test_render(&t, out, CT_BLOCK);
    if (cpu_test_failed(&t, CT_FULL)) return 2;
    printf("%d %d %d %d %d %d\\n", (int)fm_engine_get_param(e, FM_PARAM_OSC_XMOD),
           fm_engine_get_param(e, FM_PARAM_OSC1_WAVE) == FM_WAVE_PULSE,
           fm_engine_get_param(e, FM_PARAM_OSC2_WAVE) == FM_WAVE_PULSE,
           (int)fm_engine_get_param(e, FM_PARAM_FILTER_RESONANCE),
           (int)fm_engine_get_param(e, FM_PARAM_OSC_SYNC), (int)fm_engine_get_param(e, FM_PARAM_OSC_RING));
    return 0;
}
"""


class StageTest(unittest.TestCase):
    """stage(DIR, MODE, BYTES, PAD): DIR, a copy of the tree, edited for one CPU row at one layout."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        for f in (CPU_TEST, CPU_MOD, "engine/fm1_8p.h", "firmware/patches.c"):
            os.makedirs(os.path.dirname(os.path.join(self.d, f)), exist_ok=True)
            shutil.copy(os.path.join(ROOT, f), os.path.join(self.d, f))

    def read(self, f):
        with open(os.path.join(self.d, f)) as fh:
            return fh.read()

    def orig(self, f):
        with open(os.path.join(ROOT, f)) as fh:
            return fh.read()

    def stage(self, mode, nbytes=0):
        S.stage(self.d, mode, nbytes, os.path.join(ROOT, "tools", "gate_pad.c"))

    def test_plain_at_layout_0_changes_nothing(self):
        self.stage("plain")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST))
        self.assertEqual(self.read(CPU_MOD), self.orig(CPU_MOD))
        self.assertFalse(os.path.exists(os.path.join(self.d, "engine", "aa_pad.c")))

    def test_sync_adds_sync_after_the_highpass_line(self):
        self.stage("sync")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST).replace(HP, HP + "    {FM_PARAM_OSC_SYNC, 1},\n"))

    def test_xmod_adds_the_ring(self):
        self.stage("xmod")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST).replace(HP, HP + "    {FM_PARAM_OSC_RING, 1},\n"))

    def test_ring_and_seq_add_sync_then_the_ring(self):
        both = HP + "    {FM_PARAM_OSC_SYNC, 1},\n    {FM_PARAM_OSC_RING, 1},\n"
        for mode in ("ring", "seq"):
            self.setUp()
            self.stage(mode)
            self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST).replace(HP, both), mode)

    def test_ui_is_plain(self):
        self.stage("ui")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST))

    def test_fade_is_plain_with_the_fade_patch_on(self):
        self.stage("fade")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST).replace(
            "    t->fade = 0;\n", "    t->fade = 1;                              /* the fade row (#168) */\n"))
        self.assertNotEqual(self.read(CPU_TEST), self.orig(CPU_TEST))

    def test_rel_is_ring_with_the_release_patch_on(self):
        self.stage("rel")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST).replace(
            HP, HP + "    {FM_PARAM_OSC_SYNC, 1},\n    {FM_PARAM_OSC_RING, 1},\n").replace(
            "    t->release = 0;\n", "    t->release = 1;                           /* the release row */\n"))

    def test_mix_is_ring_with_the_mix_moving(self):
        self.stage("mix")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST).replace(
            HP, HP + "    {FM_PARAM_OSC_SYNC, 1},\n    {FM_PARAM_OSC_RING, 1},\n"
            "    {FM_PARAM_OSC2_LEVEL, 0},\n    {FM_PARAM_OSC_MIX_ENV, 1000},\n"))

    def test_off_is_mix_with_the_short_release_patch_on(self):
        self.stage("off")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST).replace(
            HP, HP + "    {FM_PARAM_OSC_SYNC, 1},\n    {FM_PARAM_OSC_RING, 1},\n"
            "    {FM_PARAM_OSC2_LEVEL, 0},\n    {FM_PARAM_OSC_MIX_ENV, 1000},\n").replace(
            "    t->off = 0;\n", "    t->off = 1;                               /* the short release row */\n"))

    MIX = ("    {FM_PARAM_OSC_SYNC, 1},\n    {FM_PARAM_OSC_RING, 1},\n"
           "    {FM_PARAM_OSC2_LEVEL, 0},\n    {FM_PARAM_OSC_MIX_ENV, 1000},\n")
    RES100 = "    {FM_PARAM_FILTER_RESONANCE, 100},\n"

    def test_xm_is_mix_with_real_cross_mod_two_pulses_and_the_handover_s_resonance(self):
        self.stage("xm")
        self.assertEqual(self.read(CPU_TEST), self.orig(CPU_TEST).replace(
            HP, HP + self.MIX + "    {FM_PARAM_OSC2_WAVE, FM_WAVE_PULSE},\n    {FM_PARAM_OSC_XMOD, 1},\n" + self.RES100))

    def test_a_resonance_100_row_is_its_row_with_the_handover_s_resonance_after_its_params(self):
        for mode in ("rel", "off", "mix", "seq"):
            self.setUp()
            self.stage(mode)
            want = self.read(CPU_TEST)
            last = [x for x in (self.MIX if mode in ("off", "mix") else self.MIX[:self.MIX.index("    {FM_PARAM_OSC2")]
                                ).splitlines(True)][-1]
            self.assertEqual(want.count(last), 1, mode)
            self.setUp()
            self.stage(mode + "100")
            self.assertEqual(self.read(CPU_TEST), want.replace(last, last + self.RES100), mode)

    def test_only_those_rows_have_a_resonance_100_row(self):
        for mode in ("plain100", "xm100", "fade100", "f30100", "100", "rel1000"):
            with self.assertRaises(S.StageError, msg=mode):
                self.stage(mode)

    def test_xm_s_step_f_plays_cross_mod_on_two_pulses_at_resonance_100(self):
        for d in ("engine", "firmware"):
            shutil.copytree(os.path.join(ROOT, d), os.path.join(self.d, d), dirs_exist_ok=True)
        for mode, want in (("xm", "1 1 1 100 1 1"), ("xm-hn", "1 1 1 100 1 1"), ("rel100", "0 1 0 100 1 1"),
                           ("mix", "0 1 0 700 1 1")):
            shutil.copy(os.path.join(ROOT, CPU_TEST), os.path.join(self.d, CPU_TEST))
            self.stage(mode)
            src, exe = os.path.join(self.d, "params.c"), os.path.join(self.d, "params")
            with open(src, "w") as fh:
                fh.write(PARAMS)
            eng = os.path.join(self.d, "engine")
            subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O1", "-I", eng, "-I", os.path.join(self.d, "firmware"),
                            src, os.path.join(self.d, CPU_TEST)]
                           + sorted(os.path.join(eng, f) for f in os.listdir(eng) if f.endswith(".c"))
                           + ["-lm", "-o", exe], check=True)
            self.assertEqual(subprocess.run([exe], check=True, stdout=subprocess.PIPE).stdout.decode().strip(), want, mode)

    def test_mix_s_step_f_moves_every_voice_s_mix_in_every_block(self):
        for d in ("engine", "firmware"):
            shutil.copytree(os.path.join(ROOT, d), os.path.join(self.d, d), dirs_exist_ok=True)
        for mode, blocks in (("mix", "86"), ("mix-hn", "86")):
            shutil.copy(os.path.join(ROOT, CPU_TEST), os.path.join(self.d, CPU_TEST))
            self.stage(mode)
            src, exe = os.path.join(self.d, "gliding.c"), os.path.join(self.d, "gliding")
            with open(src, "w") as fh:
                fh.write(GLIDING)
            eng = os.path.join(self.d, "engine")
            subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O1", "-I", eng, "-I", os.path.join(self.d, "firmware"),
                            src, os.path.join(self.d, CPU_TEST)]
                           + sorted(os.path.join(eng, f) for f in os.listdir(eng) if f.endswith(".c"))
                           + ["-lm", "-o", exe], check=True)
            self.assertEqual(subprocess.run([exe], check=True, stdout=subprocess.PIPE).stdout.decode().strip(), blocks)

    def test_a_tone_row_plays_that_factory_tone_as_it_is(self):
        self.stage("f30-hn")
        text = self.read(CPU_TEST)
        patch = text[text.index(S.PATCH_START):]
        patch = patch[:patch.index("};\n")].splitlines()[1:]
        # one line per field the engine has a param for, tone 30's values (firmware/patches.c)
        self.assertEqual(len(patch), len(set(patch)))
        self.assertGreater(len(patch), 40)
        for line in ("    {FM_PARAM_OSC_MIX_ENV, 1000},", "    {FM_PARAM_FILTER_ENV_DECAY_MS, 21287},",
                     "    {FM_PARAM_OSC2_LEVEL, 622},", "    {FM_PARAM_OSC_RING, 1},", "    {FM_PARAM_OSC_SYNC, 0},",
                     "    {FM_PARAM_OSC2_FINE_CENTS, -12},"):
            self.assertIn(line, patch)
        self.assertIn(HN, text)
        # the rest of the file is the tree's own
        a, b = self.orig(CPU_TEST), text.replace(HN, "")
        self.assertEqual(a[a.index("};\n", a.index(S.PATCH_START)):], b[b.index("};\n", b.index(S.PATCH_START)):])

    def test_a_tone_s_long_attack_is_read_as_the_firmware_reads_it(self):
        self.stage("f17")       # its filter attack is past 32767 ms (#437)
        self.assertIn("    {FM_PARAM_FILTER_ENV_ATTACK_MS, 38846},\n", self.read(CPU_TEST))

    def test_a_tone_that_is_not_there_stops(self):
        for mode in ("f0", "f33", "f", "f30x"):
            with self.assertRaises(S.StageError):
                self.stage(mode)

    def test_a_high_note_row_has_the_high_chord_and_its_mode_s_patch(self):
        self.stage("ring-hn")
        lines = self.read(CPU_TEST).splitlines(True)
        self.assertIn(HN, lines)
        self.assertEqual([x for x in lines if x.startswith("static const uint8_t CHORD")], [HN])
        self.assertIn(HP + "    {FM_PARAM_OSC_SYNC, 1},\n    {FM_PARAM_OSC_RING, 1},\n", self.read(CPU_TEST))

    def test_a_layout_s_dead_code_is_that_many_bytes_and_linked(self):
        self.stage("plain", 2048)
        pad = self.read("engine/aa_pad.c")
        self.assertEqual(pad, self.orig("tools/gate_pad.c").replace('".space 3072"', '".space 2048"'))
        mod = self.read(CPU_MOD)
        self.assertEqual(mod, self.orig(CPU_MOD)
                         .replace("static int init(const hb_host_t *h)\n",
                                  "int32_t fm1_8p_gate_pad(int32_t x);\nstatic int init(const hb_host_t *h)\n")
                         .replace("    H = h;\n", "    H = h;\n    if (fm1_8p_gate_pad(3) == 7) return 1;\n"))

    def test_no_chord_stops_it_saying_so(self):
        with open(os.path.join(self.d, CPU_TEST), "w") as f:
            f.write(self.orig(CPU_TEST).replace("static const uint8_t CHORD", "static uint8_t CHORD"))
        with self.assertRaisesRegex(S.StageError, "step F's chord not found"):
            self.stage("plain-hn")

    def test_two_highpass_lines_stop_it(self):
        with open(os.path.join(self.d, CPU_TEST), "w") as f:
            f.write(self.orig(CPU_TEST).replace(HP, HP + HP))
        with self.assertRaisesRegex(S.StageError, "step F's patch found 2 times"):
            self.stage("sync")

    def test_no_pad_hook_stops_it(self):
        with open(os.path.join(self.d, CPU_MOD), "w") as f:
            f.write(self.orig(CPU_MOD).replace("    H = h;\n", "    H  = h;\n"))
        with self.assertRaisesRegex(S.StageError, "pad hook not found"):
            self.stage("plain", 1024)

    def test_an_unknown_mode_stops_it(self):
        with self.assertRaises(S.StageError):
            self.stage("plian")


if __name__ == "__main__":
    unittest.main()
