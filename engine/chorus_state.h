/*
 * chorus_state.h - the stereo chorus's state and modes (internal to the
 * engine; fm1_8p.h includes it only so callers can size fm_engine). The
 * functions are in chorus.h, which only the engine includes.
 *
 * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
 *
 * Mono in, stereo out: the summed voices go in as one Q8.24 sample and
 * come out as a left and a right Q8.24 sample. Mode 0 (off) passes the
 * input to both outputs unchanged.
 *
 * When on, the input goes into one short delay line, read by two taps
 * whose delay a triangle LFO sweeps in opposite directions (left gets
 * center + sweep, right center - sweep). Each output is the dry input
 * plus its tap (as PG-8X's chorus, #104). Each tap goes through the wet
 * path measured on PG-8X's chorus I and II (#312): x1.21, then two
 * 1-poles at 4075 Hz. Every mode gets it, FAST too, so the three modes
 * share one wet sound and differ only in rate and delays. The delay line
 * clamps at +-2.0 and the 1-poles never overshoot, so an output never
 * exceeds the input peak plus 2.42; the dry part is limited to about
 * +-124.0 so the sum never overflows int32.
 *
 * Memory: fixed, no allocation. The delay line is FM_CHORUS_DELAY_LEN
 * int32_t samples = 4096 bytes; the whole struct is about 4.1 KiB
 * (sizeof(fm_chorus) is 4140), and it lives inside fm_engine. A sample
 * keeps 18 fraction bits (Q8.24 >> 6). As int16 with 14 (2048 bytes,
 * before #433) the line's rounding left a floor near -95 dBFS at the
 * output that did not fall with the signal: 30 to 40 dB under a quiet
 * patch, and difference tones under a chord. The line holds 23 ms at
 * 44.1 kHz; the deepest mode (SLOW)
 * needs 3.53 ms, so a mode's delays would be scaled down to fit only above
 * about 289 kHz, past the engine's 192 kHz maximum.
 */
#ifndef FM_CHORUS_STATE_H
#define FM_CHORUS_STATE_H

#include <stdint.h>

/* Delay line length in samples; a power of two so the index wraps by mask. */
#define FM_CHORUS_DELAY_LEN 1024

/*
 * Modes (LFO rate, center delay, sweep either side of the center):
 *   SLOW  0.68 Hz, 2.15 ms, +-1.38 ms - PG-8X 2.0.13's chorus I (#312)
 *   DEEP  1.02 Hz, 2.14 ms, +-1.36 ms - PG-8X 2.0.13's chorus II (#312)
 *   FAST  6.0 Hz, 3.0 ms, +-0.3 ms - quick, shallow shimmer
 */
typedef enum {
    FM_CHORUS_OFF = 0,
    FM_CHORUS_SLOW,
    FM_CHORUS_DEEP,
    FM_CHORUS_FAST,
    FM_CHORUS_MODE_COUNT
} fm_chorus_mode;

typedef struct {
    uint32_t sample_rate;
    uint32_t lfo_phase; /* Q0.32, one LFO cycle = 2^32 */
    uint32_t lfo_inc;   /* Q0.32 per sample */
    int32_t center;     /* delay in samples, Q16.16 */
    int32_t depth;      /* sweep either side of center, samples, Q16.16 */
    uint16_t pos;       /* index of the newest sample in line */
    uint8_t mode;       /* fm_chorus_mode */
    int32_t wet_k;      /* the wet path's 1-pole coefficient, Q16 (#312) */
    int32_t wet[4];     /* its two 1-poles a side, left then right, Q8.24 */
    int32_t line[FM_CHORUS_DELAY_LEN]; /* Q8.24 >> 6: 1.0 = 2^18, within +-2.0 (#433) */
} fm_chorus;

#endif /* FM_CHORUS_STATE_H */
