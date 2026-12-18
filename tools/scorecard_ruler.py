"""scorecard_ruler.py - the scorecard's ruler (#447): what scores one of fm1-8p's tones against PG-8X 2.0.13's
render of the same MIDI (the measures, SECTIONS, score_tone, ruler_noise), the history rows' SCHEMA, and what
makes two rows comparable. tools/scorecard.py is the run (the reference checks, renders, cache, history and
report); a probe or the match harness imports this module alone, so every figure comes from one ruler. Needs
numpy and scipy.

Quiet sections (s10): our renders are int16, so each spectral section scores PG-8X's side at our level in
int16 too, and our 16-bit floor isn't read as timbre. The other side of that: in a section under about
-55 dBFS, a difference counts only down to that floor. A band has to stand about 10 dB over it to count
near fully, so a low score there means a match above the floor, not in the detail under it. PG-8X's
float tail under one step, where our idle engine reads exact 0, floors to 0 or -1 on its side. That
reads 1.5-6 dB in bands 55-60 dB down, about 0.1 dB on the section (AGOGO BELL's chord: 1.47 s9, 1.58 s10).

Beat phase (s12, #382): two detuned DCOs beat slower than a section is long, so one render's score reads
where in that beat the note started, not the tone (one build with only DCO-2's start moved swung POLY
BRASS v40 1.62 .. 6.73 dB). Each tone is rendered at 8 DCO-2 start offsets an eighth of a cycle apart
(fm1-8p-render -o) and every figure is read from their power averaged: the band levels, the air share,
the loudness, the envelope the timings read and the spectrum the pitch reads. That is the tone's expected
spectrum under a random start: the beat's cross term cancels for its first 7 harmonics, so the score no
longer depends on the start (scored from offsets 0, 2/16 .. 14/16 against 1/16 .. 15/16, the factory
bank's sections agree within 0.21 dB). A reference can be several draws in the same way (manifest
shifts_ticks: the scorecard MIDI that many ticks late, 960 a second, its files NN.wav, NN-1.wav ..); PG-8X's
DCOs run free, so a later start meets them at another beat phase. With one draw the PG-8X side is that one
draw, beat and all; with one draw on both sides every figure is s11's.

Clock phase (s13, #392): what runs on the clock from the render's start (the chorus's LFO, the LFO, on both
sides) also meets a section at a phase set by when the MIDI starts. Against a reference of several draws,
ours render at the same leads, 4 DCO-2 offsets at each (scorecard_cmd.draw_plan): averaged over 16 leads
PG-8X's chorus was at 16 phases and ours at one, so the chorus tones scored 0.56 dB further on v7 than v6
while the others moved -0.05. One draw (v6) reads as s12."""
import hashlib
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scorecard_cmd  # noqa: E402

import numpy as np  # noqa: E402
from scipy import signal  # noqa: E402

SCHEMA = 15  # history rows: bump when a field changes meaning (2: timings sample-accurate, on the high note;
             # 3: spectral and air floored 60 dB under the loudest band, so int16's floor isn't a difference;
             # 4: the MIDI starts 0.25 s in, past PG-8X's start-up burst and glide, #163;
             # 5: the phrase sections start 130 ms past their note on, past PG-8X's onset thump, #146;
             # 6: the reference has PG-8X's SELFNOISE at 0, v5, #247;
             # 7: both 5 and 6, merged;
             # 8: no pitch for a ring or cross-mod tone without sync (it has none), #253;
             # 9: the air gap takes PG-8X's side at our level in int16, so our 16-bit floor isn't air, #299;
             # 10: so does each spectral section, so the floor isn't timbre either;
             # 11: the phrase notes are 0.7 s, so every section reads 0.5 s or more; the reference is v6;
             # 12: every figure over draws, power averaged: ours at 8 DCO-2 start offsets, PG-8X's at its
             #     reference's shifts, so a slow beat's start phase isn't scored, #382;
             # 13: ours render each of the reference's K leads with 4 DCO-2 offsets (4K draws, draw_plan), so
             #     what runs on the clock (the chorus's LFO, the LFO) meets PG-8X's phases; v6 reads as s12, #392;
             # 14: a band at 31.5 Hz in the low section, so its fundamental, C1, is read, not only its skirt, #326;
             # 15: ours render at the device's 4 voices, not 6, so each note plays at the device's level; the
             #     reference stays PG-8X at 6 voices, its fewest, #466)
FLOOR_DB = 60.0   # bands (and the air share) this far under the loudest band count as silent

SR = scorecard_cmd.SR

# BS.1770 K-weighting at 48 kHz: a high shelf, then a high pass
_K1 = ([1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585])
_K2 = ([1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621])


def mono(x):
    x = np.asarray(x, dtype=np.float64)
    return x.mean(axis=1) if x.ndim == 2 else x


def draws(x):
    """A render, or several of one tone (s12, #382), as [(samples, shift s)]: one array is one draw at
    shift 0; a list holds arrays (shift 0) or (array, shift) pairs, a draw whose MIDI starts `shift` s
    late. Every figure is read from the draws' power averaged over them, so a slow beat's cross term
    cancels when the draws spread its start phase."""
    if isinstance(x, np.ndarray):
        return [(x, 0.0)]
    return [(d, 0.0) if isinstance(d, np.ndarray) else (np.asarray(d[0]), float(d[1])) for d in x]


def aligned(x):
    """Each draw from its own shift on, cut to the shortest: [samples], time 0 at the MIDI's start."""
    xs = [np.asarray(d)[int(round(sh * SR)):] for d, sh in draws(x)]
    n = min(len(d) for d in xs)
    return [d[:n] for d in xs]


def cuts(x, a, b):
    """Each draw's samples from a to b s past its MIDI's start, all as long as one cut at shift 0."""
    n = int(b * SR) - int(a * SR)
    return [np.asarray(d)[int(a * SR) + int(round(sh * SR)):][:n] for d, sh in draws(x)]


def lufs(x):
    """Loudness, LUFS: BS.1770 K-weighting, ungated, over the whole signal (mono); over several draws,
    of their mean power."""
    ms = [np.mean(signal.lfilter(*_K2, signal.lfilter(*_K1, mono(d))) ** 2) for d in aligned(x)]
    return -0.691 + 10 * np.log10(np.mean(ms) + 1e-20)


def loudness_gap(ours, pg):
    """Ours minus PG-8X, in LU."""
    return lufs(ours) - lufs(pg)


_BANDS = 1000 * 2 ** (np.arange(-15, 10) / 3)   # 1/3-octave centers, 31.5 Hz .. 8 kHz: C1, the low
                                                # section's fundamental (32.7 Hz), has its own (s14, #326)
_C1_BAND = ("low",)   # the sections that play C1, so count its band (s14): elsewhere the band holds a
                      # tone's sub-audible content (RES BELL's high note's 18 Hz skirt) or moves the floor
                      # (PSYCHMELLO's), not the note; those keep the grid from 39.4 Hz


_NO_C1 = _BANDS[1:]   # the grid from 39.4 Hz: every other section's, and any caller's that names none


def section_bands(section):
    """The band centers section SECTION is scored over."""
    return _BANDS if section in _C1_BAND else _NO_C1


def power_spectrum(x):
    """The Hann-windowed power spectrum (mono) and its frequencies; over several draws (cuts of one
    length), their mean."""
    xs = [mono(d) for d, _ in draws(x)]
    sp = np.mean([np.abs(np.fft.rfft(d * np.hanning(len(d)))) ** 2 for d in xs], axis=0)
    return sp, np.fft.rfftfreq(len(xs[0]), 1 / SR)


def band_levels(x, bands=_BANDS):
    """dB per 1/3-octave band of BANDS (Hann-windowed power spectrum; over several draws, their mean
    power)."""
    sp, f = power_spectrum(x)
    floor = 1e-12 * sp.sum() + 1e-30   # relative, so a level change moves every band alike
    return np.array([10 * np.log10(sp[(f >= c * 2 ** (-1 / 6)) & (f < c * 2 ** (1 / 6))].sum() + floor)
                     for c in bands])


def _floored(levels):
    """Band levels with everything more than FLOOR_DB under the loudest band raised to that floor: our
    renders are int16 (as the device's output is) and PG-8X's float, so a band near silence would
    otherwise read the 16-bit floor against PG-8X's nothing. That floor is real, but it isn't timbre."""
    return np.maximum(levels, levels.max() - FLOOR_DB)


def spectral_distance(ours, pg, bands=_NO_C1):
    """RMS of the band level differences over BANDS after taking their median out (level-matched), dB;
    each side's bands floored FLOOR_DB under its loudest."""
    d = _floored(band_levels(ours, bands)) - _floored(band_levels(pg, bands))
    d -= np.median(d)
    return float(np.sqrt(np.mean(d ** 2)))


def envelope_db(x, period_s):
    """Level in dB per sample: the Hilbert magnitude, RMS-smoothed over two periods of the note, so the
    waveform's own ripple cancels (frame RMS shorter than a period reads crossings late); over several
    draws, their mean power, each from its MIDI's start."""
    n = max(1, int(round(2 * period_s * SR)))
    k = np.ones(n) / n
    p = np.mean([np.convolve(np.abs(signal.hilbert(mono(d))) ** 2, k, mode="same") for d in aligned(x)], axis=0)
    return 10 * np.log10(p + 1e-24)


def decay_ms(x, onset, end, f0, drop, skip=0.03):
    """ms the level takes to fall `drop` dB, from `skip` s after the note's onset (past PG-8X's onset burst);
    None if it doesn't get there before `end` s."""
    db = envelope_db(x, 1.0 / f0)
    i0 = int((onset + skip) * SR)
    below = np.nonzero(db[i0:int(end * SR)] < db[i0] - drop)[0]
    return float(below[0] * 1000.0 / SR) if len(below) else None


def release_ms(x, off, end, f0, drop):
    """ms from note-off until the level is `drop` dB below its median over the 20 ms before it; None if it
    doesn't get there before `end` s."""
    db = envelope_db(x, 1.0 / f0)
    i = int(off * SR)
    ref = float(np.median(db[i - int(0.02 * SR):i]))
    below = np.nonzero(db[i:int(end * SR)] < ref - drop)[0]
    return float(below[0] * 1000.0 / SR) if len(below) else None


AIR_HZ = 6300.0


def air_db(x):
    """Energy above AIR_HZ as a share of the whole, dB, floored at -FLOOR_DB (see _floored); over several
    draws, of their mean power."""
    sp, f = power_spectrum(x)
    return max(10 * np.log10(sp[f >= AIR_HZ].sum() / (sp.sum() + 1e-30) + 1e-30), -FLOOR_DB)


def as_ours_int16_draws(pg, ours, clip=True):
    """as_ours_int16 for PG's draws, all at one gain: their mean power to OURS' draws' mean power."""
    po = np.mean([np.mean(mono(d) ** 2) for d, _ in draws(ours)])
    pp = np.mean([np.mean(mono(d) ** 2) for d, _ in draws(pg)])
    return [(_on_int16(d, np.sqrt(po / (pp + 1e-30)), clip), sh) for d, sh in draws(pg)]


def _on_int16(pg, g, clip):
    """PG at gain G on 16 bits as output.c's to_int16 puts it, scaled back (as_ours_int16)."""
    pg = np.asarray(pg, dtype=np.float64)
    if g <= 0:
        return pg
    q = np.floor(pg * g * 32768)
    return (np.clip(q, -32768, 32767) if clip else q) / 32768 / g


def as_ours_int16(pg, ours, clip=True):
    """PG-8X's float render as ours would carry it: scaled to our RMS, put on 16 bits per channel as
    output.c's to_int16 does (floored, clipped to -32768..32767; read back over 32768), and scaled back. Our renders are int16, as the device's output is, so a quiet section has the 16-bit floor's
    hiss in it; scored against this, the floor is on both sides (#299). With clip False it is floored but
    not clipped: at our RMS PG-8X's peaks can pass full scale where ours don't, and clipped they'd gain
    harmonics neither render has (the spectral sections, s10)."""
    g = np.sqrt(np.mean(mono(ours) ** 2) / (np.mean(mono(pg) ** 2) + 1e-30))
    return _on_int16(pg, g, clip)


def air_gap(ours, pg):
    """Ours' air minus PG-8X's, dB: + means more energy up there than PG-8X has. PG-8X's side is taken as
    it would be at our level in int16 (as_ours_int16), so the 16-bit floor isn't read as air (#299)."""
    return float(air_db(ours) - air_db(as_ours_int16_draws(pg, ours)))


_GRID = 30 * 2 ** (np.arange(0, 1200 * np.log2(8000 / 30), 5) / 1200)   # 5-cent steps, 30 Hz .. 8 kHz


def _logspec(x):
    sp, f = power_spectrum(x)
    sp = np.sqrt(sp)
    v = np.log1p(np.interp(_GRID, f, sp) / (sp.max() + 1e-12) * 1000)
    return v - v.mean()


def pitch_cents(ours, pg, span=200):
    """The shift (cents, 5-cent steps, within +-span) that best lines up ours' spectrum on PG-8X's;
    + means ours is sharp."""
    a, b = _logspec(pg), _logspec(ours)
    best, arg = -np.inf, 0
    for k in range(-span // 5, span // 5 + 1):
        c = np.dot(a[:len(a) - k], b[k:]) if k >= 0 else np.dot(a[-k:], b[:len(b) + k])
        if c > best:
            best, arg = c, k
    return arg * 5.0


# The scorecard MIDI's sections (tools/gate_midi.py score()), seconds; each starts 130 ms or more past
# its note on. PG-8X puts a sub-230 Hz thump near -32 dBFS on every note on, a voice's first or not,
# that dies down over about 120 ms (#146); our engine has none, so a section inside it reads a gap in
# the lows that isn't timbre
SECTIONS = {"chord": (0.55, 3.15), "v110": (4.38, 4.95), "v60": (5.18, 5.75), "v90": (5.98, 6.55),
            "v40": (6.78, 7.35), "low": (8.05, 9.35), "high": (10.25, 11.25)}
HIGH = (9.95, 11.35, 1046.50)   # the high C6: onset, note-off (s), f0 (Hz): about 1 ms a period


def _cut(x, a, b):
    """The draws' cuts from a to b s, mono, as draws at shift 0."""
    return [mono(c) for c in cuts(x, a, b)]


def _gap(a, b):
    return None if a is None or b is None else a - b


def score_tone(ours, pg, harmonic=True):
    """One tone, ours against PG-8X's render of the same MIDI: loudness gap (LU), spectral distance per
    section and its mean (dB), the high note's decay (to -20 dB, from 30 ms after onset) and release (to
    -40 dB after note-off) gaps (ms, ours minus PG-8X; None where either never falls that far), the
    pitch offset of the held low and high notes (cents; None unless `harmonic`: a ring or cross-mod tone
    has no single pitch and reads nonsense, s8), and the chord's air gap (dB). The spectral sections and
    the air gap take PG-8X's side as it would be at our level in int16 (as_ours_int16), so a quiet
    section's 16-bit floor isn't read as timbre (s10) or air (s9)."""
    spec = {}
    for k, (a, b) in SECTIONS.items():   # PG-8X's side at our level in int16, per channel (s10)
        o, p = cuts(ours, a, b), cuts(pg, a, b)
        spec[k] = round(spectral_distance(o, as_ours_int16_draws(p, o, clip=False), section_bands(k)), 2)
    return {
        "loudness_gap_lu": round(loudness_gap(ours, pg), 2),
        "spectral_db": spec,
        "spectral_db_mean": round(float(np.mean(list(spec.values()))), 2),
        "timing_gap_ms": {
            "high_decay20": _gap(decay_ms(ours, HIGH[0], HIGH[1], HIGH[2], 20), decay_ms(pg, HIGH[0], HIGH[1], HIGH[2], 20)),
            "high_release40": _gap(release_ms(ours, HIGH[1], HIGH[1] + 2.5, HIGH[2], 40),
                                   release_ms(pg, HIGH[1], HIGH[1] + 2.5, HIGH[2], 40))},
        "pitch_cents": {k: pitch_cents(_cut(ours, *SECTIONS[k]), _cut(pg, *SECTIONS[k])) if harmonic else None
                        for k in ("low", "high")},
        "air_gap_db": round(air_gap(_cut(ours, *SECTIONS["chord"]), _cut(pg, *SECTIONS["chord"])), 2),
    }


NOISE_SHIFT_S = 0.01


def ruler_noise(pg):
    """Each section's spectral distance between PG's render and itself NOISE_SHIFT_S later (dB): what the
    ruler reads from a change that small, which isn't timbre (s11); over PG's draws, power averaged."""
    later = [(d, sh + NOISE_SHIFT_S) for d, sh in draws(pg)]
    return {k: round(spectral_distance(cuts(pg, a, b), cuts(later, a, b), section_bands(k)), 2)
            for k, (a, b) in SECTIONS.items()}


def read_wav(path):
    from scipy.io import wavfile
    sr, a = wavfile.read(path)
    if sr != SR:
        raise SystemExit(f"scorecard: {path}: {sr} Hz, not {SR}")
    a = a.astype(np.float64) / (32768.0 if a.dtype.kind == "i" else 1.0)
    return a


def lead_seconds(lead):
    """A lead of LEAD ticks, in seconds."""
    import gate_midi
    return lead / gate_midi.TPS


def score_files(ours, pg, pg_shifts, plan, harmonic=True):
    """One tone's score from its draws' wav files: OURS (one a draw of PLAN, scorecard_cmd.draw_plan: lead
    ticks, DCO-2 offset) against PG (one a lead of PG_SHIFTS ticks); HARMONIC as score_tone. Returns
    {"score", "ruler_noise_db"} as the cache keeps it (through JSON), so a read-back score is the same."""
    pg = [(read_wav(p), lead_seconds(t)) for p, t in zip(pg, pg_shifts)]
    ours = [(read_wav(p), lead_seconds(t)) for p, (t, _) in zip(ours, plan)]
    got = {"score": score_tone(ours, pg, harmonic=harmonic), "ruler_noise_db": ruler_noise(pg)}
    return json.loads(json.dumps(got))


def ref_id(manifest):
    """A reference's identity in the history rows: the scorecard MIDI's sha256, its first 12 digits."""
    return manifest["midi_sha256"][:12]


def comparable(row, ref, bank="factory", tones=None, voices=scorecard_cmd.HEADLINE_VOICES):
    """Whether history row ROW is a tone row comparable with a run against reference REF (ref_id) of BANK on
    the tone set TONES (None: the whole bank), ours at VOICES voices: the same SCHEMA, reference, bank, tone
    set and voice count. A row without "bank" (written before banks) is the factory bank; one without
    "voices" (s15 before #484) is at 4. A row on another ruler is never comparable."""
    want = sorted(set(tones)) if tones else None
    return (row.get("kind") == "tone" and row.get("schema") == SCHEMA and row.get("ref") == ref
            and row.get("bank", "factory") == bank and row.get("tones") == want
            and row.get("voices", scorecard_cmd.HEADLINE_VOICES) == voices)


def ruler_id():
    """This module's source and scorecard_cmd.py's (the rate and render command it reads), hashed: a cached
    score holds only while the ruler that made it is the same."""
    h = hashlib.sha256()
    for f in (os.path.abspath(__file__), os.path.abspath(scorecard_cmd.__file__)):
        with open(f, "rb") as fh:
            h.update(fh.read())
    return h.hexdigest()
