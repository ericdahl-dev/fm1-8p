/* The clock's tick meter (#449): tick times in, a tick length, a rate and the tempo to show out. Main loop
 * only, no render blocks. Every figure below is the meter's own (firmware/seq_meter.c), as it was in
 * seq.c's clock_tick at main 6f72f55 (cited there). */
#include "../firmware/seq_meter.h"

static seq_meter sm;

/* a tick every `len` counts from `t0`, `n` of them; returns the last tick's time */
static uint32_t sm_ticks(seq_meter *m, uint32_t t0, uint32_t len, uint32_t n)
{
    uint32_t i, t = t0;
    int held;
    for (i = 0; i < n; i++, t += len)
        seq_meter_tick(m, t, &held);
    return t - len;
}

/* 120 BPM at 24 ticks a beat on the 24 MHz counter: a tick is 24e6 x 60 / (120 x 24) = 500000 counts
 * (seq.h:40-41). The tempo shown is CLK_TENTHS_COUNTS / length = 6e8 / 500000 = 1200 tenths (seq.c:605,
 * seq_clock_tempo at 921), and the whole BPM rounds and holds it (hold_whole, 718-728): 1200. */
TT_TEST(seq_meter_reads_a_steady_clocks_tempo)
{
    seq_meter_init(&sm);
    TT_CHECK(!seq_meter_present(&sm));
    TT_CHECK_EQ(seq_meter_tempo(&sm), 0u);
    sm_ticks(&sm, 1000u, 500000u, 30u);
    TT_CHECK(seq_meter_present(&sm));
    TT_CHECK_EQ(seq_meter_tempo(&sm), 1200u);
    TT_CHECK_EQ(seq_meter_tempo_whole(&sm), 1200u);
}

/* A jump from 120 to 140 BPM (428571 counts a tick) is a new tempo once the last 6 ticks' mean is past 4 %
 * of the length (seq.c:612-613, 775-780): read by the 6th tick at 140, as main's clock_tick reads it through
 * seq's API (device-runs/449/probe/probe-main.txt: 1200, 1260, 1260, 1326, 1326, 1400; the whole BPM 1330
 * at the 4th). */
TT_TEST(seq_meter_reads_a_tempo_change_within_six_ticks)
{
    static const uint32_t tempo[6] = {1200u, 1260u, 1260u, 1326u, 1326u, 1400u};
    static const uint32_t whole[6] = {1200u, 1260u, 1260u, 1330u, 1330u, 1400u};
    uint32_t i, t;
    int held;
    seq_meter_init(&sm);
    t = sm_ticks(&sm, 1000u, 500000u, 30u);
    for (i = 0; i < 6u; i++) {
        t += 428571u;
        seq_meter_tick(&sm, t, &held);
        TT_CHECK_EQ(seq_meter_tempo(&sm), tempo[i]);
        TT_CHECK_EQ(seq_meter_tempo_whole(&sm), whole[i]);
    }
}

/* Every other tick 1.5 ms (36000 counts) late at 120 BPM: the tempo shown moves within 1198..1199 tenths
 * and the whole BPM holds at 1200 (CLK_HOLD, seq.c:713; the probe's ticks 50..199). */
TT_TEST(seq_meter_holds_the_whole_bpm_against_jitter)
{
    uint32_t i;
    int held;
    seq_meter_init(&sm);
    for (i = 0; i < 200u; i++) {
        seq_meter_tick(&sm, 1000u + i * 500000u + (i & 1u ? 36000u : 0u), &held);
        if (i >= 50u) {
            TT_CHECK(seq_meter_tempo(&sm) >= 1198u && seq_meter_tempo(&sm) <= 1199u);
            TT_CHECK_EQ(seq_meter_tempo_whole(&sm), 1200u);
        }
    }
}

/* A tick more than 1.5 lengths after the last is held up (a USB stall), taken a length after the last;
 * one bunched after it (under a third of a length on) too, at a length after that; the next on time is
 * taken as it came (seq.c:742-763). Here 1000000 counts, then 100000, then 500000 on: the tempo stays
 * 1200, 1200, 1199 (the probe's B). */
TT_TEST(seq_meter_takes_a_held_up_tick_when_it_was_due)
{
    uint32_t last;
    int held;
    seq_meter_init(&sm);
    last = sm_ticks(&sm, 1000u, 500000u, 30u);
    TT_CHECK_EQ(seq_meter_tick(&sm, last + 1000000u, &held), last + 500000u);
    TT_CHECK(held);
    TT_CHECK_EQ(seq_meter_tempo(&sm), 1200u);
    TT_CHECK_EQ(seq_meter_tick(&sm, last + 1100000u, &held), last + 1000000u);
    TT_CHECK(held);
    TT_CHECK_EQ(seq_meter_tempo(&sm), 1200u);
    TT_CHECK_EQ(seq_meter_tick(&sm, last + 1600000u, &held), last + 1600000u);
    TT_CHECK(!held);
    TT_CHECK_EQ(seq_meter_tempo(&sm), 1199u);
}

/* After a late tick, the next a length or more on and not bunched is the tempo slowing: its length is
 * taken at once and the window starts again from it (seq.c:754-761). 2 lengths, then 1000000 counts on:
 * 600 tenths (the probe's B2). */
TT_TEST(seq_meter_takes_a_slow_down_after_a_late_tick_at_once)
{
    uint32_t last;
    int held;
    seq_meter_init(&sm);
    last = sm_ticks(&sm, 1000u, 500000u, 30u);
    seq_meter_tick(&sm, last + 1000000u, &held);
    TT_CHECK(held);
    TT_CHECK_EQ(seq_meter_tick(&sm, last + 2000000u, &held), last + 2000000u);
    TT_CHECK(!held);
    TT_CHECK_EQ(seq_meter_tempo(&sm), 600u);
}

/* A start's tick 0 on a 120 BPM clock: the rate is a tick's units a frame, 100 x SEQ_CLK_HZ / length =
 * 2.4e9 / 500000 = 4800 (seq.c:604, set_rate 685-705), at any fs, from the length measured, not the
 * pattern's tempo (900 tenths here); on the next tick with the steps where they should be (a tick is
 * fs x 100 units, seq.c:602) it stays 4800; 20000 units behind it rises to 4807, 20000 ahead it falls to
 * 4793 (the probe's C, through seq's API). A tick held up leaves the rate (0) but is counted: the next,
 * 500000 counts after it with the steps 5 ticks on, is 4800 again (the probe's C). */
TT_TEST(seq_meter_follows_the_ticks_from_a_start)
{
    uint32_t t;
    int held;
    seq_meter_init(&sm);
    t = sm_ticks(&sm, 1000u, 500000u, 30u) + 500000u;
    seq_meter_tick(&sm, t, &held);
    TT_CHECK_EQ(seq_meter_start(&sm, 900u, 44100u), 4800u);
    t += 500000u;
    seq_meter_tick(&sm, t, &held);
    TT_CHECK_EQ(seq_meter_follow(&sm, t, t, 4410000u, 4800u, 44100u, held), 4800u);
    t += 500000u;
    seq_meter_tick(&sm, t, &held);
    TT_CHECK_EQ(seq_meter_follow(&sm, t, t, 8820000u - 20000u, 4800u, 44100u, held), 4807u);
    t += 500000u;
    seq_meter_tick(&sm, t, &held);
    TT_CHECK_EQ(seq_meter_follow(&sm, t, t, 13230000u + 20000u, 4807u, 44100u, held), 4793u);
    t = seq_meter_tick(&sm, t + 1000000u, &held);       /* (taken a length on: t + 500000) */
    TT_CHECK(held);
    TT_CHECK_EQ(seq_meter_follow(&sm, t, t + 500000u, 17640000u, 4793u, 44100u, held), 0u);
    t -= 500000u;
    t += 1500000u;
    TT_CHECK_EQ(seq_meter_tick(&sm, t, &held), t);
    TT_CHECK_EQ(seq_meter_follow(&sm, t, t, 22050000u, 4793u, 44100u, held), 4800u);
}

/* A clock that starts with the start has no length yet: the pattern's tempo stands in till a second tick
 * (seq.c:795-800). At 1200 tenths that is 6e8 / 1200 = 500000 counts: 4800 units a frame. */
TT_TEST(seq_meter_starts_on_the_patterns_tempo_before_a_length)
{
    int held;
    seq_meter_init(&sm);
    seq_meter_tick(&sm, 1000u, &held);
    TT_CHECK_EQ(seq_meter_start(&sm, 1200u, 44100u), 4800u);
}

/* Polled with no tick since the last: late past 1.5 lengths (seq.c:899), gone past 3 lengths or 250 ms
 * (6e6 counts), whichever is longer (seq.c:617, 890). At 120 BPM 3 lengths is 1.5e6, so 250 ms holds; at
 * 20 BPM (3e6 counts a tick) 3 lengths, 9e6, does. Gone: no clock, no tempo. */
TT_TEST(seq_meter_is_late_after_a_length_and_a_half_and_gone_after_three_or_250_ms)
{
    uint32_t last;
    seq_meter_init(&sm);
    TT_CHECK_EQ(seq_meter_poll(&sm, 5000000u), SEQ_METER_ON_TIME);   /* (no clock: nothing to wait on) */
    last = sm_ticks(&sm, 1000u, 500000u, 30u);
    TT_CHECK_EQ(seq_meter_poll(&sm, last + 750000u), SEQ_METER_ON_TIME);
    TT_CHECK_EQ(seq_meter_poll(&sm, last + 750001u), SEQ_METER_LATE);
    TT_CHECK_EQ(seq_meter_poll(&sm, last + 6000000u), SEQ_METER_LATE);
    TT_CHECK(seq_meter_present(&sm));
    TT_CHECK_EQ(seq_meter_poll(&sm, last + 6000001u), SEQ_METER_GONE);
    TT_CHECK(!seq_meter_present(&sm));
    TT_CHECK_EQ(seq_meter_tempo(&sm), 0u);
    TT_CHECK_EQ(seq_meter_tempo_whole(&sm), 0u);
    seq_meter_init(&sm);
    last = sm_ticks(&sm, 1000u, 3000000u, 30u);
    TT_CHECK_EQ(seq_meter_poll(&sm, last + 9000000u), SEQ_METER_LATE);
    TT_CHECK_EQ(seq_meter_poll(&sm, last + 9000001u), SEQ_METER_GONE);
}

static void run_seq_meter_tests(void)
{
    TT_RUN(seq_meter_is_late_after_a_length_and_a_half_and_gone_after_three_or_250_ms);
    TT_RUN(seq_meter_follows_the_ticks_from_a_start);
    TT_RUN(seq_meter_starts_on_the_patterns_tempo_before_a_length);
    TT_RUN(seq_meter_reads_a_steady_clocks_tempo);
    TT_RUN(seq_meter_reads_a_tempo_change_within_six_ticks);
    TT_RUN(seq_meter_holds_the_whole_bpm_against_jitter);
    TT_RUN(seq_meter_takes_a_held_up_tick_when_it_was_due);
    TT_RUN(seq_meter_takes_a_slow_down_after_a_late_tick_at_once);
}
