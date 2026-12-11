/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The external MIDI clock's tick meter (#449); see seq_meter.h. Moved out of seq.c's clock_tick. */
#include "seq_meter.h"

/* The steps follow the ticks: the interrupt stamps each block's start on the host counter, with where
 * its clock (upos, units since the start's tick 0) had got to. So the main loop sees how far the steps are
 * from the ticks, and sets the rate they play at (units a frame): the tick length measured over the last
 * beat, plus a share of that distance, made up over a beat (CLK_PULL ticks). The units are the internal
 * clock's (a step is fs x 600): a tick is fs x 100, and a tick of dt counts is 100 x SEQ_CLK_HZ / dt units
 * a frame (fs drops out). */
#define CLK_UNITS_HZ (100u * SEQ_CLK_HZ)       /* 2.4e9: a tick's units a frame are this / dt */
#define CLK_TENTHS_COUNTS (600u * (SEQ_CLK_HZ / SEQ_CLK_PPQN))   /* 6e8: a tick's counts x tempo in tenths */
/* the loop, tuned against tests/test_seq_clock.c (+-1.5 ms jitter, a 120 -> 140 jump, a 100 -> 160 ramp) */
#define CLK_PULL 24u                           /* ticks a distance is made up in, riding the jitter */
#define CLK_PULL_MIN 3u                        /* ... from a start or a hard pull, widening to CLK_PULL */
#define CLK_PULL_RAMP 4u                       /* ... a tick wider every this many ticks */
#define CLK_FAR_US 2000u                       /* the steps this far off the ticks ... */
#define CLK_FAR_N 2u                           /* ... this many ticks running: the tempo moved, pull hard */
#define CLK_CHANGE_TICKS 6u                    /* a tempo change is seen in the last this many ticks ... */
#define CLK_CHANGE_PCT 4u                      /* ... past this % of the length: taken at once */
#define CLK_SMOOTH 16u                         /* the length is smoothed 1/this a tick */
#define CLK_VIEW 16u                           /* and again 1/this, for the tempo shown */
#define CLK_DT_MIN (SEQ_CLK_HZ / 1000u)         /* the shortest tick taken: 1 ms */
#define CLK_HOLD 75u                            /* the whole BPM shown moves when the tempo is 0.75 BPM off it */

void seq_meter_init(seq_meter *m)
{
    uint32_t i;
    m->present = 0;
    for (i = 0; i < SEQ_CLK_HIST; i++)
        m->t[i] = 0;
    m->n = m->dt = m->shown = m->target = m->k = m->view = m->whole = m->win = m->far = m->late = m->raw = 0;
    m->freq = 0;
}

/* the mean tick length over the last m lengths (m >= 1, m ticks kept since the window restarted) */
static uint32_t mean_len(const seq_meter *s, uint32_t t, uint32_t m)
{
    return (t - s->t[(s->n - 1u - m) % SEQ_CLK_HIST]) / m;
}

/* whole from view: the tempo rounded to a whole BPM, held while it is within CLK_HOLD hundredths of the
 * one shown. The edges are compared exactly, in counts (tempo x tick length is a constant), so they are
 * the same up and down: nothing truncated first (Codex: tenths held 0.71 down, 0.8 up) */
static void hold_whole(seq_meter *s)
{
    const uint64_t k = (uint64_t)CLK_TENTHS_COUNTS * 10u;   /* hundredths of a BPM x counts a tick */
    uint32_t d = (s->view + 8u) >> 4, w;
    if (!s->present || !s->view || !d)
        return;
    w = (uint32_t)((k + (uint64_t)d * 50u) / ((uint64_t)d * 100u)) * 10u;   /* rounded, in tenths */
    if (!s->whole || k >= (uint64_t)(s->whole * 10u + CLK_HOLD) * d ||
        k <= (uint64_t)(s->whole * 10u - CLK_HOLD) * d)
        s->whole = w < 10u ? 10u : w;
}

uint32_t seq_meter_tick(seq_meter *s, uint32_t t, int *held)
{
    *held = 0;
    if (!s->present) {
        s->present = 1;
        s->win = 0;
        s->dt = s->shown = s->view = s->whole = 0;
    }
    if (!s->win || !s->dt)
        s->raw = t;
    if (s->win && s->dt) {
        /* held up (a USB stall): a tick more than 1.5 lengths after the last is taken a length after it,
         * where it was due, and so are the ones that come bunched up after it (under a third of a length
         * apart), none later than it came. If the next comes a length or more on, not bunched, it was the
         * tempo slowing down: it is taken as it came, and the window starts again from it. */
        uint32_t prev = s->t[(s->n - 1u) % SEQ_CLK_HIST], gap = t - prev, raw = t - s->raw;
        s->raw = t;
        if ((!s->late && gap > s->dt + s->dt / 2u) || (s->late && raw < s->dt / 3u)) {
            uint32_t due = prev + s->dt;
            t = (int32_t)(t - due) < 0 ? t : due;
            s->late = s->late ? 2u : 1u;        /* (2: others came bunched after it) */
            *held = 1;
        } else if (s->late) {
            if (s->late == 1u) {                /* it slowed: the length is the one it came after, and
                                                 * measured again from here */
                s->win = 0;
                s->dt = raw < CLK_DT_MIN ? CLK_DT_MIN : raw;
                s->shown = s->view = s->dt << 4;
                s->freq = 0;
                s->k = 0;
            }
            s->late = 0;
        }
    }
    s->t[s->n % SEQ_CLK_HIST] = t;
    s->n++;
    s->win += s->win < SEQ_CLK_HIST;
    if (s->win > 1u) {
        /* the length over the last beat (or the ticks since a change), smoothed (1/CLK_SMOOTH a tick,
         * Q4); a change past 4 % over the last 6 ticks is a new tempo: taken at once, the window and the
         * loop's integral start again from it */
        uint32_t m = s->win - 1u < SEQ_CLK_HIST - 1u ? s->win - 1u : SEQ_CLK_HIST - 1u;
        uint32_t d = mean_len(s, t, m), now = mean_len(s, t, m < CLK_CHANGE_TICKS ? m : CLK_CHANGE_TICKS);
        uint32_t was = s->shown >> 4;
        if (!s->shown || now * 100u > was * (100u + CLK_CHANGE_PCT) || now * (100u + CLK_CHANGE_PCT) < was * 100u) {
            if (s->shown && m > CLK_CHANGE_TICKS)
                s->win = CLK_CHANGE_TICKS + 1u;  /* (only the ticks at the new tempo) */
            s->shown = s->view = (s->shown ? now : d) << 4;
            s->freq = 0;
            s->k = 0;                           /* (and the loop pulls hard again) */
        } else {
            s->shown += (uint32_t)((int32_t)((d << 4) - s->shown) / (int32_t)CLK_SMOOTH);
        }
        s->dt = (s->shown + 8u) >> 4;
        if (s->dt < CLK_DT_MIN) {               /* (past any clock: 2500 BPM) */
            s->dt = CLK_DT_MIN;
            s->shown = CLK_DT_MIN << 4;
        }
        if (s->view < CLK_DT_MIN << 4)          /* the tempo shown too: never past 2500.0 BPM */
            s->view = CLK_DT_MIN << 4;
        s->view += (uint32_t)((int32_t)(s->shown - s->view) / (int32_t)CLK_VIEW);   /* calmer, to read */
        hold_whole(s);
    }
    return t;
}

/* the clock's rate, a second-order loop on the distance e (units the ticks are ahead of the steps):
 * the frequency (freq, units a frame, Q4) follows e at 1 / (4 pull^2) a tick, and the rate is it plus e
 * made up over `pull` ticks: critically damped. The frequency starts from the measured length (a start, a
 * tempo change). From a start, or the steps far off the ticks for CLK_FAR_N ticks running, the pull is
 * tight (CLK_PULL_MIN) and widens to CLK_PULL: tick 0's own jitter and a tempo's move are taken out fast,
 * and the jitter is ridden once it's locked. 32-bit, two divides a tick, main loop only. */
static uint32_t set_rate(seq_meter *s, int32_t e, uint32_t fs, int fresh)
{
    int32_t fpt = seq_frames_q8((int32_t)s->dt, fs) >> 8, inc;   /* frames a tick */
    int32_t pull, far = (int32_t)(fs * CLK_FAR_US / 1000000u) * (int32_t)(CLK_UNITS_HZ / s->dt);
    if (e > far || e < -far) {                  /* off by more than jitter, CLK_FAR_N ticks running: the
                                                 * tempo moved, pull hard */
        if (++s->far >= CLK_FAR_N)
            s->k = 0;
    } else {
        s->far = 0;
    }
    pull = (int32_t)(s->k / CLK_PULL_RAMP);
    pull = pull < (int32_t)CLK_PULL_MIN ? (int32_t)CLK_PULL_MIN : pull > (int32_t)CLK_PULL ? (int32_t)CLK_PULL : pull;
    e = e > (1 << 23) ? (1 << 23) : e < -(1 << 23) ? -(1 << 23) : e;
    if (fresh || !s->freq)
        s->freq = (int32_t)((CLK_UNITS_HZ / s->dt) << 4);
    else if (fpt > 0)
        s->freq += e * 16 / (4 * pull * pull) / fpt;
    inc = (s->freq >> 4) + (fpt > 0 ? e / (pull * fpt) : 0);
    return (uint32_t)(inc < 1 ? 1 : inc);
}

uint32_t seq_meter_start(seq_meter *s, uint32_t tempo_tenths, uint32_t fs)
{
    if (!s->dt) {                               /* (a clock that starts with the start: its length is the
                                                 * pattern's tempo's until a second tick) */
        s->dt = CLK_TENTHS_COUNTS / tempo_tenths;
        s->shown = 0;                           /* (the second tick measures it outright) */
    }
    s->target = 0;
    s->k = 0;
    return set_rate(s, 0, fs, 1);
}

uint32_t seq_meter_follow(seq_meter *s, uint32_t t, uint32_t blk_t, uint32_t blk_u, uint32_t blk_inc, uint32_t fs,
                          int held)
{
    int32_t f;
    uint32_t at;
    if (!s->dt)
        return 0;
    s->target += fs * 100u;
    s->k++;
    if (held)                                   /* (a held-up tick: counted, the rate left till one comes
                                                 * as it should) */
        return 0;
    f = seq_frames_q8((int32_t)(t - blk_t), fs);    /* where the steps were at this tick, against it */
    at = blk_u + (uint32_t)(f >> 8) * blk_inc + (((uint32_t)f & 255u) * blk_inc >> 8);   /* (f < 0: wraps
                                                 * as the signed sum would, with no overflow) */
    return set_rate(s, (int32_t)(s->target - at), fs, 0);
}

uint32_t seq_meter_poll(seq_meter *s, uint32_t t)
{
    uint32_t gone = 3u * s->dt > SEQ_METER_GONE_MIN ? 3u * s->dt : SEQ_METER_GONE_MIN;
    uint32_t since = t - s->t[(s->n - 1u) % SEQ_CLK_HIST];
    if (!s->present)
        return SEQ_METER_ON_TIME;
    if (since > gone) {
        s->present = 0;
        return SEQ_METER_GONE;
    }
    return since > s->dt + s->dt / 2u ? SEQ_METER_LATE : SEQ_METER_ON_TIME;
}

uint32_t seq_meter_present(const seq_meter *m)
{
    return m->present;
}

uint32_t seq_meter_tempo(const seq_meter *m)
{
    return m->present && m->view ? CLK_TENTHS_COUNTS / ((m->view + 8u) >> 4) : 0;
}

uint32_t seq_meter_tempo_whole(const seq_meter *m)
{
    return m->present ? m->whole : 0;
}
