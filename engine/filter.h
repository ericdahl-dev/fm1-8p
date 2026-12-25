/*
 * filter.h - per-voice filter: two-section resonant lowpass and stepped highpass
 * (internal to the engine).
 *
 * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
 *
 * Pitches are in cents above MIDI note 0 (8.18 Hz), so 6900 is 440 Hz
 * and one octave is 1200. Cutoff, key tracking and the filter envelope
 * are summed in that domain, then turned into a coefficient by
 * fm_filter_set_cutoff at control rate (not per sample). Samples are
 * Q8.24, as everywhere in the engine.
 */
#ifndef FM_FILTER_H
#define FM_FILTER_H

#include <stdint.h>
#include "placement.h"
#ifdef FM_CHECK_BUSY
#include <assert.h>
#endif

/* At or above this cutoff the lowpass is fully open: a plain wire. */
#define FM_FILTER_OPEN_CENTS 14400

typedef struct {
    /* the sections' states, Q9.23: section 1's ic1 (bandpass) and ic2
     * (lowpass), then section 2's; while the filter is a wire, s[3] keeps
     * the last sample instead (Q8.24, fm_filter_run) */
    int32_t s[4];
    int32_t c[4];  /* each state's carried remainder (under 2^30) */
    int32_t a1, a2, a3; /* the sections' coefficients, Q1.30 */
    int32_t t;     /* tan(pi f0 / fs), Q5.27: the sections' zeros */
    /* section 1's zeros, z1 of the way to the origin (5/8, to 0 near Nyquist): 3 z1, Q1.30, and t z1,
     * Q5.27 */
    int32_t z3, zt;
    /* 1.0 below the top of the cutoff range, to 0 at open: the output's
     * share against the input there */
    int32_t fade;
    int32_t hp;   /* highpass: its internal lowpass state, Q8.24 */
    int32_t hp_g; /* highpass coefficient, Q1.30 (0 = off, < 0 the boost) */
    int32_t a;    /* input level, Q1.30: PG-8X's passband, k Q0 */
    int16_t res;  /* resonance as set, per mille */
    int16_t cut;  /* lowpass cutoff as set (clamped), cents */
    int16_t rate; /* rate_cents it was set with (0: not yet) */
    /* how much of the resonant top's handover plays, 0..FM_FILTER_UR_ONE (below): where the resonance says,
     * or on its way there on a sounding voice (in the struct's padding: fm_filter is no larger for it) */
    int16_t ur;
    /* the sub-audio rolloff (#464): two one-pole highpasses in series, ahead of everything else, on or
     * off with no setting: their lowpass states (Q8.24), each one's carried remainder (under 2^30) and
     * coefficients (Q1.30, from the sample rate: fm_filter_set_highpass) */
    int32_t ro[2], ro_c[2], ro_g[2];
} fm_filter;

/* Pitch of the sample rate in cents above MIDI note 0. Computed once
 * per sample rate (at init); the other calls take it as `rate_cents`. */
int32_t fm_filter_rate_cents(uint32_t sample_rate);

/*
 * Cutoff of a voice, in cents (#253). Its sources add in linear cents, as
 * PG-8X 2.0.13 adds VCF ENV and KEY to VCF FREQ in knob steps:
 * `cutoff_linear` (the base, from fm_filter_linear_cents), key tracking
 * (per mille of the note's distance from middle C, note 60, in linear
 * cents), and `mod_cents`, the voice's modulation of the cutoff (the
 * filter envelope and every other source routed there, summed in
 * engine/mod.h; may be negative). The sum is then bent once onto
 * PG-8X's cutoff curve (engine/filter.c, cutoff_curve). Unclamped;
 * fm_filter_set_cutoff clamps.
 */
int32_t fm_filter_voice_cents(int32_t cutoff_linear, int32_t track_permille,
                              uint8_t note, int32_t mod_cents);

/*
 * The linear cents whose curve value is nearest `cents`: the base the cutoff
 * setting gives fm_filter_voice_cents, so that a voice at note 60 with
 * no modulation plays the setting within a cent (exactly, for a cutoff
 * that is itself on the curve). Event rate: an integer square root and a
 * divide.
 */
int32_t fm_filter_linear_cents(int32_t cents);

/* Clears the state and opens the filter (no resonance, no highpass). */
void fm_filter_reset(fm_filter *f);
/* Clears the state (silences any ringing), keeping the settings. */
void fm_filter_clear(fm_filter *f);

/* Lowpass cutoff in cents above MIDI note 0; clamped to 0..open. */
void fm_filter_set_cutoff(fm_filter *f, int32_t cutoff_cents,
                          int32_t rate_cents);

/*
 * The resonant top's handover (#168, filter.c). Up to resonance FM_FILTER_TOP_RES_LO the top of the cutoff
 * range is the one below (it fades to the input: an open cutoff is a wire); from FM_FILTER_TOP_RES_HI it is
 * PG-8X's resonant top (no fade: an open cutoff keeps the resonance's level cut and is not a wire); between,
 * linear. f->ur is how much of it plays, in FM_FILTER_UR_ONE.
 *
 * The handover is 22 per mille wide and takes the output from a wire to a filter, and a RES knob step is 10:
 * taken at once that is a click (4.8 % of the output's peak for 90 -> 100 at an open cutoff). So a resonance
 * turned on a sounding voice (fm_filter_turn_resonance) to or from the inside of the handover leaves f->ur
 * where it plays, and the voice's control point (fm_vfilter_update: fm_filter_handover_advance, then the
 * cutoff's one setting of the coefficients) moves it FM_FILTER_UR_STEP at most: all
 * of it in 32 control points (512 samples, 11.6 ms at 44.1 kHz), about PG-8X's own 16 ms glide of a setting.
 * A move clear across it in one go (from 90 or under to 112 or over, or back) takes it along at once, with
 * every other coefficient.
 */
#define FM_FILTER_TOP_RES_LO 90
#define FM_FILTER_TOP_RES_HI 112
#define FM_FILTER_UR_ONE 16368                  /* 744 a per mille of the handover's 22 */
#define FM_FILTER_UR_STEP (FM_FILTER_UR_ONE / 32 + 1)

/* Where f->ur goes: the handover at the resonance as set. */
static inline int32_t fm_filter_ur_target(const fm_filter *f)
{
    int32_t r = f->res - FM_FILTER_TOP_RES_LO;
    return r <= 0 ? 0 : r >= FM_FILTER_TOP_RES_HI - FM_FILTER_TOP_RES_LO ? FM_FILTER_UR_ONE
         : r * (FM_FILTER_UR_ONE / (FM_FILTER_TOP_RES_HI - FM_FILTER_TOP_RES_LO));
}

/* Nonzero while the handover is on its way (fm_filter_handover_advance has steps to make). */
static inline int fm_filter_handover_moving(const fm_filter *f)
{
    return f->ur != fm_filter_ur_target(f);
}

/* The handover one step on, without the coefficients: for a caller that sets them next anyway
 * (fm_filter_set_cutoff). Returns 0 if it was there already, else 1, plus 2 while there is further to go. */
static inline int fm_filter_handover_advance(fm_filter *f)
{
    int32_t to = fm_filter_ur_target(f), d = to - f->ur;
    if (!d) return 0;
    if (d > FM_FILTER_UR_STEP) d = FM_FILTER_UR_STEP;
    if (d < -FM_FILTER_UR_STEP) d = -FM_FILTER_UR_STEP;
    f->ur = (int16_t)(f->ur + d);
    return f->ur != to ? 3 : 1;
}

/* Resonance, per mille: the sections' Q, PG-8X 2.0.13's (0.69 at 0, 6.7
 * at 935, its RES 127), and the passband with it (Q0 / Q); past 935 on to
 * Q 13.4 at 1000, ringing long but never self-oscillating (as PG-8X). Up
 * to resonance 90 the output fades to the input over the top 600 cents of
 * cutoff; from 112 the top is PG-8X's resonant one (11500 cents up, at
 * 44.1 to 48 kHz: filter.c), which does not. Set at once, the handover
 * with it: for a voice that isn't sounding, and for anything that sets a
 * filter up.
 *
 * At resonance 0 the top of the range is fitted to PG-8X's (#151, filter.c):
 * f0 stops at 0.306 of the rate, the sections take more damping, and the fade
 * is the top 2210 cents. Resonances 1 to 388 get a share of it (the long fade
 * only up to about 100); from 389 up nothing of it. Only at the rates it is
 * fitted for, 44.1 to 48 kHz: every other rate keeps the top it had. Per
 * sample that changes one thing: at resonances 0 to about 100 the fade's
 * multiply runs from cutoff 12191 up, where it ran from 13801. */
void fm_filter_set_resonance(fm_filter *f, int32_t permille);

/* The same on a sounding voice: every coefficient at once, as fm_filter_set_resonance, but the handover
 * (f->ur) stays where it plays, for the voice's control points to move (fm_filter_handover_advance), unless the
 * move is clear across it. */
void fm_filter_turn_resonance(fm_filter *f, int32_t permille);

/* The handover one step on, and the coefficients with it: fm_filter_handover_advance plus a setting. Returns 0
 * if it was there already, else 1, plus 2 while there is further to go. Control rate. The engine does not call it
 * (the voice advances the handover and sets the coefficients once with its cutoff); the tests drive a filter by
 * it, so the gate lists it with the functions no clip reaches. */
int fm_filter_handover_step(fm_filter *f);

/* Highpass position 0..4 (higher is clamped to 4): 0 is off (a wire),
 * then one-pole (6 dB/octave) corners at about 100, 240 and 560 Hz. 4 is
 * not a highpass but the JX-8P's HPF position 0, a bass boost (filter.c). */
#define FM_FILTER_HIGHPASS_STEPS 5
#define FM_FILTER_HIGHPASS_BOOST 4
void fm_filter_set_highpass(fm_filter *f, uint8_t step, int32_t rate_cents);

/*
 * The sub-audio rolloff (#464): PG-8X 2.0.13 rolls a voice off below about 10 Hz, at about 12 dB an
 * octave, before its VCA; ours was flat to DC. Two one-pole highpasses in series, at 3.01 and 9.65 Hz
 * (at the boost, 0.53 and 3.68 Hz), each `x - lp` with `lp += (x - lp) g`, the rounding carried so a
 * corner this far under the sample rate keeps its DC null. Its state lives on across notes, as PG-8X's
 * (#464's DC steps); all sound off clears it (fm_filter_clear). Every voice runs it on every sample
 * (Q8.24 in and out), on the wire as well, so it sits outside fm_filter_process.
 * Precondition: |x| <= 2^28 (16.0). Each stage's lowpass stays within its input's peak, so the first
 * stage's x - lp is within 2^29 and its output within 2^29, the second's within 2^30: no int32 overflows,
 * and (x - lp) g, under 2^60, fits the int64. The output is then within 2^30 (64.0), at most twice its
 * input's peak a stage (a step against the state it left). The oscillator pair peaks at 4.0 (2^26).
 */
static FM_BOTH int32_t fm_filter_rolloff(fm_filter *f, int32_t x)
{
    int i;
    for (i = 0; i < 2; i++) {
        int64_t p = (int64_t)(x - f->ro[i]) * f->ro_g[i] + f->ro_c[i];
        f->ro[i] += (int32_t)(p >> 30);
        f->ro_c[i] = (int32_t)(p & 0x3FFFFFFF);
        x -= f->ro[i];
    }
    return x;
}

/* fm_filter_rolloff over the `n` samples of x[], in place: exactly its output and state, which stays in registers
 * for the run. */
static FM_BOTH void fm_filter_rolloff_block(fm_filter *f, int32_t *x, uint32_t n)
{
    int32_t a = f->ro[0], b = f->ro[1], ac = f->ro_c[0], bc = f->ro_c[1];
    const int32_t ag = f->ro_g[0], bg = f->ro_g[1];
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t v = x[i];
        int64_t p = (int64_t)(v - a) * ag + ac;
        a += (int32_t)(p >> 30);
        ac = (int32_t)(p & 0x3FFFFFFF);
        v -= a;
        p = (int64_t)(v - b) * bg + bc;
        b += (int32_t)(p >> 30);
        bc = (int32_t)(p & 0x3FFFFFFF);
        x[i] = v - b;
    }
    f->ro[0] = a;
    f->ro[1] = b;
    f->ro_c[0] = ac;
    f->ro_c[1] = bc;
}

/* Filters one Q8.24 sample: highpass, then lowpass. Any int32 input (the
 * whole +-128.0) is valid: no overflow, a bounded output, and exactly the
 * output of the same filter computed in 64 bits. */
int32_t fm_filter_process(fm_filter *f, int32_t in);

/* fm_filter_process over the `n` samples of x[], in place, `n` 0 to FM_FILTER_BLOCK_MAX: exactly its
 * output and state, with the settings standing (a run between two control points). */
#define FM_FILTER_BLOCK_MAX 16
void fm_filter_block(fm_filter *f, int32_t *x, uint32_t n);

/* Nonzero while the filter is a wire (fully open, highpass off, and its fade
 * 0: at 44.1 to 48 kHz that is no more resonance than the low top's, 90, as
 * with more the open cutoff keeps PG-8X's level cut; at other rates the old
 * top's wire at any resonance): the one place that decides it. */
static FM_BOTH int fm_filter_is_wire(const fm_filter *f)
{
    return f->fade == 0 && f->hp_g == 0;
}

/* The sections' input and the output are held to +-FM_FILTER_HOLD (Q8.24
 * 16.0; engine/filter.c): past anything the pair plays (3.868, a ringed
 * spike) through the bass boost (2.28 x) at the input level's 1.0, 8.8. */
#define FM_FILTER_HOLD (16 << 24)

/*
 * fm_filter_process with its wide-open case inline, for the render loop:
 * open (fade 0) with the highpass off, the filter is a wire for any input
 * within its hold (+-16.0), and keeps only the last sample as its state.
 * Exactly the same output and state as the call.
 */
static inline int32_t fm_filter_run(fm_filter *f, int32_t in)
{
    if (fm_filter_is_wire(f) && in <= FM_FILTER_HOLD && in >= -FM_FILTER_HOLD) {
        f->s[3] = in;
        return in;
    }
    return FM_FAR(fm_filter_process)(f, in);
}

/* `last`, the last of samples that passed the filter as a wire without
 * running it (the voice's fast path): kept as fm_filter_run keeps it, so a
 * filter that closes carries on from it. Only while it is a wire. */
static inline void fm_filter_pass_wire(fm_filter *f, int32_t last)
{
#ifdef FM_CHECK_BUSY /* debug builds: the fast path runs only a wire */
    assert(fm_filter_is_wire(f));
#endif
    f->s[3] = last;
}

#endif /* FM_FILTER_H */
