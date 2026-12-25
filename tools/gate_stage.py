#!/usr/bin/env python3
"""The CPU rows' staging edits (#335): a copy of a tree edited so its CPU test's step F plays one row
(tools/gate_cpu.sh), at one layout. What gate_cpu.sh did with GNU sed -i, which macOS's sed can't run;
each edit's line must be there exactly once, or it stops (a second match edited quietly would time
another patch). Standard library only.

usage: gate_stage.py DIR MODE BYTES PAD      (DIR: the copy; MODE: plain, sync, xmod, ring, ui, seq, fade, rel, off, mix, xm,
                                             rel100, off100 or a factory tone, f1..f32, each
                                             maybe -hn; BYTES: never-run code ahead of the engine, 0 none;
                                             PAD: tools/gate_pad.c)
"""
import os
import re
import sys

CPU_TEST = os.path.join("firmware", "cpu_test.c")
PATCHES = os.path.join("firmware", "patches.c")
CPU_MOD = os.path.join("firmware", "fm1_8p_cpu", "fm1_8p_cpu.c")
# The high-note rows' chord (#269): notes 115..125, of which step F plays 115..121
HN_CHORD = ("static const uint8_t CHORD[FM_MAX_VOICES] = {115, 117, 119, 121, 122, 123, 124, 125};"
            "   /* #269: the high notes */")
ADD = {"plain": [], "ui": [], "fade": [],
       "sync": ["    {FM_PARAM_OSC_SYNC, 1},"],
       "xmod": ["    {FM_PARAM_OSC_RING, 1},"],
       "ring": ["    {FM_PARAM_OSC_SYNC, 1},", "    {FM_PARAM_OSC_RING, 1},"],
       "seq": ["    {FM_PARAM_OSC_SYNC, 1},", "    {FM_PARAM_OSC_RING, 1},"],   # (seq: ring too)
       "rel": ["    {FM_PARAM_OSC_SYNC, 1},", "    {FM_PARAM_OSC_RING, 1},"],   # (rel: ring, and a fifth voice releasing)
       # (mix: ring, with osc2's level the filter envelope's alone: no limit stops it, so it moves in every block)
       "mix": ["    {FM_PARAM_OSC_SYNC, 1},", "    {FM_PARAM_OSC_RING, 1},",
               "    {FM_PARAM_OSC2_LEVEL, 0},", "    {FM_PARAM_OSC_MIX_ENV, 1000},"]}
ADD["off"] = ADD["mix"]                                                  # (off: mix, all four let go together)
# The handover's resonance (#168, 90..112: a voice works out both tops of the cutoff range), after a row's
# other params: a later line of the patch wins over step F's own 700
RES100 = "    {FM_PARAM_FILTER_RESONANCE, 100},"
# Rows that run again at that resonance, as ROW100 (#530): the two dearest there (mix and seq at 100 are
# well under the limit, 57.9 and 55.0 % at worst on main 1a93e67, and are left out for the gate's time)
AT_100 = ("rel", "off")
# (xm: real cross-mod (XM AMT, #530; "xmod" above is the ring, the JX-8P's X-MOD, and keeps its name for the
# rows' history): mix, with osc2 a pulse too and osc1 modulated by it, at depth 1 and the handover's
# resonance, the dearest setting measured. gate_cpu.sh plays it with the running sequencer, as seq.)
ADD["xm"] = ADD["mix"] + ["    {FM_PARAM_OSC2_WAVE, FM_WAVE_PULSE},", "    {FM_PARAM_OSC_XMOD, 1},", RES100]
# The fade row (#168): plain, with step F's patch at the fade's resonance (cpu_test_use_fade_patch), so F times
# the top's fade to the input, which F's own resonance (700) no longer reaches
FADE_ON = "    t->fade = 1;                              /* the fade row (#168) */"

# The release row: ring, with a fifth voice in step F whose key goes up after its attack
# (cpu_test_use_release_patch), so F times four held voices and one releasing
RELEASE_ON = "    t->release = 1;                           /* the release row */"


# The short release row: mix, its four notes let go in one block with a release of 1 ms, over and over
# (cpu_test_use_short_release_patch), so F times the blocks they end in
OFF_ON = "    t->off = 1;                               /* the short release row */"


# A tone row, f1..f32: step F's whole patch is that factory tone, as the tree's firmware/patches.c has it
PATCH_START = "static const cpu_test_param FULL_PATCH[] = {\n"


class StageError(Exception):
    """An edit's line is not there exactly once, or the mode is not one."""


def _tone(d, n):
    """Factory tone `n` (1..32) of the tree `d` as FULL_PATCH's lines: every field an engine param plays."""
    s = _read(os.path.join(d, PATCHES))
    param = dict(re.findall(r"^    \[PATCH_(\w+)\] = FM_PARAM_(\w+),$", s, re.M))
    m = re.search(rf"^    \{{\"[^\"]*\", \{{ */\* {n} \*/\n(.*?)^    \}}\}},$", s, re.M | re.S)
    if not m or not param:
        raise StageError(f"gate_cpu: factory tone {n} not found")
    return "".join(f"    {{FM_PARAM_{param[f]}, {v}}},\n"
                   for f, v in re.findall(r"\[PATCH_(\w+)\] = V\((-?\d+)\)", m.group(1)) if f in param)


def _read(path):
    with open(path) as f:
        return f.read()


def _write(path, text):
    with open(path, "w") as f:
        f.write(text)


def _once(text, pattern, what, repl):
    """`text` with the one line matching `pattern` replaced by repl(match); StageError otherwise."""
    found = list(re.finditer(pattern, text, re.M))
    if not found:
        raise StageError(f"gate_cpu: {what} not found")
    if len(found) > 1:
        raise StageError(f"gate_cpu: {what} found {len(found)} times")
    m = found[0]
    return text[:m.start()] + repl(m) + text[m.end():]


def stage(d, mode, nbytes, pad):
    """Edits the tree copy `d` for `mode` at `nbytes` of dead code (see the module's usage)."""
    base = mode[:-3] if mode.endswith("-hn") else mode
    add = []
    if base.endswith("100") and base[:-3] in AT_100:
        base, add = base[:-3], [RES100]
    tone = re.fullmatch(r"f(\d+)", base)
    if base not in ADD and not tone:
        raise StageError(f"gate_cpu: {mode}: not a row")
    t = os.path.join(d, CPU_TEST)
    s = _read(t)
    if mode.endswith("-hn"):
        s = _once(s, r"^static const uint8_t CHORD\[FM_MAX_VOICES\] = \{[0-9, ]*\};.*$", "step F's chord",
                  lambda m: HN_CHORD)
    if base == "fade":
        s = _once(s, r"^    t->fade = 0;$", "the fade patch's switch", lambda m: FADE_ON)
    if base == "rel":
        s = _once(s, r"^    t->release = 0;$", "the release patch's switch", lambda m: RELEASE_ON)
    if base == "off":
        s = _once(s, r"^    t->off = 0;$", "the short release patch's switch", lambda m: OFF_ON)
    if tone:
        a = s.index(PATCH_START) + len(PATCH_START) if s.count(PATCH_START) == 1 else -1
        if a < 0:
            raise StageError("gate_cpu: step F's patch not found")
        s = s[:a] + _tone(d, int(tone.group(1))) + s[s.index("};\n", a):]
    elif ADD[base] + add:
        # step F's highpass line, whatever its step (1 before #136, the bass boost after): the params after it
        s = _once(s, r"^    \{FM_PARAM_HIGHPASS_STEP, [A-Z0-9_]*\},$", "step F's patch",
                  lambda m: "\n".join([m.group(0)] + ADD[base] + add))
    _write(t, s)
    if nbytes > 0:
        p = _once(_read(pad), r'"\.space [0-9]*"', "the pad's .space", lambda m: f'".space {nbytes}"')
        _write(os.path.join(d, "engine", "aa_pad.c"), p)
        f = os.path.join(d, CPU_MOD)
        s = _read(f)
        for pat in (r"^static int init\(const hb_host_t \*h\)$", r"^    H = h;$"):   # (both, before editing)
            if len(re.findall(pat, s, re.M)) != 1:
                raise StageError("gate_cpu: pad hook not found")
        s = _once(s, r"^static int init\(const hb_host_t \*h\)$", "pad hook",
                  lambda m: "int32_t fm1_8p_gate_pad(int32_t x);\n" + m.group(0))
        s = _once(s, r"^    H = h;$", "pad hook", lambda m: m.group(0) + "\n    if (fm1_8p_gate_pad(3) == 7) return 1;")
        _write(f, s)


def main(argv):
    d, mode, nbytes, pad = argv[1:5]
    try:
        stage(d, mode, int(nbytes), pad)
    except (StageError, OSError, ValueError) as e:
        print(e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
