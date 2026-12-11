/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The external MIDI clock's tick meter (#38, #449), main loop only: tick times in (the host's 24 MHz
 * counter), a tick length, the tempo to show and the rate the steps follow at out. It holds up a tick
 * held up (a USB stall), takes a tempo change at once, and holds the whole BPM shown against jitter.
 * seq is its only caller: seq keeps the transport (start, stop, the handoff to the audio interrupt) and
 * stays the only writer of what the interrupt reads. Plain C99, no float. */
#ifndef SEQ_METER_H
#define SEQ_METER_H

#include <stdint.h>

/* #38: external MIDI clock, 24 ticks a quarter note (6 a step), its times on the host's 24 MHz
 * counter (fm1-dock's ticks()) */
#define SEQ_CLK_HZ 24000000u
#define SEQ_CLK_PPQN 24u
#define SEQ_CLK_HIST 25u                /* ticks kept for the tempo: a beat's worth of lengths */
#define SEQ_METER_GONE_MIN (SEQ_CLK_HZ / 4u)    /* gone: no tick for 250 ms, or 3 ticks if longer */
enum { SEQ_METER_ON_TIME = 0, SEQ_METER_LATE = 1, SEQ_METER_GONE = 2 };   /* seq_meter_poll */

/* frames in `counts` of the host counter at fs, Q8 (counts within +-2^23: 0.35 s). A frame is taken
 * as a whole number of counts (544 at 44.1 kHz for 544.2): 4e-4 off, 2 us over a block. 32-bit. The
 * meter's and the audio interrupt's (seq_render: how long ago a start's tick 0 was). */
static inline int32_t seq_frames_q8(int32_t counts, uint32_t fs)
{
    uint32_t per = SEQ_CLK_HZ / (fs ? fs : 44100u);
    int32_t c = counts > (1 << 23) ? (1 << 23) : counts < -(1 << 23) ? -(1 << 23) : counts;
    return c < 0 ? -(int32_t)(((uint32_t)-c << 8) / per) : (int32_t)(((uint32_t)c << 8) / per);
}

typedef struct {
    uint8_t present;                    /* ticks are coming (none for the time out: gone) */
    uint32_t t[SEQ_CLK_HIST];           /* the last ticks' times, a ring (n is the next slot) */
    uint32_t n;                         /* ticks since the clock appeared */
    uint32_t dt;                        /* a tick's length now, host counts (0: not measured yet) */
    uint32_t shown;                     /* the tick length, smoothed, Q4 (the rate's) */
    uint32_t view;                      /* smoothed again, Q4: the tempo shown */
    uint32_t whole;                     /* view in whole BPM, tenths, held: it moves only past CLK_HOLD
                                         * of it, so a clock's jitter can't flip the digits */
    int32_t freq;                       /* the loop's integral, units a frame, Q4 */
    uint32_t win;                       /* ticks in the length's window (since a tempo change) */
    uint32_t target;                    /* the units the latest tick should be at, from tick 0 */
    uint32_t k;                         /* ticks since the start's tick 0 (or the loop's last hard pull) */
    uint32_t far;                       /* ticks running the steps have been far off them */
    uint32_t late;                      /* the last tick came held up, and was taken when it was due (1;
                                         * 2: and more came bunched after it) */
    uint32_t raw;                       /* when the last tick came (t has when it was taken) */
} seq_meter;

void seq_meter_init(seq_meter *m);

/* A tick at host time t: the length and the tempo shown measured again. Returns the time it is taken at
 * (a tick held up: when it was due) and *held, whether it was held up. The first tick makes the clock
 * present. */
uint32_t seq_meter_tick(seq_meter *m, uint32_t t, int *held);

/* A start's tick 0 (after seq_meter_tick), at fs: the loop starts again, from the measured length, or
 * with none yet from TEMPO_TENTHS (the pattern's, till a second tick). Returns the rate the steps play at
 * (units a frame; a step is fs x 600). */
uint32_t seq_meter_start(seq_meter *m, uint32_t tempo_tenths, uint32_t fs);

/* A tick taken at t (seq_meter_tick's time and *held) while following, against the block stamped last:
 * its host time BLK_T, the clock it had got to BLK_U and its rate BLK_INC. Returns the new rate, or 0 to
 * leave it as it is (a tick held up, or no length yet). */
uint32_t seq_meter_follow(seq_meter *m, uint32_t t, uint32_t blk_t, uint32_t blk_u, uint32_t blk_inc, uint32_t fs,
                          int held);

/* No tick since the last, at host time t: SEQ_METER_LATE past 1.5 lengths, SEQ_METER_GONE (and the clock
 * no longer present) past 3 lengths or SEQ_METER_GONE_MIN, whichever is longer; else SEQ_METER_ON_TIME (so
 * too with no clock). */
uint32_t seq_meter_poll(seq_meter *m, uint32_t t);

uint32_t seq_meter_present(const seq_meter *m);
/* the tempo shown, tenths of a BPM (0: no clock) */
uint32_t seq_meter_tempo(const seq_meter *m);
/* the tempo shown in whole BPM, in tenths, held against jitter (0: no clock) */
uint32_t seq_meter_tempo_whole(const seq_meter *m);

#endif
