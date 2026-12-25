/*
 * Units: the engine's time, rate and ratio conversions, in one place.
 *
 * One rounding rule: every conversion truncates toward zero (integer
 * division). Each function states the range it is exact over; all run on
 * settings and notes, never per sample. Inline, so constant arguments fold.
 */
#ifndef FM1_8P_UNITS_H
#define FM1_8P_UNITS_H

#include <stdint.h>
#ifdef FM_CHECK_ENGINE
#include <assert.h>
#endif

/* Milliseconds to samples at `rate` Hz: a negative time is 0, and a count
 * past 32 bits saturates (the product, under 2^63, is formed in 64 bits).
 * The longest setting, an attack of 40 s at 192 kHz, is 7680000 samples. */
static inline uint32_t fm_ms_to_samples(int32_t ms, uint32_t rate)
{
    uint64_t n;
    if (ms <= 0) return 0;
    n = (uint64_t)(uint32_t)ms * rate / 1000u; /* < 2^31 * 2^32 */
    return n > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)n;
}

/* Per mille to Q1.30: 1000 is 1 << 30, clamped to -1000..+1000. A
 * multiply, not a shift: shifting a negative value left is undefined in C. */
static inline int32_t fm_permille_to_q30(int32_t permille)
{
    if (permille > 1000) permille = 1000;
    if (permille < -1000) permille = -1000;
    return (int32_t)((int64_t)permille * (1 << 30) / 1000);
}

/* Microseconds to samples at `rate` Hz, Q16.16. Exact while
 * us * rate < 2^48 (10 ms at 192 kHz is about 2^31). */
static inline uint64_t fm_us_to_samples_q16(uint32_t us, uint32_t rate)
{
    return ((uint64_t)us * rate << 16) / 1000000u;
}

/* The fastest phase step: just under half a cycle per step. */
#define FM_PHASE_INC_MAX 0x7FFFFFFFu

/*
 * A rate of `value / per_hz` Hz to a Q0.32 phase step (cycles per step) at
 * `rate` Hz, a step being 2^shift samples, capped at FM_PHASE_INC_MAX.
 * Rate 0 gives 0 (no divide by zero: the FM-1's core doesn't trap on one).
 * Exact while value < 2^(32 - shift); the LFO's 3000 centihertz per
 * 2^5-sample tick and the chorus's millihertz per sample are far inside.
 */
static inline uint32_t fm_rate_to_phase_inc(uint32_t value, uint32_t per_hz, uint32_t rate,
                              unsigned shift)
{
    uint64_t d, inc, r;
    unsigned n;
    if (rate == 0 || per_hz == 0 || value == 0) return 0;
    d = (uint64_t)rate * per_hz;
    if (shift < 32 && (uint64_t)value >> (32 - shift) == 0) { /* fits 64 bits */
        inc = ((uint64_t)value << (32 + shift)) / d;
        return inc > FM_PHASE_INC_MAX ? FM_PHASE_INC_MAX : (uint32_t)inc;
    }
    /* Wider: long division, value * 2^(32 + shift) / d a bit at a time,
     * stopping at the cap. value >= 1 and d < 2^64, so by 95 doublings it
     * is past the cap: a larger shift needs no more. */
    if (value >= d) return FM_PHASE_INC_MAX; /* a cycle a step or more */
    if (shift > 63) shift = 63;
    inc = 0;
    r = value; /* r < d throughout */
    for (n = 0; n < 32 + shift; n++) {
        inc <<= 1;
        if (r >= d - r) { r -= d - r; inc |= 1; }
        else r <<= 1;
        if (inc > FM_PHASE_INC_MAX) return FM_PHASE_INC_MAX;
    }
    return (uint32_t)inc;
}

/*
 * `level` as a share of `peak`, Q1.30: floor(level * 2^30 / peak), FM_ENV_FULL's 1 << 30 from the peak up.
 * For level >= 0 and peak > 0 (each up to INT32_MAX), in 32 bits: on a 32-bit CPU without a 64-bit divide
 * the plain division is a library call (#515).
 *
 * Long division, two digits of 15 bits. The divisor is first scaled to 2^29 or more, the level with it, which
 * leaves the quotient alone. Its top bits, d = p >> 15 >= 2^14, then give each digit at most 2 too large:
 * r / d - r * 2^15 / p = r * (p mod 2^15) / (d * p) < 2^15 / 2^14. So the remainder lies in [-2p, p), or with
 * p > 2^30 (over by 1 at most) in [-p, p): it fits 32 bits signed, and its sign says when to step back.
 */
static inline int32_t fm_share_q30_by32(int32_t level, int32_t peak)
{
    uint32_t p = (uint32_t)peak, r = (uint32_t)level, d, q, q0;
    if (level >= peak) return 1 << 30;
    while (p < 1u << 29) { p <<= 1; r <<= 1; } /* a loud note: 0 or 1 times; velocity 1 at full AMP_VELOCITY: 13 */
    d = p >> 15;
    q = r / d;
    r = (r << 15) - q * p; /* modulo 2^32: right, as it fits */
    while ((int32_t)r < 0) { q--; r += p; }
    q0 = r / d;
    r = (r << 15) - q0 * p;
    while ((int32_t)r < 0) { q0--; r += p; }
    return (int32_t)((q << 15) + q0);
}

/* The same by a 64-bit division, for a core that has one (the FM-1's pi32v2). Compiled everywhere, so the
 * tests hold the two forms to each other. */
static inline int32_t fm_share_q30_by64(int32_t level, int32_t peak)
{
    int64_t r = ((int64_t)level << 30) / peak;
    return r > 1 << 30 ? 1 << 30 : (int32_t)r;
}

/* The one to call. Every host but the FM-1 takes the 32-bit form, a 64-bit one too, so the tests and the
 * gate's clips play what a 32-bit ARM plays. */
static inline int32_t fm_share_q30(int32_t level, int32_t peak)
{
#ifdef FM_CHECK_ENGINE /* debug builds: the range the two forms agree on */
    assert(level >= 0 && peak > 0);
#endif
#ifdef __PI32V2__
    return fm_share_q30_by64(level, peak);
#else
    return fm_share_q30_by32(level, peak);
#endif
}

#endif
