/*
 * env.h - ADSR envelope (internal to the engine).
 *
 * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
 *
 * Level is Q1.30: 0 = silent, FM_ENV_FULL = 1.0.
 *   attack  - an RC charge toward 1.28 x the peak, stopped on the peak at
 *             the attack time, as PG-8X (a retrigger starts from the
 *             current level, so no click)
 *   decay   - exponential toward sustain, the decay time its time constant
 *             tau (the distance left falls by 1/e every tau), as PG-8X
 *   sustain - holds the sustain level
 *   release - exponential toward 0, the release time its tau, then idle
 *             once below its floor (FM_ENV_FLOOR, -80 dB, or 80 dB under
 *             the output for the amp envelope: fm_env_set_floor)
 * An exponential stage is drawn as straight segments of up to 64 samples
 * (fewer for a short tau, see env.c), each ending on the curve, each a
 * whole-number step a sample with the remainder moved on its first.
 *
 * When a setting changes, fm_env_retime recomputes the running stage from
 * the current level: a new release time applies at once, and a sustain
 * change (in decay or sustain) glides to the new level over the decay
 * time rather than jumping. Full parameter smoothing comes later.
 */
#ifndef FM_ENV_H
#define FM_ENV_H

#include <stdint.h>
#ifdef FM_CHECK_ENGINE
#include <assert.h>
#endif

#define FM_ENV_FULL (1 << 30)
/* -80 dB of full: a release below it goes idle, a decay this close to its
 * sustain lands on it */
#define FM_ENV_FLOOR (FM_ENV_FULL / 10000)

typedef enum {
    FM_ENV_IDLE = 0,
    FM_ENV_ATTACK,
    FM_ENV_DECAY,
    FM_ENV_SUSTAIN,
    FM_ENV_RELEASE
} fm_env_stage;

/* An envelope's times and sustain, in samples and Q1.30. One struct is
 * shared by every voice's envelope of a kind (the engine owns it), so a
 * parameter change is written once (#19). */
typedef struct {
    uint32_t attack_samples;
    uint32_t decay_samples;
    uint32_t release_samples;
    int32_t sustain;
    int32_t key_follow; /* per mille: the times x 2^(-this x octaves above
                         * C2) for the note (fm_env_key) */
    uint32_t attack_min; /* the shortest attack, in samples, after key
                          * follow (the amp's, #274); 0 for none */
} fm_env_settings;

typedef struct {
    /* state; the render loop's inline step reads these first ones */
    int32_t level;
    int32_t step;  /* per-sample change in this segment, signed */
    uint8_t stage; /* fm_env_stage */
    uint8_t seg;   /* calls left in this straight segment (attack, decay,
                    * release) or hold (sustain, idle); 0: the next
                    * call starts one, or lands */
    uint8_t frac;  /* the fraction of an LSB the last segment's span left
                    * over, Q8, carried into the next */
    uint8_t ramp;  /* attack segments still easing in (#274): the step at
                    * 2^-ramp of the curve's, each at most RAMP_SAMPLES
                    * long */
    int32_t peak;  /* level the attack rises to (velocity), Q1.30; the
                    * sustain level is scaled by it too */
    int32_t sus_level; /* sustain * peak, set at gate on and retime */
    int32_t floor;     /* a release below it goes idle (frees its voice):
                       * FM_ENV_FLOOR, or for the amp envelope that over the
                       * output's level (fm_env_set_floor) */
    const fm_env_settings *set; /* the shared settings (fm_env_init) */
    uint32_t ks; /* this note's time scale, Q16.16 (key follow; 1.0 at 0) */
    uint32_t lag; /* samples passed but not yet stepped (fm_env_skip):
                   * caught up when the level is read or changed */
} fm_env;

/* Starts an envelope, idle, on `set`: the only way to give it settings,
 * which it keeps (by pointer) from then on. */
void fm_env_init(fm_env *e, const fm_env_settings *set);
/* The floor (Q1.30, at least FM_ENV_FLOOR): a release below it goes idle.
 * (A decay lands within FM_ENV_FLOOR of its sustain, whatever the floor.) A lazy envelope is caught up
 * first. FM_ENV_FLOOR from init; the
 * amp envelope's is 80 dB under the output, so with the VCA LEVEL after it
 * (#169) a note still frees its voice when it is 80 dB down. Kept by
 * fm_env_reset. */
void fm_env_set_floor(fm_env *e, int32_t floor);
/* Back to idle, keeping its settings. */
void fm_env_reset(fm_env *e);
/* What key follow makes of the times at `note`, Q16.16: fm_env_key gives it to an envelope, in ks. */
uint32_t fm_env_key_scale(const fm_env_settings *set, uint8_t note);
/* The time scale for `note` from the key follow setting: call before
 * fm_env_gate_on. Exactly 1.0 when the setting is 0. */
void fm_env_key(fm_env *e, uint8_t note);
void fm_env_gate_on(fm_env *e);
void fm_env_gate_off(fm_env *e);
/* Call after changing a setting in *set while the envelope runs (an idle
 * one needs none: the next gate on reads the settings). */
void fm_env_retime(fm_env *e);
/* Advances one sample and returns the new level (Q1.30). */
int32_t fm_env_next(fm_env *e);

/*
 * fm_env_next for the render loop, inline: inside a segment or a hold (all
 * but one sample in up to 64, or 255 when holding) the count and an add,
 * as fm_env_next; the sample that starts a segment or lands calls it.
 * Exactly the same level, stage and step. No segment lands inside itself:
 * an attack segment stops short of the peak, and a decay or release one
 * starts more than FM_ENV_FLOOR (a release: its floor) from its target and moves at most 2/3 of
 * that.
 */
static inline int32_t fm_env_step(fm_env *e)
{
#ifdef FM_CHECK_ENGINE /* debug builds: a stepped envelope is never skipped */
    assert(e->lag == 0);
#endif
    if (e->seg) {
        e->seg--;
        return e->level += e->step;
    }
    return fm_env_next(e);
}

/*
 * The envelope as a gain over a run: mix[i] += x[i] * level (Q8.24 * Q1.30 -> Q8.24) for `n` samples, the
 * envelope stepped once a sample. Exactly `n` times
 *     mix[i] += (int32_t)(((int64_t)x[i] * fm_env_step(e)) >> 30);
 * the same samples and the same envelope after, but a straight segment (or hold) at a time: inside one, the
 * level and its step stay in registers and the count is taken off once, not read, tested and written back
 * every sample. The level takes the same adds in the same order, so it can't overflow where the loop didn't.
 * `mix` and `x` must not overlap the envelope.
 */
static inline void fm_env_gain_add(fm_env *e, int32_t *mix, const int32_t *x, uint32_t n)
{
#ifdef FM_CHECK_ENGINE /* debug builds: a stepped envelope is never skipped */
    assert(e->lag == 0);
#endif
    while (n) {
        uint32_t k = e->seg;
        int32_t level, step;
        if (!k) { /* the sample that starts a segment, or lands */
            *mix++ += (int32_t)(((int64_t)*x++ * fm_env_next(e)) >> 30);
            n--;
            continue;
        }
        if (k > n) k = n;
        n -= k;
        e->seg = (uint8_t)(e->seg - k); /* k <= seg */
        level = e->level;
        step = e->step;
        do {
            level += step;
            *mix++ += (int32_t)(((int64_t)*x++ * level) >> 30);
        } while (--k);
        e->level = level;
    }
}

/*
 * Advances `n` samples at once: exactly `n` calls of fm_env_next, in a
 * few operations per segment crossed instead of
 * `n` steps. For an envelope that only needs to be current at times, not
 * every sample. Catches up a skip first. Returns the level.
 */
int32_t fm_env_advance(fm_env *e, uint32_t n);

/*
 * How many of a releasing envelope's next `n` samples play: all `n`, or, if the release ends among them, up to
 * and with the sample it lands on (the level reaches 0 there and the stage goes idle). What `n` calls of
 * fm_env_next would show, without making them: a straight segment at a time, and the envelope is not changed.
 * Only for an envelope in its release that is stepped, not skipped (lag 0).
 */
uint32_t fm_env_release_plays(const fm_env *e, uint32_t n);

/* The most samples a skip leaves uncaught: one catch-up steps fewer than
 * this plus the skip that reached it, so its cost is bounded (a segment
 * crosses up to 64 samples in a few operations). One FM-1 render block
 * (256 frames): voices started together catch up in the same block, so a
 * larger bound piles every voice's catch-up onto one block (4096 took the
 * 8-voice CPU row from 12.9 to 23.3 % of a block, #70). At a block or less
 * every lazy envelope catches up in every block: one catch-up steps at most
 * FM_ENV_LAG_MAX - 1 owed plus the render chunk that reached it (up to
 * FM_MIX_FRAMES), 319 samples, and in steady state each block steps one
 * block's samples, which a stagger would not lower. Measured worst block,
 * 8 voices (fm1-emu strict): 13.6 % (12.9 before the lag was bounded). */
#define FM_ENV_LAG_MAX (1u << 8)

/* Catches up the lag, then steps `n`: a skip that reaches FM_ENV_LAG_MAX. */
void fm_env_skip_far(fm_env *e, uint32_t n);

/*
 * The lazy envelope: `n` samples pass without stepping it. It catches up
 * by itself, exactly (as fm_env_advance), when its level is read
 * (fm_env_level) or it is changed (key, gate on, gate off,
 * retime, advance), so a caller never syncs it. An envelope is either stepped
 * (fm_env_step, fm_env_next: they do not catch up) or skipped, not both.
 */
static inline void fm_env_skip(fm_env *e, uint32_t n)
{
    if (n >= FM_ENV_LAG_MAX - e->lag) /* lag < FM_ENV_LAG_MAX */
        fm_env_skip_far(e, n);
    else
        e->lag += n;
}

/* The level now: caught up first. */
int32_t fm_env_level(fm_env *e);
/* Catches up now. Needed only before writing settings the envelope
 * shares with others (fm_env_settings): caught up after, it would step
 * the samples before the write on the new value. */
void fm_env_catch_up(fm_env *e);

#endif /* FM_ENV_H */
