#!/usr/bin/env python3
"""#468's check of a pattern built with the panel keys on fm1-emu and played (tools/fm1-build.sh
emu-pattern).

The run turns to ORGAN 2, writes PLAN's 8 steps with step record (REC: the keys sound as they are written), sets the
length to 8, presses PLAY at PLAY ms and again (stop) at STOP ms. This checks the audio of the loops:
each sounding step starts where the tempo puts it (STEP_MS apart, within TOL_MS) at its pitch, the
rest is silent, the tie holds the step before it without a new onset, the loop repeats, and the log
shows the module ready, 0 overruns and no FAULT. Tolerances, not exact samples: a key or PLAY press
is taken between audio blocks, so a start can be late by a block.

usage: emu_pattern.py LOG WAV FIRST_KEY_MS PLAY_MS STOP_MS     (exit 1 with what failed)
Log times are the host's ms; the audio starts later (the boot), so the first written key's onset, at
FIRST_KEY, ties the two clocks together. The patch is ORGAN 2 (see SOUNDS_AT)."""
import math
import re
import struct
import sys
import wave

# The pattern the run writes (tools/fm1-build.sh EMU_PATTERN_KEYS), each step's kind and pitches (Hz)
C4, E4, G4, A4, C5 = 261.63, 329.63, 392.00, 440.00, 523.25
PLAN = [("note", (C4,)), ("note", (E4,)), ("chord", (C4, E4, G4)), ("rest", ()),
        ("note", (G4,)), ("tie", ()), ("note", (A4,)), ("note", (C5,))]
SOUNDS_AT = 0.5                         # the patch, ORGAN 2, sounds a key an octave below its name: its DCO-1
                                        # is at 16' (patches.c OSC1_OCTAVE -1: 16' is -1, 8' 0, docs/patches.md) and its
                                        # DCO-2 at level 0
NOTES = sorted({hz[0] * SOUNDS_AT for kind, hz in PLAN if kind == "note"})
STEP_MS = 125                           # a 16th at 120.0 BPM (firmware/seq.h SEQ_TEMPO_DEF, SEQ_PPQ)
LOOP_MS = STEP_MS * len(PLAN)
BLOCK_FRAMES, BLOCK_FS = 256, 44100     # fm1-dock's audio block (firmware/src/platform.c HALF_FRAMES, FS)
TOL_MS = 2 * BLOCK_FRAMES * 1000 / BLOCK_FS     # 11.6 ms: a start late by a block, and the onset's own rise
START_TOL_MS = 4 * BLOCK_FRAMES * 1000 / BLOCK_FS   # 23.2 ms: PLAY taken a block late, and step 1 a block in
ONSET = 200                             # a 1 ms peak above this (of 32767) can be an onset ...
RISE = 4                                # ... when it is this many times the peak 3..6 ms before it
REFRACTORY_MS = 40                      # one onset per note: none again this soon
CENTS = 50                              # a step's pitch within this of the plan's (one of NOTES)
PITCH_FROM_MS, PITCH_TO_MS = 10, 50     # the window after an onset the pitch is read from
MIN_SCORE = 0.5                         # a note's best period must repeat at least this well (1 = exactly)


def _left(path):
    with wave.open(path, "rb") as w:
        fs, ch, n = w.getframerate(), w.getnchannels(), w.getnframes()
        data = struct.unpack("<%dh" % (n * ch), w.readframes(n))
    return fs, data[::ch]


def _peaks(s, fs):
    """Each 1 ms's peak level."""
    n = len(s) * 1000 // fs
    return [max((abs(v) for v in s[i * fs // 1000:(i + 1) * fs // 1000]), default=0) for i in range(n)]


def _onsets(env):
    """The ms of each onset: a peak over ONSET that rose RISE-fold within the last few ms."""
    out, last = [], -REFRACTORY_MS
    for i in range(6, len(env)):
        if env[i] > ONSET and env[i] > RISE * max(env[i - 6:i - 2]) and i - last >= REFRACTORY_MS:
            out.append(i)
            last = i
    return out


def _which(s, fs, at, cands):
    """Which of the pitches `cands` (Hz) s holds from `at` (a frame) on: the one whose period the
    signal repeats at best (normalized autocorrelation), the higher of two within 3 % of the best, as
    a note also repeats at twice its period; None if silent."""
    x = s[at + PITCH_FROM_MS * fs // 1000:at + PITCH_TO_MS * fs // 1000]
    if len(x) < 64 or max(abs(v) for v in x) < ONSET:
        return None
    m = sum(x) / len(x)
    x = [v - m for v in x]
    score = {}
    for f in cands:
        k = round(fs / f)
        a, b = x[:len(x) - k], x[k:]
        den = math.sqrt(sum(v * v for v in a) * sum(v * v for v in b)) or 1.0
        score[f] = sum(p * q for p, q in zip(a, b)) / den
    top = max(score.values())
    if top < MIN_SCORE:
        return None
    return max(f for f in cands if score[f] >= top - 0.03)


def _cents(a, b):
    return abs(1200 * math.log2(a / b))


def check(log_text, wav_path, first_key_ms, play_ms, stop_ms):
    """What is wrong with the run, as a list of sentences ([]: it passed)."""
    bad = []
    if "fm1-8p: ready" not in log_text:
        bad.append("the module never started (no \"fm1-8p: ready\")")
    if "FAULT" in log_text:
        bad.append("a FAULT in the log")
    m = re.search(r"render: last.*?, (\d+) overruns", log_text)
    if not m:
        bad.append("no render meter in the log: the run ended early")
    elif m.group(1) != "0":
        bad.append("%s overruns: the module fell behind real time" % m.group(1))
    fs, s = _left(wav_path)
    env = _peaks(s, fs)
    key = next(iter(_onsets(env)), None)
    if key is None:
        return bad + ["no onset: the written keys never sounded"]

    def ms(t):                          # the log's ms as an index into env (1 ms each)
        return key + t - first_key_ms

    loops = (stop_ms - play_ms) // LOOP_MS
    if loops < 2:
        return bad + ["the run stops after %d loop(s): it needs 2 to show the loop repeats" % loops]
    heard = [t for t in _onsets(env) if ms(play_ms) - TOL_MS <= t <= ms(stop_ms)]
    if not heard or abs(heard[0] - ms(play_ms)) > START_TOL_MS:
        return bad + ["no onset within %.1f ms of PLAY: the pattern never started" % START_TOL_MS]
    t0 = heard[0]
    used = set()
    for k in range(loops):
        found = 0
        for i, (kind, hz) in enumerate(PLAN):
            at = t0 + (k * len(PLAN) + i) * STEP_MS
            near = [t for t in heard if abs(t - at) <= TOL_MS]
            where = "step %d, loop %d" % (i + 1, k + 1)
            if kind in ("rest", "tie"):
                for t in near:
                    used.add(t)
                    bad.append("an onset at the %s (%s, %+d ms)" % (kind, where, t - at))
                late = env[at + 20:at + STEP_MS // 2 - 5]
                if kind == "rest" and late and max(late) > ONSET:
                    bad.append("the rest sounds (%s: peak %d)" % (where, max(late)))
                if kind == "tie" and (not late or min(late) <= ONSET):
                    bad.append("the tie does not hold the step before it (%s)" % where)
                continue
            if not near:
                bad.append("no onset at %s (due %d ms after PLAY)" % (where, at - ms(play_ms)))
                continue
            found += 1
            used.update(near)
            if kind == "note":
                want = hz[0] * SOUNDS_AT
                f = _which(s, fs, near[0] * fs // 1000, NOTES)
                if f is None or _cents(f, want) > CENTS:
                    bad.append("%s: %s, not %.0f Hz" % (where, "no pitch" if f is None else "%.0f Hz" % f, want))
        if not found:
            bad.append("loop %d has no onsets: the pattern did not repeat" % (k + 1))
    for t in heard:
        if t not in used and t < t0 + loops * LOOP_MS:
            bad.append("an onset %d ms after PLAY where no step starts" % (t - ms(play_ms)))
    return bad


def main(argv):
    if len(argv) != 6:
        sys.stderr.write(__doc__)
        return 2
    with open(argv[1]) as f:
        text = f.read()
    first, play, stop = int(argv[3]), int(argv[4]), int(argv[5])
    bad = check(text, argv[2], first, play, stop)
    print("8 steps written from %d ms (note, note, chord, rest, note, tie, note, note), PLAY at %d ms, "
          "stop at %d ms: %d loops of %d ms." % (first, play, stop, (stop - play) // LOOP_MS, LOOP_MS))
    print("Tolerance %.1f ms a step (two %d-frame blocks); each note the closest of the plan's pitches." % (TOL_MS, BLOCK_FRAMES))
    print()
    if bad:
        print("**Failed:**")
        for b in bad:
            print("- " + b)
        return 1
    print("Passed: every step on time at its pitch, the rest silent, the tie held, the loop repeated.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
