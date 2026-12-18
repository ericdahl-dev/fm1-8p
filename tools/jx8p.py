#!/usr/bin/env python3
"""JX-8P tone data to fm1-8p patches (docs/patches.md).

Reads a SysEx dump of JX-8P tones (APR messages, F0 41 35 0n 21 20 01 <59 bytes> F7) and converts
each tone to fm1-8p engine values. The dump is data only: nothing in it is run.
"""
import ast
import glob
import hashlib
import math
import os
import re
import sys
from collections import namedtuple

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # (tools/ for the other modules' bare imports)


def _sibling(name):
    """tools/<name>.py from this file's own folder (#434). Under its plain name the first time, so the rest of
    the process (`import params`) shares it. When sys.modules already holds one from another tree (a
    harness loading two trees' jx8p.py in one process), this tree's own is loaded apart, under a name tied
    to its folder, rather than reusing the other tree's."""
    import importlib.util
    here = os.path.dirname(os.path.abspath(__file__))
    for key in (name, "%s@%s" % (name, here)):
        mod = sys.modules.get(key)
        if mod is not None and os.path.dirname(os.path.abspath(getattr(mod, "__file__", "") or "")) == here:
            return mod
    key = name if name not in sys.modules else "%s@%s" % (name, here)
    spec = importlib.util.spec_from_file_location(key, os.path.join(here, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    sys.modules[key] = mod
    try:
        spec.loader.exec_module(mod)
    except BaseException:                       # (as import does: no half-run module left for a retry)
        sys.modules.pop(key, None)
        raise
    return mod


params = _sibling("params")  # (tools/params.py: the param list)
cutoff_curve = _sibling("cutoff_curve")  # (tools/cutoff_curve.py: VCF FREQ's curve)
res_top = _sibling("res_top")  # (tools/res_top.py: the resonant top's tables, #168)

Tone = namedtuple("Tone", "name params")   # params: the 59 data bytes, PG-800 / SysEx numbering

APR_HEADER = bytes([0xF0, 0x41, 0x35])
APR_LEN = 67                                # header 7, data 59, F7
NAME_LEN = 10


def parse_syx(data, source="the dump"):
    """Every APR message in data, in order, as Tones. Other messages (the 0x34 program writes
    that follow each tone in a bank dump) are skipped. source names data in errors."""
    tones = []
    i = 0
    while True:
        start = data.find(0xF0, i)
        if start < 0:
            return tones
        end = data.find(0xF7, start)
        if end < 0:
            raise ValueError("%s: the SysEx message at offset %d has no F7" % (source, start))
        msg = data[start:end + 1]
        if msg[:3] == APR_HEADER and len(msg) == APR_LEN:
            params = msg[7:-1]
            tones.append(Tone(params[:NAME_LEN].decode("ascii").strip(), bytes(params)))
        i = end + 1


# PG-800 / SysEx parameter numbers (byte offsets in an APR's data), from F. Vecoven's JX8P manual,
# "SYSEX IPR and CC parameters" (docs/patches.md).
DCO1_RANGE, DCO1_WAVE, DCO1_TUNE = 11, 12, 13
DCO2_RANGE, DCO2_WAVE, DCO2_TUNE, DCO2_FINE = 16, 17, 19, 20
DCO_XMOD = 18
MIX_DCO1, MIX_DCO2 = 28, 29
HPF, VCF_FREQ, VCF_RES, VCF_ENV, VCF_KEY, VCF_ENV_MODE = 33, 34, 35, 37, 38, 40
ENV1, ENV2 = 47, 52                         # each: attack, decay, sustain, release, key follow
ENV1_KEY, ENV2_KEY = ENV1 + 4, ENV2 + 4
# ENV KEY's positions as per mille of an octave of time an octave above C2: PG-8X 2.0.13's, measured
# 2026-12-02 (one constant a position at every note, byte, envelope, decay and release; not 3 x the first)
KEY_FOLLOW_PERMILLE = (0, 276, 549, 808)
VCA_MODE = 58                               # 0..63 gate, 64..127 ENV-2
DCO1_LFO, DCO2_LFO = 14, 21
LFO_WF, LFO_DELAY, LFO_RATE = 44, 45, 46

LFO_WAVE = [3, 2, 0, 0]                     # random, square, triangle -> engine fm_lfo_wave
VCA_DYNA, CHORUS = 42, 43
DCO1_ENV, DCO2_ENV, DCO_DYNA, DCO_ENV_MODE = 15, 22, 26, 27
MIX_ENV, MIX_DYNA, MIX_ENV_MODE = 30, 31, 32
VCF_LFO, VCF_DYNA, VCA_LEVEL = 36, 39, 41
DYNAMICS_PCT = [0, 33, 67, 100]             # DYNAMICS off, 1, 2, 3

# The 4-position switches send 0, 32, 64, 96: position = value >> 5. Waveform positions run noise,
# square, pulse, sawtooth (Roland lists them sawtooth, pulse, square, noise from the top).
# position -> engine fm_wave: noise, square, PG-8X's pulse (FM_WAVE_SPIKE, #150), saw
WAVE = [3, 2, 4, 0]


ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def c_constants(root=ROOT):
    """The integer #defines and enum members of engine/*.h, by name."""
    names = {}
    for path in sorted(glob.glob(os.path.join(root, "engine", "*.h"))):
        with open(path) as f:
            text = re.sub(r"/\*.*?\*/|//[^\n]*", "", f.read(), flags=re.S)
        for name, v in re.findall(r"^\s*#define\s+(\w+)\s+\(?(-?\d+)u?\)?\s*$", text, re.M):
            names[name] = int(v)
        for body in re.findall(r"enum\s*\w*\s*\{([^}]*)\}", text):
            n = 0
            for member in body.split(","):
                m = re.match(r"\s*(\w+)\s*(?:=\s*(-?\d+))?\s*$", member)
                if m:
                    n = int(m.group(2)) if m.group(2) else n
                    names[m.group(1)] = n
                    n += 1
    return names


def c_int(expr, names):
    """A C integer expression of numbers, names and + - * ( ) as its value."""
    def ev(n):
        if isinstance(n, ast.Constant) and isinstance(n.value, int):
            return n.value
        if isinstance(n, ast.Name):
            return names[n.id]
        if isinstance(n, ast.UnaryOp) and isinstance(n.op, ast.USub):
            return -ev(n.operand)
        if isinstance(n, ast.BinOp) and type(n.op) in (ast.Add, ast.Sub, ast.Mult):
            a, b = ev(n.left), ev(n.right)
            return a + b if isinstance(n.op, ast.Add) else a - b if isinstance(n.op, ast.Sub) else a * b
        raise ValueError("not a plain C integer expression: %r" % expr)
    return ev(ast.parse(expr.strip(), mode="eval").body)


def engine_ranges(root=ROOT):
    """Each engine param's (min, max) from the param list (tools/params.py), by FM_PARAM_ suffix."""
    return {p.enum: params.values(p, root)[:2] for p in params.PARAMS}


# Every param's name (fm1-8p-render -s name=value), by FM_PARAM_ suffix. gate_cases.py and
# scorecard.py read it from the tree they render (older trees lack it and parse params.c).
PARAM_NAMES = {p.enum: p.name for p in params.PARAMS}


def _wrap(text, width, first, rest):
    """text as comment lines: first line's prefix, then rest's, at most width columns."""
    words, lines, line = text.split(), [], first
    for w in words:
        if len(line) + len(w) + 1 > width and line.strip() not in ("/*", "*"):
            lines.append(line.rstrip())
            line = rest
        line += w + " "
    lines.append(line.rstrip())
    return lines


def emit_params_h():
    """engine/fm1_8p_params.h: the fm_param_id enum."""
    out = ["/*",
           " * fm1_8p_params.h - the parameter ids. GENERATED from tools/params.py by",
           " * tools/jx8p.py (make generate): edit the list, not this file.",
           " *",
           " * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.",
           " */",
           "#ifndef FM1_8P_PARAMS_H",
           "#define FM1_8P_PARAMS_H",
           "",
           "/* Parameter IDs. Stable: the patch format stores them. */",
           "typedef enum {"]
    for p in params.PARAMS:
        if p.doc:
            lines = _wrap(p.doc, 96, "    /* ", "     * ")
            lines[-1] += " */"
            out += lines
        out.append("    FM_PARAM_%s%s," % (p.enum, " = 0" if p.id == 0 else ""))
    out += ["    FM_PARAM_COUNT", "} fm_param_id;", "", "#endif", ""]
    return "\n".join(out)


def emit_params_c():
    """engine/params.c: the range and default table."""
    out = ["/*",
           " * params.c - the parameter table. GENERATED from tools/params.py by",
           " * tools/jx8p.py (make generate): edit the list, not this file.",
           " *",
           " * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.",
           " *",
           " * One row per parameter: the host, tests, the FM-1 UI and the patch format",
           " * all read ranges and defaults from here. Values are plain integers in the",
           " * units the name gives.",
           " */",
           "#include \"fm1_8p.h\"",
           "",
           "static const fm_param_info table[FM_PARAM_COUNT] = {",
           "    /* id, name, min, max, default */"]
    for p in params.PARAMS:
        out.append("    { FM_PARAM_%s, \"%s\", %s, %s, %s }," % (p.enum, p.name, p.min, p.max, p.default))
    out += ["};",
            "",
            "const fm_param_info *fm_param_info_get(uint16_t id)",
            "{",
            "    return id < FM_PARAM_COUNT ? &table[id] : 0;",
            "}",
            ""]
    return "\n".join(out)


def emit_patch_fields_h():
    """firmware/patch_fields.h: the patch_field enum."""
    out = ["/* fm1-8p patch fields: the patch_field enum. GENERATED from tools/params.py (PATCH_FIELDS) by",
           " * tools/jx8p.py (make generate): edit the list, not this file. */",
           "#ifndef PATCH_FIELDS_H",
           "#define PATCH_FIELDS_H",
           "",
           "/* A patch's fields, in engine units. The ones with an fm_param_id set that param (patch_param);",
           " * the others wait for the feature in the issue named, so a patch sounds closer as each one lands. */",
           "typedef enum {"]
    for f in params.PATCH_FIELDS:
        if f.doc:
            lines = _wrap(f.doc, 100, "    /* ", "     * ")
            lines[-1] += " */"
            out += lines
        out.append("    PATCH_%s," % f.name)
    out += ["    PATCH_FIELD_COUNT,", "} patch_field;", "", "#endif", ""]
    return "\n".join(out)


def emit_store_tags_h():
    """firmware/patch_store_tags.h: each store tag's param, by tag."""
    by_tag = sorted(params.PARAMS, key=lambda p: p.tag)
    out = ["/* fm1-8p store tags: tag n is the param TAG_PARAM[n]. GENERATED from tools/params.py by",
           " * tools/jx8p.py (make generate): edit the list, not this file. Tags are frozen: append only,",
           " * never reorder, reuse or remove one (docs/patches.md, Storage). Included by patch_store.c. */",
           "static const uint8_t TAG_PARAM[] = {"]
    out += ["    FM_PARAM_%s,   /* %d */" % (p.enum, p.tag) for p in by_tag]
    out += ["};", ""]
    return "\n".join(out)


def _c_define(path, name):
    with open(os.path.join(ROOT, path)) as f:
        return int(re.search(r"#define\s+%s\s+(\d+)u?" % name, f.read()).group(1))


def emit_patches_md():
    """docs/patches.md with its generated sentences (between the marker comments) made again."""
    with open(os.path.join(ROOT, "docs", "patches.md")) as f:
        text = f.read()
    n_fields, n_params = len(params.PATCH_FIELDS), len(params.PARAMS)
    patch_bytes = NAME_MAX + 1 + (NAME_MAX + 1) % 2 + 2 * n_fields   # the name, its pad, the fields
    header, entry = _c_define("firmware/patch_store.c", "HEADER"), _c_define("firmware/patch_store.c", "ENTRY")
    slot = _c_define("firmware/slot_bank.h", "SB_SLOT_BYTES")
    blocks = [
        "Each patch is its name (12 characters and the end) and one `uint16_t` per field, %d fields:\n"
        "%d bytes, %d bytes for the 32." % (n_fields, patch_bytes, 32 * patch_bytes),
        "- **Room:** %d params take %d bytes; a slot has room for %d."
        % (n_params, header + entry * n_params, (slot - header) // entry),
    ]
    start, end = "<!-- generated: tools/jx8p.py from tools/params.py (make generate) -->\n", "\n<!-- end generated -->"
    parts = text.split(start)
    if len(parts) != len(blocks) + 1:
        raise ValueError("docs/patches.md: %d generated blocks, not %d" % (len(parts) - 1, len(blocks)))
    out = parts[0]
    for block, part in zip(blocks, parts[1:]):
        out += start + block + part[part.index(end):]
    return out


def emit_ui_params_h():
    """firmware/ui_params.h: how the screen shows each param (params.DISPLAY), by fm_param_id."""
    one_name = ('NEG_NAME', 'OFF_OR_N', 'KEY_POS')
    names_c, rows = {}, []
    for p in params.PARAMS:
        d = params.DISPLAY.get(p.enum)
        if d is None:
            raise ValueError("%s: no display in tools/params.py DISPLAY" % p.enum)
        if d.kind not in params.DISPLAY_KINDS:
            raise ValueError("%s: display kind %r is not one of DISPLAY_KINDS" % (p.enum, d.kind))
        lo, hi, _ = params.values(p, ROOT)
        want = {'NAMES': hi - lo + 1, 'NAMES_INNER_UNIT': hi - lo + 1, 'NONZERO': 2, 'MASK3': 4}.get(
            d.kind, 1 if d.kind in one_name else 0)
        if d.kind == 'MS_S' and len(d.names) <= 1:   # (a name for 0, or none)
            want = len(d.names)
        if len(d.names) != want:
            raise ValueError("%s: %s takes %d names, not %d (%s..%s)" % (p.enum, d.kind, want, len(d.names), lo, hi))
        if len(d.names) > 255:                  # (ui_display's n is a uint8_t)
            raise ValueError("%s: %d names; at most 255" % (p.enum, len(d.names)))
        for n in d.names + (d.unit,):
            if len(n) > 11:                     # (UI_VALUE_LEN 12, with its end)
                raise ValueError("%s: %r is longer than the screen's 11 characters" % (p.enum, n))
            if '"' in n or '\\' in n:
                raise ValueError("%s: %r: no quote or backslash in a name or unit" % (p.enum, n))
        if d.names and d.names not in names_c:  # (one array for each set of names, shared)
            names_c[d.names] = "UI_NAMES_%d" % len(names_c)
        rows.append("    [FM_PARAM_%s] = {UI_SHOW_%s, %d, \"%s\", %s}," % (
            p.enum, d.kind, len(d.names), d.unit, names_c.get(d.names, "0")))
    out = ["/* fm1-8p UI: how the screen shows each param, by fm_param_id (#196). GENERATED from tools/params.py",
           " * (DISPLAY) by tools/jx8p.py (make generate): edit the list, not this file. Include it from ui.c",
           " * only (its value_parts formats a value by its kind): the tables are static, one copy a file. */",
           "#ifndef UI_PARAMS_H",
           "#define UI_PARAMS_H",
           "#include <stdint.h>",
           "#include \"../engine/fm1_8p.h\"",
           "",
           "typedef enum {"]
    out += ["    UI_SHOW_%s," % k for k in params.DISPLAY_KINDS]
    out += ["} ui_show;",
            "",
            "typedef struct {",
            "    uint8_t kind;                       /* ui_show */",
            "    uint8_t n;                          /* names: how many */",
            "    const char *unit;",
            "    const char *const *names;",
            "} ui_display;",
            ""]
    for names, cname in names_c.items():
        out.append("static const char *const %s[] = {%s};" % (cname, ", ".join('"%s"' % n for n in names)))
    out += ["", "static const ui_display UI_DISPLAY[FM_PARAM_COUNT] = {"]
    out += rows
    out += ["};", "", "#endif", ""]
    return "\n".join(out)


def generated_params():
    """The files the param list makes, by path from the repository root."""
    return {"engine/fm1_8p_params.h": emit_params_h(), "engine/params.c": emit_params_c(),
            "firmware/patch_fields.h": emit_patch_fields_h(),
            "firmware/patch_store_tags.h": emit_store_tags_h(),
            "firmware/ui_params.h": emit_ui_params_h(),
            "engine/cutoff_curve.h": cutoff_curve.emit_h(),
            "engine/res_top_tables.h": res_top.emit_h(),
            "firmware/jx8p_tables.h": emit_jx8p_tables_h(),
            "docs/patches.md": emit_patches_md()}


# The patch table's fields, from the list (tools/params.py PATCH_FIELDS), in firmware/patches.h's
# order (PATCH_<name>). param: the engine's fm_param_id (FM_PARAM_<param>) the field sets, or None
# while the engine lacks the feature (the field waits for the issue). lo, hi: the field's own range;
# for the fields the engine has, its range from the param list (filled in below).
Field = namedtuple("Field", "name param lo hi waits")
FIELDS = [Field(f.name, f.param, f.lo, f.hi, f.waits) for f in params.PATCH_FIELDS]
_RANGES = engine_ranges()
FIELDS = [f._replace(lo=_RANGES[f.param][0], hi=_RANGES[f.param][1]) if f.param else f for f in FIELDS]


NAME_MAX = 12                               # firmware/patches.h PATCH_NAME_MAX


def emit_c(tones, source="data/jx8p-factory-1-32.syx", sha256=""):
    """firmware/patches.c: the tones as the patch table, one designated initializer per field."""
    out = ["/* The 32 JX-8P factory tones as fm1-8p patches. Generated by tools/jx8p.py from",
           " * %s%s" % (source, ", sha256" if sha256 else ".")]
    if sha256:
        out.append(" * %s." % sha256)
    out += [" * Do not edit: run `python3 tools/jx8p.py`. Where the data comes from and how each",
            " * parameter maps: docs/patches.md. */",
            '#include "patches.h"',
            '#include "../engine/fm1_8p.h"',
            "",
            "#define V(x) ((uint16_t)((x) + PATCH_BIAS))",
            "",
            "const patch PATCHES[PATCH_COUNT] = {"]
    for n, t in enumerate(tones):
        assert len(t.name) <= NAME_MAX and '"' not in t.name and "\\" not in t.name
        e = to_engine(t)
        out.append('    {"%s", {      /* %d */' % (t.name, n + 1))
        line = ""
        for f in FIELDS:
            x = e[f.name]
            assert (0 <= x <= 65535) if f.name in ATTACK_FIELDS else (-32768 <= x <= 32767), (t.name, f.name, x)
            assert not 0xFFC0 <= (x + 32768) & 0xFFFF <= 0xFFCF, (t.name, f.name, x)   # never a ROM-address word
            item = "[PATCH_%s] = V(%d)," % (f.name, x)
            if line and len(line) + 1 + len(item) > 100:
                out.append(line)
                line = ""
            line = (line + " " if line else "        ") + item
        out.append(line)
        out.append("    }},")
    out += ["};",
            "",
            "/* the engine param each field sets; PATCH_NONE: the field waits for its feature */",
            "static const int8_t PARAM[PATCH_FIELD_COUNT] = {"]
    for f in FIELDS:
        out.append("    [PATCH_%s] = %s,%s" % (
            f.name, "FM_PARAM_" + f.param if f.param else "PATCH_NONE",
            "" if f.param else "   /* %s */" % f.waits))
    out += ["};",
            "",
            "int32_t patch_param(patch_field f)",
            "{",
            "    return (uint32_t)f < PATCH_FIELD_COUNT ? PARAM[f] : PATCH_NONE;",
            "}"]
    return "\n".join(out) + "\n"


def read_c(text):
    """The table in emit_c's text, as [(name, {field: value})]."""
    rows = []
    for line in text.splitlines():
        m = re.match(r'\s*\{"([^"]*)", \{', line)
        if m:
            rows.append((m.group(1), {}))
        for name, v in re.findall(r"\[PATCH_(\w+)\] = V\((-?\d+)\)", line):
            rows[-1][1][name] = int(v)
    return rows


def switch(v):
    return v >> 5


def rnd(x):
    """Round half away from zero, to an int (the same on every Python)."""
    return int(math.copysign(math.floor(abs(x) + 0.5), x))


def amp_level_permille(v):
    """VCA LEVEL, 0..127, as the engine's amp level per mille: 0.30 dB a step below 127, linear in
    dB down to 0 (-38.1 dB, not silent), as PG-8X 2.0.13 plays it (measured within 0.1 dB at
    127/112/96/88/64/32/16/8/4/1/0)."""
    return rnd(1000 * 10 ** (0.30 * (v - 127) / 20))


def permille(v):
    """A knob, 0..127, as 0..1000."""
    return rnd(v * 1000 / 127)


# VCF RES byte -> the engine's resonance per mille, for PG-8X 2.0.13's peak heights over the passband
# (VCF FREQ 64 and 80, noise in): +4 dB at 64, +8 at 80, +16 at 96, +24 at 112, +31 at 127. PG-8X's
# curve has a hump: +6.5 dB at 32, down to +3.7 at 56 (#98; docs/patches.md).
RESONANCE_PERMILLE = ((0, 0), (8, 180), (12, 245), (16, 290), (20, 340), (24, 390), (28, 445), (32, 500),
                      (36, 465), (40, 435), (44, 415), (48, 395), (52, 380), (56, 375), (60, 380),
                      (64, 400), (68, 425), (72, 465), (80, 575), (88, 690), (96, 795), (104, 860),
                      (112, 900), (120, 925), (127, 935))


def resonance_permille(v):
    """VCF RES, 0..127, as the engine's resonance: RESONANCE_PERMILLE, linear between its points."""
    for (b0, p0), (b1, p1) in zip(RESONANCE_PERMILLE, RESONANCE_PERMILLE[1:]):
        if v <= b1:
            return rnd(p0 + (p1 - p0) * (v - b0) / (b1 - b0))
    return RESONANCE_PERMILLE[-1][1]


def env(p, base):
    """The envelope at base (ENV1 or ENV2) as engine attack ms, decay ms, sustain per mille and
    release ms. Attack is the time to the peak of PG-8X 2.0.13's RC charge (attack_ms), 1 ms to
    about 33.5 s; the engine plays an amp attack under 1.4 ms (after key follow) as 1.4 ms,
    eased in, at full by about 1.5 ms (#274). Decay and release are exponential on both, and their engine times are the time
    constant (decay_ms, release_ms)."""
    a, d, s, r = p[base:base + 4]
    return attack_ms(a), decay_ms(d), permille(s), release_ms(r)


# Below 16 PG-8X 2.0.13 steps in pairs and leaves the curve: its decay floors near 4 ms, its release
# goes down to about 1 ms (tau in ms per even byte, sample-accurate probe, 2026-11-11).
_LOW_DECAY_MS = (4, 4, 4, 4, 4, 5, 7, 12)
_LOW_RELEASE_MS = (1, 1, 2, 3, 4, 5, 9, 13)


# Byte 16 sits under the curve (PG-8X: 23.7 ms, the curve 28.4), where its own steps below end: its
# measured tau, the same for decay and release
_TAU_16_MS = 24


def _tau_ms(v):
    return _TAU_16_MS if v == 16 else rnd(9.854 * (2.6931 ** (v / 16) + 0.1883))


def decay_ms(v):
    """ENV DECAY, 0..127, as the engine's time constant tau in ms: 9.854 x (2.6931^(v / 16) + 0.1883),
    fitted to PG-8X 2.0.13's tau read in the linear domain (ENV1 to DCO pitch, 2026-12-02; within 1.5 %,
    or 1 ms, at every measured byte from 17 up; ENV1 and ENV2 alike): x2.69 per 16 steps, 127 about
    25.6 s. 16 is PG-8X's measured 24 ms (_TAU_16_MS); below it, its measured steps (_LOW_DECAY_MS,
    not remeasured)."""
    return _LOW_DECAY_MS[v >> 1] if v < 16 else _tau_ms(v)


def release_ms(v):
    """ENV RELEASE, 0..127: the same curve as decay_ms from 16 up (measured the same from gate-off at 16,
    40, 64, 88, 112 and 127); below it PG-8X's measured steps, which go shorter than the decay's
    (_LOW_RELEASE_MS)."""
    return _LOW_RELEASE_MS[v >> 1] if v < 16 else _tau_ms(v)


# PG-8X 2.0.13's attack at the short end (2026-12-02, ENV1 to DCO pitch on C8, 1.5 ms frames): bytes 12..28 leave
# the 1.28 curve (t90 / t50 2.48..2.74), so their time to the peak is each one's own RC fit, in ms; the bytes between
# take the geometric mean's steps (a straight line in log time, as the curve above is), 29..31 toward the law at 32.
# Below 12: its steps as measured 2026-11-11 (8..11), and 1 ms under 8
_ATTACK_PEAK_MS_LOW = {12: 12.11, 16: 32.26, 20: 53.33, 24: 74.11, 28: 95.29}
_LOW_ATTACK_MS = {8: 3, 9: 4, 10: 6, 11: 8}


def _attack_law_ms(v):
    return 14.6986 * (2.6985 ** (v / 16) + 0.2402)


def attack_ms(v):
    """ENV ATTACK, 0..127, as the engine's attack time in ms: the time to the peak of its RC charge toward 1.28 x
    the peak (engine/env.c), as PG-8X 2.0.13's, measured 2026-12-02 in the linear domain (ENV1 to DCO pitch, a fixed
    note-on, from 0 and from a retake of a releasing voice). From 32 up 14.6986 x (2.6985^(v / 16) + 0.2402) ms:
    PG-8X's t50 and t90 within 1.5 % from 56 up, 5 % at 32..48 (PG-8X's own curve at 48 is 1.26 x), to its 127,
    38.84 s: past int16's 32767 ms, so the attack is carried as an unsigned 16-bit ms everywhere (the patch table,
    the device table, the patch store; ATTACK_FIELDS, #437). 12..28 are PG-8X's own times to the peak (_ATTACK_PEAK_MS_LOW), log-interpolated between; 8..11 its
    earlier-measured steps, and below 8 1 ms (PG-8X under 2 ms: a ramp, not a click, as GATE)."""
    if v < 8:
        return 1
    if v < 12:
        return _LOW_ATTACK_MS[v]
    if v < 32:
        lo = v - (v - 12) % 4
        hi = lo + 4
        a = _ATTACK_PEAK_MS_LOW[lo]
        b = _ATTACK_PEAK_MS_LOW[hi] if hi in _ATTACK_PEAK_MS_LOW else _attack_law_ms(32)
        return rnd(a * (b / a) ** ((v - lo) / 4))
    return rnd(_attack_law_ms(v))


def key_follow_permille(v):
    """ENV KEY, 0..127 (four positions), as the engine's key follow: per mille of an octave the times
    shorten an octave above C2 (KEY_FOLLOW_PERMILLE)."""
    return KEY_FOLLOW_PERMILLE[switch(v)]


def env_mode(v):
    """An ENV MODE switch (0 ENV-2 inverted, 32 ENV-2, 64 ENV-1 inverted, 96 ENV-1) as the
    envelope's offset and the sign it is applied with."""
    pos = switch(v)
    return (ENV1 if pos >= 2 else ENV2), (1 if pos & 1 else -1)


def cutoff_cents(v):
    """VCF FREQ, 0..127 (or a knob-step sum, fractional), as the engine's cutoff in cents from MIDI
    note 0: tools/cutoff_curve.py's curve, fitted so the engine's resonant peak lands on PG-8X 2.0.13's
    (VCF RES 96-127, no key follow, C4; within 0.45 semitone over 48..96; docs/patches.md). Below 13
    it is under the engine's lowest cutoff, note 0 (8.2 Hz), and clamps there. The engine plays its
    cutoff sources' sum through the same curve (engine/filter.c, cutoff_curve, #253)."""
    return max(0, rnd(cutoff_curve.cents(v)))


# PG-8X 2.0.13 adds VCF ENV and VCF KEY to VCF FREQ in knob steps, then plays the sum through
# cutoff_cents's curve (#253, measured on PG-8X 3.0: ENV 100 at sustain 65 adds 50.2-50.7 steps at FREQ
# 19, 30, 40 and 56 alike; KEY 73 at C6 adds 27.8-28.2 at FREQ 40 and 70). The engine adds them in
# linear cents, LINEAR_CENTS_PER_STEP a knob step, and bends the sum once onto the curve.
LINEAR_CENTS_PER_STEP = cutoff_curve.cents_per_step()
# VCF KEY's knob steps an octave above C2, per KEY unit: 0.0955 (KEY 127 adds 47.9-48.2 at C6, 4
# octaves up; 73 adds 27.8-28.2), the same as the 1.29 octaves an octave match.py measured at KEY 127
# (#95) on the curve's slope there
KEY_STEPS_PER_OCTAVE = 0.0955


def key_steps(v):
    """VCF KEY, 0..127, as the knob steps it adds an octave above C2."""
    return KEY_STEPS_PER_OCTAVE * v


def key_track_permille(v):
    """VCF KEY, 0..127, as the engine's key track: per mille of linear cents an octave, key_steps(v)
    knob steps at LINEAR_CENTS_PER_STEP (1163 at 127)."""
    return rnd(1000 * LINEAR_CENTS_PER_STEP * key_steps(v) / 1200)


def filter_env_cents(v):
    """VCF ENV, 0..127, as the filter envelope's depth in linear cents: one knob step a step at full
    envelope, LINEAR_CENTS_PER_STEP linear cents each (127 is 14609). The cents it moves the cutoff by
    depend on where on the curve it starts, as on PG-8X (#253)."""
    return rnd(LINEAR_CENTS_PER_STEP * v)


def hpf_step(v):
    """HPF, 0..127 (four positions), as the engine's highpass step, as PG-8X 2.0.13 plays it
    (docs/patches.md): 0 is a bass boost, the engine's step 4 (#93); 1 is flat, step 0; 2 and 3
    are the engine's steps 2 and 3. The engine's step 1 (100 Hz) is no JX-8P position."""
    return (4, 0, 2, 3)[switch(v)]


def dco_env_cents(v):
    """DCO-1 or DCO-2 ENV, 0..127, as the pitch envelope's depth in cents at full envelope, as
    PG-8X 2.0.13 plays it: 24.8 cents a step less 13 from byte 2 (3137 at 127; within 1.5 cents of
    PG-8X's on both DCOs), byte 1 its own 4.72 (#328: the line would give 11.8), 0 at 0."""
    return (0, 5)[v] if v < 2 else rnd(24.8 * v - 13)


def tune_semis(v):
    """DCO TUNE, 0..127, in semitones -12..+12. Inferred, not documented (docs/patches.md): value >> 2
    with a dead band of four steps (56..71) at 0, so the factory tones' fifths (FAT FIFTH 97, ORGAN 1
    96) are fifths and their unisons (LO STRINGS 66 / 60, PIPE ORGAN 58 / 58) are unisons."""
    step = v >> 2
    if step < 14:
        return max(step - 14, -12)
    if step > 17:
        return min(step - 17, 12)
    return 0


def pitch_semis(rng, v):
    """Range (16' 8' 4' 2') and tune as semitones from 8'."""
    return 12 * (switch(rng) - 1) + tune_semis(v)


def octave_and_semis(total):
    """Semitones from 8' (-36..+36) as engine octave (-2..+2) and semitones (-12..+12): whole
    octaves go to the octave, so a tune of -12 on 8' becomes 16'."""
    octave = max(-2, min(2, (total + 6) // 12))
    return octave, total - 12 * octave


def fine_cents(v):
    """DCO-2 FINE, 0..127, in cents. PG-8X centers FINE at 67, about 100 cents over 0..127 (#256,
    measured on PG-8X 3.0: -54.2 at 0, -4.5 at 64, +45.7 at 127 re A440, with DCO-1 itself 1.5 flat
    there)."""
    return rnd((v - 67) * 100 / 127)


def lfo_rate_centihz(v):
    """LFO RATE, 0..127, in hundredths of a Hz. PG-8X 2.0.13: 0.537 Hz at 64, x 2.664 every 16 steps
    (25.4 Hz at 127), all the way down: measured flip to flip on a square LFO, 1.072 centi-Hz at 0, 1.730 at
    8, 2.847 at 16, 4.645 at 24 (a period of 93 s at 0; the 0.050 Hz once read at 16, and the floor at 5
    centi-Hz from it, were wrong). The engine takes whole centi-Hz, so the slow end rounds (1 at 0, 7 % slow;
    2 at 8, 16 % fast)."""
    return max(1, rnd(53.7 * 2.664 ** ((v - 64) / 16)))


def lfo_pitch_cents(v):
    """DCO-1 or DCO-2 LFO, 0..127, as the vibrato's peak in cents (#58). PG-8X 2.0.13: linear, 4.72
    cents of peak per step (599 cents at 127), the same law for both. #330: the 2..98 % spread read
    4.5 a step, but it reads a triangle's peak about 0.95 low; the same measure on ours read 0.952 of
    PG-8X's at bytes 32, 64, 127."""
    return rnd(4.72 * v)


def to_engine(tone):
    """One tone's engine values: {field name: value}, field names as in firmware/patches.h."""
    p = tone.params
    e = {
        "OSC1_WAVE": WAVE[switch(p[DCO1_WAVE])],
        "OSC2_WAVE": WAVE[switch(p[DCO2_WAVE])],
    }
    for n in (1, 2):
        e["OSC%d_PULSE_WIDTH_PCT" % n] = 25 if e["OSC%d_WAVE" % n] == 1 else 50
    # each DCO plays its own range and tune: octave plus coarse semitones (#108)
    e["OSC1_OCTAVE"], e["OSC1_COARSE_SEMIS"] = octave_and_semis(pitch_semis(p[DCO1_RANGE], p[DCO1_TUNE]))
    e["OSC2_OCTAVE"], e["OSC2_COARSE_SEMIS"] = octave_and_semis(pitch_semis(p[DCO2_RANGE], p[DCO2_TUNE]))
    e["OSC2_FINE_CENTS"] = fine_cents(p[DCO2_FINE])
    # The mixer sums the DCOs, each at its level byte over 127. MIX ENV adds depth x envelope to
    # DCO-2's byte (inverted: takes it away), clamped to 0..127: PG-8X 2.0.13, measured (#102).
    l1, l2 = p[MIX_DCO1], p[MIX_DCO2]
    src, sign = env_mode(p[MIX_ENV_MODE])
    e["OSC1_LEVEL_PERMILLE"], e["OSC2_LEVEL_PERMILLE"] = permille(l1), permille(l2)
    e["OSC_MIX_ENV_PERMILLE"] = sign * permille(p[MIX_ENV])
    e["OSC_MIX_ENV_SOURCE"] = 1 if src == ENV2 else 0     # envelope 2, apart from a gate (#63)
    xmod = switch(p[DCO_XMOD])
    e["OSC_SYNC"] = 1 if xmod in (1, 2) else 0
    e["XMOD_AM"] = 1 if xmod in (2, 3) else 0
    e["HIGHPASS_STEP"] = hpf_step(p[HPF])
    e["SETTING_GLIDE"] = 1                  # levels, filter and LFO depths glide as PG-8X's (#146)
    # PG-8X's key follow pivots at C2 and the engine's at C4: the cutoff setting is FREQ plus the
    # key's knob steps from C2 to C4, on the curve, so every note gets PG-8X's cutoff (#95, #253)
    e["FILTER_CUTOFF_CENTS"] = cutoff_cents(p[VCF_FREQ] + 2 * key_steps(p[VCF_KEY]))
    e["FILTER_RESONANCE_PERMILLE"] = resonance_permille(p[VCF_RES])
    e["FILTER_KEY_TRACK_PERMILLE"] = key_track_permille(p[VCF_KEY])
    # the amp settings run ENV-2; VCA MODE GATE (0-63) makes the VCA the engine's gate (#63: up in
    # 1 ms, down on PG-8X's 0.6 ms), and envelope 2 then runs apart from it for what names it
    a, d, s, r = env(p, ENV2)
    # ENV KEY (#60): the times shorten above C2 by its position's share of an octave an octave (PG-8X 2.0.13)
    e["AMP_KEY_FOLLOW_PERMILLE"] = key_follow_permille(p[ENV2_KEY])
    e.update(AMP_ATTACK_MS=a, AMP_DECAY_MS=d, AMP_SUSTAIN_PERMILLE=s, AMP_RELEASE_MS=r,
             AMP_GATE=1 if p[VCA_MODE] < 64 else 0)
    # the engine's envelope 1 runs ENV-1's own times (#59), and envelope 2 ENV-2's
    src, sign = env_mode(p[VCF_ENV_MODE])
    a, d, s, r = env(p, ENV1)
    e["FILTER_ENV_KEY_FOLLOW_PERMILLE"] = key_follow_permille(p[ENV1 + 4])
    e.update(FILTER_ENV_ATTACK_MS=a, FILTER_ENV_DECAY_MS=d, FILTER_ENV_SUSTAIN_PERMILLE=s,
             FILTER_ENV_RELEASE_MS=r,
             FILTER_ENV_SOURCE=1 if src == ENV2 else 0,                   # as MIX ENV's
             FILTER_ENV_AMOUNT_CENTS=sign * filter_env_cents(p[VCF_ENV]))
    e["LFO_WAVE"] = LFO_WAVE[switch(p[LFO_WF])]
    e["LFO_RATE_CENTIHZ"] = lfo_rate_centihz(p[LFO_RATE])
    e["LFO_DELAY_MS"] = permille(p[LFO_DELAY])  # ms: PG-8X 2.0.13 (#384); the fade takes twice that
    e["LFO_PITCH_CENTS"] = lfo_pitch_cents(p[DCO1_LFO])
    e["LFO_PITCH_OSC2_CENTS"] = lfo_pitch_cents(p[DCO2_LFO])
    e["CHORUS_MODE"] = min(switch(p[CHORUS]), 2)
    e["AMP_DYNA"] = switch(p[VCA_DYNA])         # the DYNAMICS curve (engine/dyna.c), as PG-8X plays it
    # DCO ENV (#58, #328): dco_env_cents at full envelope, linear in the envelope, the same on
    # every key; each moves its own oscillator
    src, sign = env_mode(p[DCO_ENV_MODE])
    for n, byte in ((1, DCO1_ENV), (2, DCO2_ENV)):
        e["PITCH_ENV_OSC%d_CENTS" % n] = sign * dco_env_cents(p[byte])
    e["PITCH_ENV_SOURCE"] = 1 if src == ENV2 else 0   # as MIX ENV's
    e["PITCH_ENV_DYNA"] = switch(p[DCO_DYNA])     # the engine's DYNAMICS curve (engine/dyna.c)
    e["OSC_MIX_ENV_DYNA"] = switch(p[MIX_DYNA])  # the MIX ENV depth times the DYNAMICS share
    # VCF LFO (#172): 43 cents a step at full LFO, each way, summed before the cutoff curve as PG-8X
    # 2.0.13 does (its swing grows with VCF FREQ). #98 read 0.37 st a step; the match harness on 25ff44a
    # (FREQ 64 and 80, bytes 16..64) read PG-8X's swing 1.16 times 37 cents a step's, with VCF ENV
    # matched there, so the scale is the LFO's own
    e["LFO_CUTOFF_CENTS"] = rnd(43 * p[VCF_LFO])
    e["FILTER_ENV_DYNA"] = switch(p[VCF_DYNA])    # the engine's DYNAMICS curve (engine/dyna.c)
    e["AMP_LEVEL_PERMILLE"] = amp_level_permille(p[VCA_LEVEL])
    return e


# The attack times are unsigned 16-bit ms (PG-8X's ATTACK 127 is 38.84 s, past int16's 32767, #437): the patch
# table, the device table and the patch store carry them so, and read them back with patch_value, JX8P_AT_U and
# store_decode's unsigned read
ATTACK_FIELDS = ("AMP_ATTACK_MS", "FILTER_ENV_ATTACK_MS")
UNSIGNED_TABLES = ("JX8P_ATTACK_MS",)


# The per-byte curves the device's converter (firmware/jx8p.c) reads from tables: (C name, the
# function, what it gives). The rest of to_engine is switches and integer sums, written there again.
DEVICE_TABLES = (
    ("JX8P_ATTACK_MS", attack_ms, "ENV ATTACK as ms (attack_ms)"),
    ("JX8P_DECAY_MS", decay_ms, "ENV DECAY as tau in ms (decay_ms)"),
    ("JX8P_RELEASE_MS", release_ms, "ENV RELEASE as tau in ms (release_ms)"),
    ("JX8P_PERMILLE", permille, "a knob as 0..1000: levels, sustain, MIX ENV, VCF LFO, LFO DELAY ms"),
    ("JX8P_AMP_LEVEL", amp_level_permille, "VCA LEVEL as per mille (amp_level_permille)"),
    ("JX8P_RESONANCE", resonance_permille, "VCF RES as per mille (resonance_permille)"),
    ("JX8P_KEY_TRACK", key_track_permille, "VCF KEY as the key track (key_track_permille)"),
    ("JX8P_FILTER_ENV", filter_env_cents, "VCF ENV as linear cents (filter_env_cents)"),
    ("JX8P_DCO_ENV", dco_env_cents, "DCO ENV as cents (dco_env_cents)"),
    ("JX8P_LFO_RATE", lfo_rate_centihz, "LFO RATE as 1/100 Hz (lfo_rate_centihz)"),
    ("JX8P_LFO_PITCH", lfo_pitch_cents, "DCO LFO as vibrato cents (lfo_pitch_cents)"),
    ("JX8P_FINE", fine_cents, "DCO-2 FINE as cents (fine_cents)"),
    ("JX8P_KEY_FOLLOW", key_follow_permille, "ENV KEY as the key follow per mille (key_follow_permille)"),
)


def emit_jx8p_tables_h():
    """firmware/jx8p_tables.h: DEVICE_TABLES, each byte 0..127's value."""
    out = ["/* The JX-8P converter's per-byte curves for the device (firmware/jx8p.c), each byte 0..127's",
           " * value. Generated by tools/jx8p.py (DEVICE_TABLES): do not edit, run `make generate`.",
           " * Each is stored + JX8P_BIAS, as the patch table's (firmware/patches.h PATCH_BIAS): two small",
           " * negative int16s side by side make a word fm1-dock rejects as a ROM address (0xFFCxxxxx). */",
           "#ifndef FM1_8P_JX8P_TABLES_H",
           "#define FM1_8P_JX8P_TABLES_H",
           "#include <stdint.h>",
           "",
           "#define JX8P_BIAS 32768",
           "/* table t's value at byte i */",
           "#define JX8P_AT(t, i) ((int32_t)(t)[i] - JX8P_BIAS)",
           "/* the same for a table of unsigned 16-bit values (the attack times, 0..65535 ms, #437) */",
           "#define JX8P_AT_U(t, i) ((int32_t)(uint16_t)((t)[i] - JX8P_BIAS))",
           ""]
    for name, fn, what in DEVICE_TABLES:
        vals = [fn(v) for v in range(128)]
        if name in UNSIGNED_TABLES:
            assert all(0 <= x <= 65535 for x in vals), name
        else:
            assert all(-32768 <= x <= 32767 for x in vals), name
        assert not any(0xFFC0 <= (x + 32768) & 0xFFFF <= 0xFFCF for x in vals), name   # never a ROM-address word
        out.append("/* %s */" % what)
        out.append("static const uint16_t %s[128] = {" % name)
        for i in range(0, 128, 16):
            out.append("    " + ", ".join(str((x + 32768) & 0xFFFF) for x in vals[i:i + 16]) + ",")
        out.append("};")
        out.append("")
    out.append("#endif")
    return "\n".join(out) + "\n"


def generate(syx_path):
    """firmware/patches.c's text from the dump at syx_path."""
    with open(syx_path, "rb") as f:
        data = f.read()
    tones = parse_syx(data, syx_path)
    if len(tones) != 32:
        raise ValueError("%s: %d tones, not 32" % (syx_path, len(tones)))
    return emit_c(tones, "data/" + os.path.basename(syx_path), hashlib.sha256(data).hexdigest())


def main(argv):
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if len(argv) > 1 and argv[1] == "gen":      # make generate: every file the param list makes
        for rel, text in generated_params().items():
            with open(os.path.join(root, rel), "w") as f:
                f.write(text)
            print("wrote", rel)
        argv = argv[:1]                         # and patches.c, as below
    syx = argv[1] if len(argv) > 1 else os.path.join(root, "data", "jx8p-factory-1-32.syx")
    out = argv[2] if len(argv) > 2 else os.path.join(root, "firmware", "patches.c")
    text = generate(syx)                    # first: a refused dump leaves the old table
    with open(out, "w") as f:
        f.write(text)
    print("wrote", out)


if __name__ == "__main__":
    main(sys.argv)
