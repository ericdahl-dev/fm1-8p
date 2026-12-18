#!/usr/bin/env python3
"""scorecard.py - how close fm1-8p's tones (a bank of tones: the JX-8P factory bank, or another) are to PG-8X
2.0.13 (and, from the parameter match harness, every tone parameter over its range). Needs numpy and scipy.

The PG-8X reference renders live outside this repo (SCORECARD_REF); nothing PG-8X is committed.

The ruler (the measures that score a tone, the schema and what makes two rows comparable) is
tools/scorecard_ruler.py (#447); this module is the run: the reference checks, renders, cache, history and report."""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scorecard_cmd  # noqa: E402

from scorecard_ruler import (  # noqa: E402  (the ruler, #447: its names stay reachable here for older callers)
    SCHEMA, FLOOR_DB, SR, mono, draws, aligned, cuts, lufs, loudness_gap, section_bands, power_spectrum,
    band_levels, spectral_distance, envelope_db, decay_ms, release_ms, AIR_HZ, air_db, as_ours_int16_draws,
    as_ours_int16, air_gap, pitch_cents, SECTIONS, HIGH, score_tone, NOISE_SHIFT_S, ruler_noise, comparable,
    ref_id, ruler_id, read_wav, lead_seconds, score_files,
)

import numpy as np  # noqa: E402


def noise_line(noises):
    """The report's line: each section's ruler noise, its mean over the tones' NOISES."""
    keys = [k for k in SECTIONS if all(k in n for n in noises)]
    return ("ruler noise (PG-8X against itself 10 ms later, dB): " +
            ", ".join(f"{k} {sum(n[k] for n in noises) / len(noises):.2f}" for k in keys))


def tone_row(commit, date, tone, name, score, ref, bank="factory", voices=scorecard_cmd.HEADLINE_VOICES):
    """One history row for one tone of BANK at one commit (schema SCHEMA), ours rendered at VOICES voices
    (#484). A row without "bank" (written before banks) is the factory bank; one without "voices" is at 4."""
    return {"schema": SCHEMA, "kind": "tone", "commit": commit, "date": date, "bank": bank, "voices": voices,
            "tone": tone, "name": name, "ref": ref, **score}


def append_rows(path, rows):
    """Appends one JSON line per row to `path` (created if missing); earlier lines are never rewritten."""
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "a") as fh:
        for r in rows:
            fh.write(json.dumps(r, sort_keys=True) + "\n")


# The match harness (outside this repo) still renders ours at 6 voices, so its param rows stay on the
# 6-voice schema, s14, until it moves to 4; only the tone rows are on SCHEMA (s15, 4 voices, #466/#471).
PARAM_SCHEMA = 14


def param_row(commit, date, result):
    """One history row for one tone parameter, from the match harness's results/NAME.json: its status,
    the worst error per metric (where it is, the unit and tolerance) and the factory tones over tolerance."""
    units = {m["key"]: m for m in result.get("metrics", [])}
    worst = {k: {"err": j.get("err"), "at": j.get("at"), "unit": units.get(k, {}).get("unit"),
                 "tol": units.get(k, {}).get("tol")} for k, j in result.get("judge", {}).items()}
    tones = list(result.get("tones_affected", []))
    return {"schema": PARAM_SCHEMA, "kind": "param", "commit": commit, "date": date, "param": result["name"],
            "group": result.get("group"), "status": result.get("status"), "worst_ratio": result.get("worst_ratio"),
            "worst": worst, "tones_over": len(tones), "tones": tones}


def moved(base, head, eps=0.05):
    """Tones whose spectral mean or loudness gap changed between two runs (lists of tone rows), biggest
    spectral change first. verdict: closer / further (to PG-8X, by the spectral mean; by the loudness gap
    when that alone moved); new / gone for a tone on the head only / the base only (#335: never dropped),
    after the others, by tone, with None for the side it lacks. ValueError for a figure that is not a
    finite number."""
    import math
    base, head = list(base), list(head)          # (read twice: a generator would be empty the second time)
    for r in base + head:            # (a NaN would read as a verdict from the other figure)
        for f in ("spectral_db_mean", "loudness_gap_lu"):
            if isinstance(r[f], bool) or not isinstance(r[f], (int, float)) or not math.isfinite(r[f]):
                raise ValueError(f"tone {r['tone']:02d} {r['name']}: {f} is {r[f]!r}, not a number")
    b = {r["tone"]: r for r in base}
    hs = {h["tone"] for h in head}
    out, sides = [], []
    for h in head:
        r = b.get(h["tone"])
        if r is None:
            sides.append({"tone": h["tone"], "name": h["name"], "spectral_base": None,
                          "spectral_head": h["spectral_db_mean"], "spectral_change": None,
                          "gap_base": None, "gap_head": h["loudness_gap_lu"], "verdict": "new"})
            continue
        ds = h["spectral_db_mean"] - r["spectral_db_mean"]
        dl = abs(h["loudness_gap_lu"]) - abs(r["loudness_gap_lu"])
        if abs(ds) < eps and abs(dl) < eps:
            continue
        key = ds if abs(ds) >= eps else dl
        out.append({"tone": h["tone"], "name": h["name"], "spectral_base": r["spectral_db_mean"],
                    "spectral_head": h["spectral_db_mean"], "spectral_change": ds,
                    "gap_base": r["loudness_gap_lu"], "gap_head": h["loudness_gap_lu"],
                    "verdict": "closer" if key < 0 else "further"})
    for r in base:
        if r["tone"] not in hs:
            sides.append({"tone": r["tone"], "name": r["name"], "spectral_base": r["spectral_db_mean"],
                          "spectral_head": None, "spectral_change": None,
                          "gap_base": r["loudness_gap_lu"], "gap_head": None, "verdict": "gone"})
    return sorted(out, key=lambda m: -abs(m["spectral_change"])) + sorted(sides, key=lambda m: m["tone"])


def moved_table(rows):
    """Markdown: tones moved, for a PR body."""
    lines = ["| tone | spectral dB (base → head) | loudness gap LU (base → head) | |", "|---|---|---|---|"]
    for m in rows:
        lines.append(f"| {m['tone']:02d} {m['name']} | {_fmt(m['spectral_base'], '{:.1f}')} → "
                     f"{_fmt(m['spectral_head'], '{:.1f}')} | "
                     f"{_fmt(m['gap_base'], '{:+.1f}')} → {_fmt(m['gap_head'], '{:+.1f}')} | {m['verdict']} |")
    return "\n".join(lines)


def worst(rows, n=5):
    """The n tones furthest from PG-8X by spectral mean."""
    return sorted(rows, key=lambda r: -r["spectral_db_mean"])[:n]


# ---- the run ----

HERE = os.path.dirname(os.path.abspath(__file__))


def write_midi(work, lead=0):
    """The scorecard MIDI (tools/gate_midi.py score()) in work/midi, every event LEAD ticks (960 a second)
    later when given (a PG-8X draw's, s12); returns its path."""
    import sys
    sys.path.insert(0, HERE)
    import gate_midi
    d = os.path.join(work, "midi")
    os.makedirs(d, exist_ok=True)
    path = os.path.join(d, f"score+{lead}.mid" if lead else "score.mid")
    with open(path, "wb") as fh:
        fh.write(gate_midi.smf(gate_midi.score(), lead=lead))
    return path


def draw_file(tone, j):
    """Draw J's file for TONE in a reference folder (or ours): NN.wav for the first, NN-J.wav after it."""
    return f"{tone:02d}.wav" if j == 0 else f"{tone:02d}-{j}.wav"


def sha256(path):
    import hashlib
    with open(path, "rb") as fh:
        return hashlib.sha256(fh.read()).hexdigest()


def write_manifest(ref, mid, bank=None, shifts_ticks=None):
    """A reference folder's manifest: the MIDI (and bank) it was rendered from, PG-8X's SELFNOISE at 0
    (make_ref.py writes the real one); with SHIFTS_TICKS, a draw per lead (s12: draw_file names them),
    each with its MIDI's sha256 (write_midi with that lead)."""
    man = {"midi_sha256": sha256(mid), "selfnoise": 0}
    if shifts_ticks is not None:
        work = os.path.dirname(os.path.dirname(mid))
        man["shifts_ticks"] = list(shifts_ticks)
        man["midi_sha256s"] = [sha256(write_midi(work, t)) for t in shifts_ticks]
    if bank:
        man["bank_sha256"] = sha256(bank)
    with open(os.path.join(ref, "manifest.json"), "w") as fh:
        json.dump(man, fh)


def tone_args(tree, bank=None):
    """[(tone number, name, render args)] for BANK's tones (default: TREE's factory bank), as TREE's
    converter maps them."""
    import re
    import sys
    sys.path.insert(0, os.path.join(tree, "tools"))
    import jx8p
    names = getattr(jx8p, "PARAM_NAMES", None)   # the param list (#196)
    if names is None:                       # a tree older than the list: its params.c's table
        with open(os.path.join(tree, "engine", "params.c")) as fh:
            names = dict(re.findall(r'\{\s*FM_PARAM_(\w+)\s*,\s*"([^"]+)"', fh.read()))
    with open(bank or os.path.join(tree, "data", "jx8p-factory-1-32.syx"), "rb") as fh:
        tones = jx8p.parse_syx(fh.read())
    out = []
    for i, t in enumerate(tones, 1):
        e = jx8p.to_engine(t)
        args = []
        for f in jx8p.FIELDS:
            if f.param:
                args += ["-s", f"{names[f.param]}={e[f.name]}"]
        out.append((i, t.name, args))
    return out


WHOLE_RATIO_CENTS = 25.0


def off_whole_ratio_cents(cents):
    """How far an interval of `cents` (osc2 over osc1) is from the nearest whole-number ratio, either way
    up, in cents: the interval less the nearest whole ratio's, both in cents, so a whole number of cents
    off unison or an octave stays exact (25 c is at WHOLE_RATIO_CENTS, not past it)."""
    c = abs(cents)
    k = max(1, round(2 ** (c / 1200)))
    return abs(c - 1200 * np.log2(k))


def inharmonic_tones(tree, bank=None):
    """The tone numbers of BANK (default the factory bank) with ring or cross-mod on (XMOD_AM), no sync, and
    oscillators more than WHOLE_RATIO_CENTS from a whole-number ratio: they have no single pitch, so
    score_tone reports none for them (s8). With sync osc2 restarts every osc1 cycle, so even the ring's
    product repeats at osc1's period; near a whole ratio (a detuned unison) the ring sounds at its
    pitch, beating. Both keep a pitch."""
    import sys
    sys.path.insert(0, os.path.join(tree, "tools"))
    import jx8p
    with open(bank or os.path.join(tree, "data", "jx8p-factory-1-32.syx"), "rb") as fh:
        tones = jx8p.parse_syx(fh.read())
    def off_whole(e):
        return off_whole_ratio_cents(
            1200 * (e["OSC2_OCTAVE"] - e["OSC1_OCTAVE"]) + 100 * (e["OSC2_COARSE_SEMIS"] - e["OSC1_COARSE_SEMIS"])
            + e.get("OSC2_FINE_CENTS", 0) - e.get("OSC1_FINE_CENTS", 0))
    engine = [jx8p.to_engine(t) for t in tones]
    return {i for i, e in enumerate(engine, 1)
            if e.get("XMOD_AM") and not e.get("OSC_SYNC") and off_whole(e) > WHOLE_RATIO_CENTS}


def render_tones(tree, work, bank=None, plan=None, tones=None, voices=scorecard_cmd.HEADLINE_VOICES):
    """Renders the bank's tones with TREE's build/fm1-8p-render (48 kHz, 3 s tail, VOICES voices), a draw for each
    (lead ticks, DCO-2 offset) of PLAN (scorecard_cmd.draw_plan; default a one-draw reference's, s12's 8
    offsets at lead 0): the scorecard MIDI that late, DCO-2 that far on; yields (tone number, [wav path per
    draw]). With TONES (tone numbers), only those."""
    import subprocess
    from concurrent.futures import ThreadPoolExecutor
    plan = plan or scorecard_cmd.draw_plan([0])
    d = os.path.join(work, "ours")
    os.makedirs(d, exist_ok=True)
    mids = {t: write_midi(work, t) for t in {t for t, _ in plan}}

    def one(job):   # (a tone's draws render side by side: 64 a tone against a 16-draw reference, s13)
        i, args, j, t, o = job
        path = os.path.join(d, draw_file(i, j))
        r = subprocess.run(scorecard_cmd.render_command(tree, args, mids[t], path, o, voices), capture_output=True, text=True)
        if r.returncode == 2 and "usage: fm1-8p-render" in r.stderr and "-o MILLI" not in r.stderr:
            raise SystemExit(f"scorecard: {tree}'s renderer has no -o (DCO-2 start offset, #382): s12 scores a "
                             "tree that has it; merge main into it first")
        if r.returncode != 0:
            raise SystemExit(f"scorecard: tone {i:02d} at offset {o} did not render: {r.stderr.strip()}")
        return path
    with ThreadPoolExecutor(max(1, min(8, os.cpu_count() or 1))) as ex:
        for i, _, args in tone_args(tree, bank):
            if tones is not None and i not in tones:
                continue
            yield i, list(ex.map(one, [(i, args, j, t, o) for j, (t, o) in enumerate(plan)]))


def now():
    import datetime
    return datetime.datetime.now().astimezone().isoformat(timespec="seconds")


def tone_key(ours, pg, manifest, harmonic, plan=None, voices=scorecard_cmd.HEADLINE_VOICES):
    """The cache key of one tone's score: a sha256 of the ruler (ruler_id) and its schema, the reference's
    manifest, whether the tone has a pitch, the draw plan, our voice count (#484) and every byte of our draws' wavs (OURS) and the
    reference's (PG), in order. Same key, same score: an edit to the run or the report keeps it (#447)."""
    import hashlib
    h = hashlib.sha256()
    h.update(json.dumps({"code": ruler_id(), "schema": SCHEMA, "manifest": manifest, "harmonic": bool(harmonic),
                         "plan": plan, "voices": voices}, sort_keys=True).encode())
    for side in (ours, pg):
        h.update(b"|side|")
        for path in side:
            with open(path, "rb") as fh:
                data = fh.read()
            h.update(len(data).to_bytes(8, "little"))
            h.update(data)
    return h.hexdigest()


def run(tree, commit, ref, history, work=None, match=None, bank=None, bank_name="factory", cache=None,
        tones=None, voices=scorecard_cmd.HEADLINE_VOICES):
    """Scores BANK's tones (default: the factory bank) on TREE against the reference renders in REF;
    appends a row per tone (and, with MATCH, a match harness results folder, a row per parameter) to
    HISTORY; returns the tone rows. REF must have been rendered from the same MIDI and bank. With CACHE (a
    folder), each tone's score is kept there under tone_key and read back while its renders, the reference
    and the code are the same, so a commit whose sound didn't change scores in the time of its renders.
    With TONES (tone numbers in the bank), only those are scored, each row under its number in the bank:
    a fixed subset of a bank's tones. VOICES: ours rendered at that many voices (#484: 4, the headline, or
    6), which every row records; rows at one count are never compared with rows at the other."""
    work = work or os.path.join(tree, "build", "scorecard")
    mid = write_midi(work)
    try:
        with open(os.path.join(ref, "manifest.json")) as fh:
            man = json.load(fh)
    except OSError:
        raise SystemExit(f"scorecard: {ref}: no manifest.json (make the reference first)")
    if man.get("midi_sha256") != sha256(mid):
        raise SystemExit(f"scorecard: {ref} was rendered from other MIDI; make the reference again")
    if man.get("selfnoise") != 0:
        # PG-8X 2.0.13's SELFNOISE (default 0.5) puts an analog noise floor under every sounding voice, read
        # as a 27 dB gap in the lows that isn't timbre; fm1-8p doesn't model it (#247)
        raise SystemExit(f"scorecard: {ref} was rendered with PG-8X's SELFNOISE on (v4 and older); use v5, or "
                         "make the reference again with make_ref.py (SELFNOISE 0)")
    if bank and man.get("bank_sha256") != sha256(bank):
        raise SystemExit(f"scorecard: {ref} was not rendered from {bank}")
    shifts = man.get("shifts_ticks", [0])
    if "shifts_ticks" in man:
        shas = man.get("midi_sha256s", [])
        for j, t in enumerate(shifts):
            if isinstance(t, bool) or not isinstance(t, int) or t < 0:
                raise SystemExit(f"scorecard: {ref}: draw {j}'s shift {t!r} is not a whole number of ticks, 0 or more")
            if j >= len(shas) or shas[j] != sha256(write_midi(work, t)):
                raise SystemExit(f"scorecard: {ref}: draw {j} (a lead of {t} ticks) was rendered from other MIDI")
    names = {i: n for i, n, _ in tone_args(tree, bank)}
    if tones is not None:
        tones = sorted(set(tones))
        unknown = [t for t in tones if t not in names]
        if unknown:
            raise SystemExit(f"scorecard: the bank has no tone {', '.join(map(str, unknown))} (it has 1..{len(names)})")
        names = {i: names[i] for i in tones}
    missing = [draw_file(i, j) for i in names for j in range(len(shifts))
               if not os.path.isfile(os.path.join(ref, draw_file(i, j)))]
    if missing:
        raise SystemExit(f"scorecard: {ref}: no {', '.join(missing[:4])}{' ..' if len(missing) > 4 else ''}")
    plan = scorecard_cmd.draw_plan(shifts)
    draw_info = {"ours_leads_ticks": [t for t, _ in plan], "ours_offsets_milli": [o for _, o in plan],
                 "pg_shifts_ticks": list(shifts)}
    odd = inharmonic_tones(tree, bank)
    date, ref_name = now(), ref_id(man)
    rows = []
    for i, paths in render_tones(tree, work, bank, plan, tones, voices):
        pg_paths = [os.path.join(ref, draw_file(i, j)) for j in range(len(shifts))]
        got = None
        if cache:
            key = tone_key(paths, pg_paths, man, i not in odd, plan, voices)
            hit = os.path.join(cache, key[:2], key + ".json")
            if os.path.isfile(hit):
                with open(hit) as fh:
                    got = json.load(fh)
        if got is None:
            got = score_files(paths, pg_paths, shifts, plan, harmonic=i not in odd)
            if cache:
                os.makedirs(os.path.dirname(hit), exist_ok=True)
                with open(hit + ".tmp", "w") as fh:
                    json.dump(got, fh)
                os.replace(hit + ".tmp", hit)
        rows.append({**tone_row(commit, date, i, names[i], got["score"], ref_name, bank_name, voices),
                     "ruler_noise_db": got["ruler_noise_db"], "draws": draw_info,
                     **({"tones": tones} if tones is not None else {})})   # a subset run's rows say so
    params = []
    if match:
        import glob
        for p in sorted(glob.glob(os.path.join(match, "results", "*.json"))):
            with open(p) as fh:
                params.append(param_row(commit, date, json.load(fh)))
    append_rows(history, rows + params)
    return rows


def missing_base(history, commit, ref, bank="factory", tones=None, voices=scorecard_cmd.HEADLINE_VOICES):
    """Why rows_for found no rows for COMMIT: rows on another schema only (score it again), rows on this one
    but not at VOICES voices or not on the tone set TONES, or none."""
    try:
        with open(history) as fh:
            rows = [json.loads(line) for line in fh if line.strip()]
    except OSError:
        rows = []
    other = sorted({r.get("schema") for r in rows if r.get("kind") == "tone" and r.get("commit") == commit
                    and r.get("ref") == ref and r.get("bank", "factory") == bank})
    at = {r.get("voices", scorecard_cmd.HEADLINE_VOICES) for r in rows if r.get("kind") == "tone"
          and r.get("commit") == commit and r.get("ref") == ref and r.get("bank", "factory") == bank
          and r.get("schema") == SCHEMA}
    if at and voices not in at:
        return (f"scorecard: {commit} has no run at {voices} voices, only at {', '.join(map(str, sorted(at)))}: "
                f"score it at {voices} (SCORECARD_VOICES) to compare")
    if SCHEMA in other:
        on = " ".join(map(str, sorted(set(tones)))) if tones else "the whole bank"
        return (f"scorecard: {commit} has no run on tones {on} of this bank: score it on the same tones "
                "(SCORECARD_TONES) to compare") if tones else f"scorecard: {commit} has no run on {on}"
    if other:
        return (f"scorecard: {commit} has rows on schema {', '.join(map(str, other))} only, not {SCHEMA}: "
                f"score it again (make scorecard COMMIT={commit}) to compare")
    return f"scorecard: no rows for {commit} against this reference in {history}"


def rows_for(history, commit, ref, bank="factory", tones=None, voices=scorecard_cmd.HEADLINE_VOICES):
    """The tone rows of COMMIT's latest run of BANK against reference REF in HISTORY on this SCHEMA at VOICES
    voices (#484), or None: a run on another ruler is not comparable, so it doesn't count. With TONES, the
    latest run on just those tones (a fixed subset); without, the latest run of the whole bank."""
    try:
        with open(history) as fh:
            rows = [json.loads(line) for line in fh if line.strip()]
    except OSError:
        return None
    rows = [r for r in rows if r.get("commit") == commit and comparable(r, ref, bank, tones, voices)]
    if not rows:
        return None
    last = max(r["date"] for r in rows)
    return [r for r in rows if r["date"] == last]


def _fmt(v, f="{:+.0f}"):
    return "-" if v is None else f.format(v)


STEAL_DB = 0.1   # a tone whose 4-voice score is this much worse than its 6-voice one is listed (#484)


def steal_line(four, six):
    """#484: what the 4 voices cost: the 4-voice minus the 6-voice spectral mean, its mean over the tones both
    runs scored, and the tones over STEAL_DB, biggest first (a later note stealing a sounding voice, #471)."""
    by = {r["tone"]: r for r in four}
    cost = [(r, by[r["tone"]]["spectral_db_mean"] - r["spectral_db_mean"]) for r in six if r["tone"] in by]
    if not cost:
        return "4-voice cost: no 4-voice run of this commit on these tones to compare with"
    over = sorted((c for c in cost if c[1] > STEAL_DB), key=lambda c: -c[1])
    return (f"4-voice cost (spectral dB, 4 voices minus 6): mean {sum(c for _, c in cost) / len(cost):+.2f}; "
            f"over {STEAL_DB}: " + (", ".join(f"{r['tone']:02d} {r['name']} {c:+.2f}" for r, c in over) or "none"))


def report(head, base, voices=scorecard_cmd.HEADLINE_VOICES, four=None):
    """Markdown: every tone, the worst 5, and the tones moved against BASE's rows (None: no base). At 6 voices
    (#484) it says so first, and, with FOUR (the same commit's 4-voice rows), each tone's 4-voice cost."""
    out = []
    if voices != scorecard_cmd.HEADLINE_VOICES:
        out += [f"ours at {voices} voices: not the headline (s15 is at {scorecard_cmd.HEADLINE_VOICES}); "
                f"read beside it, never against it", ""]
    out += ["| tone | spectral dB (mean) | worst section | loudness gap LU | air gap dB | high decay / release gap ms | "
           "pitch low / high c |", "|---|---|---|---|---|---|---|"]
    for r in sorted(head, key=lambda r: r["tone"]):
        sec = max(r["spectral_db"], key=r["spectral_db"].get)
        out.append(f"| {r['tone']:02d} {r['name']} | {r['spectral_db_mean']:.1f} | {sec} {r['spectral_db'][sec]:.1f} | "
                   f"{r['loudness_gap_lu']:+.1f} | {_fmt(r.get('air_gap_db'), '{:+.1f}')} | "
                   f"{_fmt(r['timing_gap_ms'].get('high_decay20'))} / "
                   f"{_fmt(r['timing_gap_ms'].get('high_release40'))} | "
                   f"{_fmt(r['pitch_cents']['low'])} / {_fmt(r['pitch_cents']['high'])} |")
    out += ["", "worst 5 (spectral dB): " + ", ".join(f"{r['tone']:02d} {r['name']} {r['spectral_db_mean']:.1f}"
                                                      for r in worst(head))]
    if base is None:
        out += ["", "tones moved: no base run to compare with"]
    else:
        m = moved(base, head)
        n = {v: sum(x["verdict"] == v for x in m) for v in ("closer", "further", "new", "gone")}
        sides = "".join(f", {n[v]} {v}" for v in ("new", "gone") if n[v])   # (only when there are any)
        out += ["", f"tones moved: {len(m)} ({n['closer']} closer, {n['further']} further{sides})"]
        if m:
            out += ["", moved_table(m)]
    if voices != scorecard_cmd.HEADLINE_VOICES:
        out += ["", steal_line(four or [], head)]
    return "\n".join(out)


def base_note(root, commit, base):
    """None when COMMIT holds every commit of BASE; else a note naming their merge base, the fair base
    (a head behind main moves tones by what it lacks, not by what it changes)."""
    import subprocess
    git = lambda *a: subprocess.run(["git", "-C", root, *a], capture_output=True, text=True, check=True).stdout.strip()
    missing = int(git("rev-list", "--count", f"{commit}..{base}"))
    if missing == 0:
        return None
    mb = git("rev-parse", "--short=7", git("merge-base", commit, base))
    return (f"note: {commit} lacks {missing} commits of {base}; tones it moves may be what it lacks. "
            f"Score its merge base {mb} and compare against that.")


def main(argv=None):
    import argparse
    ap = argparse.ArgumentParser(description="fm1-8p's tones, a bank of them (the factory bank by default), "
                                             "against PG-8X 2.0.13 renders")
    ap.add_argument("--tree", required=True, help="an fm1-8p source tree with build/fm1-8p-render built")
    ap.add_argument("--commit", required=True, help="the commit the tree is (for the history rows)")
    ap.add_argument("--ref", required=True, help="the PG-8X reference folder (NN.wav + manifest.json)")
    ap.add_argument("--history", required=True, help="history.jsonl to append to")
    ap.add_argument("--match", help="a match harness output folder (results/*.json): adds a row per parameter")
    ap.add_argument("--base", help="a commit already in the history: print the tones moved against it")
    ap.add_argument("--work", help="scratch folder (default TREE/build/scorecard)")
    ap.add_argument("--bank", help="a .syx bank of tones (any count) to score instead of the factory bank "
                                   "(kept out of this repo when it isn't ours)")
    ap.add_argument("--bank-name", default="factory", help="the bank's name in the history rows")
    ap.add_argument("--tones", type=int, nargs="+", help="tone numbers in the bank to score only those (a fixed "
                                                           "subset of its tones)")
    ap.add_argument("--root", help="the git repo, to check BASE is an ancestor of COMMIT")
    ap.add_argument("--voices", type=int, default=scorecard_cmd.HEADLINE_VOICES, choices=scorecard_cmd.VOICE_COUNTS,
                    help="our voice count (#484): 4, the headline (s15), or 6 beside it; rows at one count never "
                         "compare with rows at the other")
    ap.add_argument("--cache", help="a folder that keeps each tone's score by tone_key, read back while the "
                                    "renders, the reference and the code are the same")
    a = ap.parse_args(argv)
    if a.bank and a.bank_name == "factory":
        ap.error("--bank needs a --bank-name")
    rows = run(a.tree, a.commit, a.ref, a.history, a.work, a.match, a.bank, a.bank_name, a.cache, a.tones, a.voices)
    asked = a.base is not None                   # (--base "" is a base asked for, and not found: exit 2)
    base = rows_for(a.history, a.base, rows[0]["ref"], a.bank_name, a.tones, a.voices) if asked else None
    four = (rows_for(a.history, a.commit, rows[0]["ref"], a.bank_name, a.tones)
            if a.voices != scorecard_cmd.HEADLINE_VOICES else None)
    note = base_note(a.root, a.commit, a.base) if a.base and a.root else None
    if note:
        print(note)
    print(f"bank: {a.bank_name}")
    if asked and base is None:
        print(missing_base(a.history, a.base, rows[0]["ref"], a.bank_name, a.tones, a.voices))
    print(report(rows, base, a.voices, four))
    if rows and all("ruler_noise_db" in r for r in rows):
        print("\n" + noise_line([r["ruler_noise_db"] for r in rows]))
    print(f"\n{len(rows)} tone rows{' and the parameter rows' if a.match else ''} appended to {a.history}")
    if asked and base is None and a.voices == scorecard_cmd.HEADLINE_VOICES:
        sys.exit(2)                              # (#335: asked to compare, and nothing was; the head's rows kept)
    # (#484: at 6 voices a base without 6-voice rows, any scored before #484, is the note above, not a failure,
    # so tools/scorecard-banks.sh goes on to its next bank)


if __name__ == "__main__":
    main()
