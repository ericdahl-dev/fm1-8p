/*
 * The engine's filter held to the filter as merged in #25 (filter_oracle.c, test-only: its 64-bit
 * processing on the engine's own state and setters): whatever arithmetic the engine uses, its output
 * must stay within the stated error of that reference.
 */
#include "filter_oracle.c"

#define ORACLE_RATE 44100u

/* Q8.24 input: two naive saws (130.8 and 196 Hz), 0.4 each: a chord with plenty of harmonics. */
static int32_t oracle_input(size_t i)
{
    double a = fmod(130.81 * (double)i / ORACLE_RATE, 1.0), b = fmod(196.0 * (double)i / ORACLE_RATE, 1.0);
    return (int32_t)lround(0.4 * 16777216.0 * ((2.0 * a - 1.0) + (2.0 * b - 1.0)));
}

/* The full patch's cutoff: up from `base` by `amount` cents over 5 ms (the attack), then down to half
 * of it over 300 ms (the decay to sustain 500), set every 16 samples as the engine does. */
static int32_t oracle_cutoff_at(size_t i, int32_t base, int32_t amount)
{
    double t = (double)(i - i % 16) / ORACLE_RATE, env;
    env = t < 0.005 ? t / 0.005 : t < 0.305 ? 1.0 - 0.5 * (t - 0.005) / 0.3 : 0.5;
    return base + (int32_t)lround(amount * env);
}

/* SNR in dB of the engine's filter against the oracle, both run on oracle_input for 1 s with the
 * given settings; 999 when they match exactly. The engine's filter here is the per-sample reference
 * (filter_sample.c), which runs fm_filter_block beside it on every sample. `full`: through
 * fm_filter_process (every sample the whole filter), else fm_filter_run (the wide-open case as a wire). */
static double oracle_snr_db_via(int32_t base, int32_t amount, int32_t res, uint8_t hp, int full)
{
    static fm_filter f;
    static fm_filter o;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE);
    double sig = 0, err = 0;
    size_t i;
    fm_filter_reset(&f);
    fm_filter_reset(&o);
    fm_filter_set_resonance(&f, res);
    fm_filter_set_resonance(&o, res);
    fm_filter_set_highpass(&f, hp, rate);
    fm_filter_set_highpass(&o, hp, rate);
    for (i = 0; i < ORACLE_RATE; i++) {
        int32_t x = oracle_input(i), y, r;
        if (i % 16 == 0) {
            fm_filter_set_cutoff(&f, oracle_cutoff_at(i, base, amount), rate);
            fm_filter_set_cutoff(&o, oracle_cutoff_at(i, base, amount), rate);
        }
        y = full ? fm_filter_process(&f, x) : fm_filter_run(&f, x);
        r = oracle_filter_process(&o, x);
        sig += (double)r * r;
        err += ((double)y - r) * ((double)y - r);
    }
    return err == 0 ? 999.0 : 10.0 * log10(sig / err);
}

static double oracle_snr_db(int32_t base, int32_t amount, int32_t res, uint8_t hp)
{
    return oracle_snr_db_via(base, amount, res, hp, 0);
}

/* CPU test step F's patch (resonance 700): cutoff 10500 swept +3600 cents, resonance 700, highpass step 1. */
TT_TEST(filter_matches_the_reference_on_the_full_patch)
{
    double snr = oracle_snr_db(10500, 3600, 700, 1);
    printf("    full patch: %.1f dB SNR against the reference\n", snr);
    TT_CHECK(snr >= 90.0);
}

/* The default patch: the filter fully open, no resonance, highpass off: a wire (the render skips the
 * filter for it, render_plain), so this checks the wire. */
TT_TEST(filter_matches_the_reference_on_the_default_patch)
{
    double snr = oracle_snr_db(FM_FILTER_OPEN_CENTS, 0, 0, 0);
    printf("    default patch, fast path: %.1f dB SNR against the reference\n", snr);
    TT_CHECK(snr >= 90.0);
}

/* The default patch through the whole filter, which the wire stands in for (and what an input beyond
 * the filter's hold takes). */
TT_TEST(filter_matches_the_reference_on_the_default_patch_full_path)
{
    double snr = oracle_snr_db_via(FM_FILTER_OPEN_CENTS, 0, 0, 0, 1);
    printf("    default patch, full path: %.1f dB SNR against the reference\n", snr);
    TT_CHECK(snr >= 90.0);
}

/* Frequency of a ringing output from its upward zero crossings in seconds 3..4; 0 if it has died. */
static double oracle_ring_hz(const int32_t *y, size_t n)
{
    double first = -1, last = -1;
    int crossings = 0;
    size_t i;
    for (i = n > 3 * (size_t)ORACLE_RATE ? 3 * (size_t)ORACLE_RATE : 1; i < n; i++)
        if (y[i - 1] < 0 && y[i] >= 0) {
            double t = (double)i - 1 + (double)-y[i - 1] / ((double)y[i] - y[i - 1]);
            if (first < 0) first = t;
            last = t;
            crossings++;
        }
    return crossings > 1 ? ORACLE_RATE * (crossings - 1) / (last - first) : 0;
}

/* At resonance 1000 the lowpass rings long after one impulse; its pitch stays within 1 cent of the
 * reference's at every cutoff. */
TT_TEST(self_oscillation_pitch_matches_the_reference)
{
    static const int32_t cutoffs[] = { 2400, 4800, 6900, 9000, 10500, 12000, 13000 };
    static int32_t y[4 * ORACLE_RATE], r[4 * ORACLE_RATE];
    static fm_filter f;
    static fm_filter o;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE);
    size_t c, i;
    for (c = 0; c < sizeof cutoffs / sizeof cutoffs[0]; c++) {
        double hy, hr, cents;
        fm_filter_reset(&f);
        fm_filter_reset(&o);
        fm_filter_set_resonance(&f, 1000);
        fm_filter_set_resonance(&o, 1000);
        fm_filter_set_cutoff(&f, cutoffs[c], rate);
        fm_filter_set_cutoff(&o, cutoffs[c], rate);
        for (i = 0; i < 4 * (size_t)ORACLE_RATE; i++) {
            y[i] = fm_filter_run(&f, i == 0 ? 1 << 24 : 0);
            r[i] = oracle_filter_process(&o, i == 0 ? 1 << 24 : 0);
        }
        hy = oracle_ring_hz(y, (size_t)ORACLE_RATE / 4);   /* (it rings down: its first quarter second) */
        hr = oracle_ring_hz(r, (size_t)ORACLE_RATE / 4);
        cents = hr > 0 && hy > 0 ? 1200.0 * log2(hy / hr) : 9999.0;
        printf("    cutoff %5d: rings at %8.2f Hz, reference %8.2f Hz (%+.3f cent)\n", (int)cutoffs[c], hy, hr,
               cents);
        TT_CHECK(fabs(cents) <= 1.0);
    }
}

/* 1 if every voice's filter state (the sections' and the highpass's) is within its bound. */
static int oracle_states_bounded(const fm_engine *e)
{
    size_t v, i;
    for (v = 0; v < FM_MAX_VOICES; v++) {
        const fm_filter *f = fm_vfilter_filter(fm_voice_filter(&e->voices[v]));
        if (f->hp > FILTER_BOUND || f->hp < -FILTER_BOUND) return 0;
        for (i = 0; i < 4; i++)
            if (f->s[i] > FILTER_STATE_BOUND || f->s[i] < -FILTER_STATE_BOUND) return 0;
    }
    return 1;
}

/* Full resonance on an 8-voice chord of loud saws, the filter swept by its envelope and the
 * highpass on: after every sample, every voice's filter state, the highpass's too, stays within
 * the soft clip's bound (no overflow, no runaway), held for 2 s and through a 250 ms release, and
 * the chord is silent in the last half second. */
TT_TEST(full_resonance_8_voice_chord_stays_bounded)
{
    static const uint8_t chord[8] = { 36, 43, 48, 52, 55, 60, 64, 67 };
    static fm_engine e;
    int16_t out[2];
    size_t n, i;
    int bounded = 1, loud_after = 0;
    TT_CHECK_EQ(fm_engine_init(&e, ORACLE_RATE, 8), FM_OK);
    fm_engine_set_param(&e, FM_PARAM_FILTER_CUTOFF_CENTS, 6900);
    fm_engine_set_param(&e, FM_PARAM_FILTER_RESONANCE, 1000);
    fm_engine_set_param(&e, FM_PARAM_FILTER_ENV_AMOUNT_CENTS, 3600);
    fm_engine_set_param(&e, FM_PARAM_HIGHPASS_STEP, 1);
    /* tau 25 ms: idle (-80 dB) in 230 ms, before the last half second */
    fm_engine_set_param(&e, FM_PARAM_AMP_RELEASE_MS, 25);
    for (i = 0; i < 8; i++)
        fm_engine_note_on(&e, chord[i], 127);
    for (n = 0; n < 2 * (size_t)ORACLE_RATE; n++) {           /* 2 s held */
        fm_engine_render(&e, out, 1);
        bounded &= oracle_states_bounded(&e);
    }
    for (i = 0; i < 8; i++)
        fm_engine_note_off(&e, chord[i]);
    for (n = 0; n < ORACLE_RATE; n++) {                       /* 1 s released */
        fm_engine_render(&e, out, 1);
        bounded &= oracle_states_bounded(&e);
        if (n >= ORACLE_RATE / 2)                             /* the last half second */
            loud_after |= out[0] != 0 || out[1] != 0;
    }
    TT_CHECK(bounded);
    TT_CHECK(!loud_after);
}

/* Up to +-31.9 (far beyond any oscillator, which stays near +-1.0) the filter matches the reference
 * exactly at full resonance with the strongest highpass: a square wave at that level through a
 * cutoff swept over the whole range. */
TT_TEST(loud_input_matches_the_reference_exactly)
{
    static fm_filter f;
    static fm_filter o;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE);
    size_t i;
    int same = 1;
    fm_filter_reset(&f);
    fm_filter_reset(&o);
    fm_filter_set_resonance(&f, 1000);
    fm_filter_set_resonance(&o, 1000);
    fm_filter_set_highpass(&f, 3, rate);
    fm_filter_set_highpass(&o, 3, rate);
    for (i = 0; i < ORACLE_RATE; i++) {
        int32_t x = (i / 50) % 2 ? (int32_t)(31.9 * 16777216.0) : -(int32_t)(31.9 * 16777216.0);
        if (i % 16 == 0) {
            int32_t c = (int32_t)(i * FM_FILTER_OPEN_CENTS / ORACLE_RATE);
            fm_filter_set_cutoff(&f, c, rate);
            fm_filter_set_cutoff(&o, c, rate);
        }
        same &= fm_filter_run(&f, x) == oracle_filter_process(&o, x);
    }
    TT_CHECK(same);
}

/* The resonant top (#168) takes its coefficients from tables, whose z3 reaches 1.890 and t c^2 1.086 (44.1 kHz,
 * the cutoff knot at 14170, resonance 795): the section-2 input bound of the overflow proof in filter.c rests on
 * them. A square at +-31.9 through the strongest highpass matches the reference bit for bit at the handover's
 * end (112), at the table's resonance knots up to 935 and at the knob's 1000, at 44.1 and 48 kHz: a sweep over
 * the whole range, then one held in the resonant top (11500 cents to open). */
TT_TEST(loud_input_matches_the_reference_at_the_resonant_top)
{
    static const int32_t res[] = { 112, 575, 795, 935, 1000 };
    static const uint32_t rates[] = { 44100u, 48000u };
    static fm_filter f;
    static fm_filter o;
    size_t r, k, i, differ = 0;
    for (k = 0; k < sizeof rates / sizeof rates[0]; k++)
        for (r = 0; r < sizeof res / sizeof res[0]; r++) {
            int32_t rate = fm_filter_rate_cents(rates[k]);
            fm_filter_reset(&f);
            fm_filter_reset(&o);
            fm_filter_set_resonance(&f, res[r]);
            fm_filter_set_resonance(&o, res[r]);
            fm_filter_set_highpass(&f, 3, rate);
            fm_filter_set_highpass(&o, 3, rate);
            for (i = 0; i < 2 * (size_t)rates[k]; i++) {
                int32_t x = (i / 50) % 2 ? (int32_t)(31.9 * 16777216.0) : -(int32_t)(31.9 * 16777216.0);
                if (i % 16 == 0) {
                    int32_t c = i < rates[k] ? (int32_t)(i * FM_FILTER_OPEN_CENTS / rates[k])
                                             : 11500 + (int32_t)((i - rates[k]) * (FM_FILTER_OPEN_CENTS - 11500) / rates[k]);
                    fm_filter_set_cutoff(&f, c, rate);
                    fm_filter_set_cutoff(&o, c, rate);
                }
                differ += fm_filter_run(&f, x) != oracle_filter_process(&o, x);
            }
        }
    printf("    resonant top, +-31.9: %lu of %lu samples differ from the reference\n", (unsigned long)differ,
           (unsigned long)(2 * 2 * (44100 + 48000) / 2 * 5));
    TT_CHECK_EQ(differ, 0);
}

/* Q8.24 has headroom to +-128.0, and the filter must match the reference bit for bit over all of
 * it: a loud DC offset (40.0) with a 0.5 sine through the strongest highpass, which takes the
 * offset out, at every lowpass setting from open down to a resonant 2400 cents. */
TT_TEST(input_beyond_32_matches_the_reference_exactly)
{
    static const int32_t cutoffs[] = { FM_FILTER_OPEN_CENTS, 14000, 9000, 2400 };
    static const int32_t dcs[] = { 40, 100, -127 };
    static fm_filter f;
    static fm_filter o;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE);
    size_t c, d, i, differ = 0;
    for (d = 0; d < sizeof dcs / sizeof dcs[0]; d++)
        for (c = 0; c < sizeof cutoffs / sizeof cutoffs[0]; c++) {
            fm_filter_reset(&f);
            fm_filter_reset(&o);
            fm_filter_set_resonance(&f, c == 3 ? 900 : 0);
            fm_filter_set_resonance(&o, c == 3 ? 900 : 0);
            fm_filter_set_highpass(&f, 3, rate);
            fm_filter_set_highpass(&o, 3, rate);
            fm_filter_set_cutoff(&f, cutoffs[c], rate);
            fm_filter_set_cutoff(&o, cutoffs[c], rate);
            for (i = 0; i < ORACLE_RATE; i++) {
                int32_t x = (int32_t)lround(16777216.0 * (dcs[d] + 0.5 * sin(6.283185307179586 * 440.0 * (double)i / ORACLE_RATE)));
                differ += fm_filter_run(&f, x) != oracle_filter_process(&o, x);
            }
        }
    printf("    input beyond 32: %lu of %lu samples differ from the reference\n", (unsigned long)differ,
           (unsigned long)(12 * ORACLE_RATE));
    TT_CHECK_EQ(differ, 0);
}

/* Highpass step 4, the bass boost, is held to the reference bit for bit like the highpass: on a
 * chord of saws and on inputs far beyond any oscillator (a +-31.9 square, and a sine on a DC
 * offset of 40, 100 and -127, the top of Q8.24), with the lowpass open and at a resonant 9000
 * cents. It is never the wire: fm_filter_run takes the whole filter. */
TT_TEST(bass_boost_matches_the_reference_exactly)
{
    static const int32_t dcs[] = { 0, 0, 40, 100, -127 };
    static fm_filter f;
    static fm_filter o;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE);
    size_t c, d, i, differ = 0;
    for (d = 0; d < sizeof dcs / sizeof dcs[0]; d++)
        for (c = 0; c < 2; c++) {
            fm_filter_reset(&f);
            fm_filter_reset(&o);
            fm_filter_set_resonance(&f, c ? 900 : 0);
            fm_filter_set_resonance(&o, c ? 900 : 0);
            fm_filter_set_highpass(&f, 4, rate);
            fm_filter_set_highpass(&o, 4, rate);
            fm_filter_set_cutoff(&f, c ? 9000 : FM_FILTER_OPEN_CENTS, rate);
            fm_filter_set_cutoff(&o, c ? 9000 : FM_FILTER_OPEN_CENTS, rate);
            TT_CHECK(!fm_filter_is_wire(&f));
            for (i = 0; i < ORACLE_RATE; i++) {
                int32_t x = d == 0   ? oracle_input(i)
                            : d == 1 ? ((i / 50) % 2 ? (int32_t)(31.9 * 16777216.0) : -(int32_t)(31.9 * 16777216.0))
                                     : (int32_t)lround(16777216.0 * (dcs[d] + 0.5 * sin(6.283185307179586 * 440.0 * (double)i / ORACLE_RATE)));
                differ += fm_filter_run(&f, x) != oracle_filter_process(&o, x);
            }
        }
    printf("    bass boost: %lu of %lu samples differ from the reference\n", (unsigned long)differ,
           (unsigned long)(10 * ORACLE_RATE));
    TT_CHECK_EQ(differ, 0);
}

/* The bass boost at the loudest input level (#98's LEVEL_MAX, 1.70, at resonance 500 to 625):
 * +31.99 held until the boost's lowpass is full (the boost then gives about 73), with 4-sample
 * dips to -31.99 that swing the faster ladder negative while the boost's state stays up. The level times
 * that, less the negative feedback, reaches 131.4 at resonance 625 and 13500 cents (a probe of the
 * reference over resonance, cutoff and dip length), past Q8.24's 128: it must not wrap 32 bits.
 * Held to the reference bit for bit. */
TT_TEST(bass_boost_at_the_loudest_level_matches_the_reference)
{
    static const int32_t res[] = { 500, 625 };
    static const int32_t cut[] = { 9000, 13500 };
    static fm_filter f;
    static fm_filter o;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE);
    size_t r, c, i, differ = 0;
    for (r = 0; r < sizeof res / sizeof res[0]; r++)
        for (c = 0; c < sizeof cut / sizeof cut[0]; c++) {
            fm_filter_reset(&f);
            fm_filter_reset(&o);
            fm_filter_set_resonance(&f, res[r]);
            fm_filter_set_resonance(&o, res[r]);
            fm_filter_set_highpass(&f, 4, rate);
            fm_filter_set_highpass(&o, 4, rate);
            fm_filter_set_cutoff(&f, cut[c], rate);
            fm_filter_set_cutoff(&o, cut[c], rate);
            for (i = 0; i < ORACLE_RATE; i++) {
                size_t k = i % 4404; /* 4400 samples up, then 4 down */
                int32_t x = k < 4400 ? (int32_t)(31.99 * 16777216.0) : -(int32_t)(31.99 * 16777216.0);
                differ += fm_filter_run(&f, x) != oracle_filter_process(&o, x);
            }
        }
    printf("    bass boost at the loudest level: %lu samples differ from the reference\n",
           (unsigned long)differ);
    TT_CHECK_EQ(differ, 0);
}

/* Any int32 input, even the extremes, gives a bounded output, within the ladder's hold: no overflow, whatever the setting. */
TT_TEST(extreme_input_stays_bounded)
{
    static fm_filter f;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE);
    size_t i, c;
    for (c = 0; c <= (size_t)FM_FILTER_OPEN_CENTS; c += 1200) {
        fm_filter_reset(&f);
        fm_filter_set_resonance(&f, 1000);
        fm_filter_set_highpass(&f, 3, rate);
        fm_filter_set_cutoff(&f, (int32_t)c, rate);
        for (i = 0; i < 4096; i++) {
            int32_t y = fm_filter_run(&f, (i / 7) % 2 ? INT32_MAX : INT32_MIN);
            TT_CHECK(y <= FM_FILTER_HOLD && y >= -FM_FILTER_HOLD);
        }
    }
}

/*
 * fm_filter_block is fm_filter_process a sample at a time: the same output and the same state after every
 * block, over every highpass position, resonances to and past the handover, cutoffs from low through the
 * fade to open (the wire), and input within the pair's level, loud, and over the whole int32 range.
 */
TT_TEST(block_matches_a_sample_at_a_time)
{
    static const int32_t cuts[] = { 0, 4000, 9000, 11800, 12600, 13500, 14100, 14399, 14400,
                                    14399, 14100, 13500, 12600, 11800, 9000, 4000, 0 }; /* and back: it leaves the wire */
    static const int32_t ress[] = { 0, 60, 90, 100, 112, 500, 700, 935, 1000 };
    static const int shifts[] = { 6, 3, 0 }; /* +-2.0, +-16.0, +-128.0 */
    static fm_filter one, blk;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE), in[16];
    uint32_t rnd = 1, n, i, k, faded = 0, wires = 0;
    size_t c, r, l;
    int hp, same = 1;
    for (l = 0; l < sizeof shifts / sizeof shifts[0]; l++)
        for (hp = 0; hp < FM_FILTER_HIGHPASS_STEPS; hp++)
            for (r = 0; r < sizeof ress / sizeof ress[0]; r++) {
                fm_filter_reset(&one);
                fm_filter_set_resonance(&one, ress[r]);
                fm_filter_set_highpass(&one, (uint8_t)hp, rate);
                blk = one;
                for (c = 0; c < sizeof cuts / sizeof cuts[0]; c++) {
                    fm_filter_set_cutoff(&one, cuts[c], rate);
                    fm_filter_set_cutoff(&blk, cuts[c], rate);
                    wires += (uint32_t)fm_filter_is_wire(&one);
                    faded += one.fade > 0 && one.fade < (1 << 30);
                    for (k = 0; k < 24; k++) {
                        n = k < 17 ? k : 16; /* 0 to a whole control period */
                        for (i = 0; i < n; i++) {
                            rnd = rnd * 1664525u + 1013904223u;
                            in[i] = (int32_t)rnd >> shifts[l];
                        }
                        {
                            int32_t want[16];
                            for (i = 0; i < n; i++) want[i] = fm_filter_process(&one, in[i]);
                            fm_filter_block(&blk, in, n);
                            for (i = 0; i < n; i++) same &= in[i] == want[i];
                        }
                        same &= memcmp(&one, &blk, sizeof one) == 0;
                    }
                }
            }
    TT_CHECK(same);
    TT_CHECK(wires > 0); /* the sweep reached both ends of the output's paths */
    TT_CHECK(faded > 0);
}

/*
 * The highpass switched on a running filter: off, and to every other position, with its state (hp) non-zero,
 * as a patch change does to a sounding voice. Every run length 1 to 16 on both sides of the switch, the
 * output and the whole filter after every run. Off keeps hp where it was and no longer uses it: a run that
 * still took it off the input would show at once.
 */
TT_TEST(block_matches_a_sample_at_a_time_when_the_highpass_changes)
{
    static const int32_t cuts[] = { 3000, 9000, 13800 }; /* below the wire: the highpass stage runs */
    static fm_filter one, blk;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE), in[16], want[16];
    uint32_t rnd = 2024u, n, i, k, c, cases = 0, hp_kept = 0;
    int from, to, same = 1;
    for (c = 0; c < sizeof cuts / sizeof cuts[0]; c++)
        for (from = 1; from < FM_FILTER_HIGHPASS_STEPS; from++)
            for (to = 0; to < FM_FILTER_HIGHPASS_STEPS; to++)
                for (n = 1; n <= 16u; n++) {
                    if (to == from) continue;
                    fm_filter_reset(&one);
                    fm_filter_set_resonance(&one, 300);
                    fm_filter_set_highpass(&one, (uint8_t)from, rate);
                    fm_filter_set_cutoff(&one, cuts[c], rate);
                    blk = one;
                    for (k = 0; k < 8u; k++) {
                        if (k == 4u) { /* the switch, between two runs */
                            fm_filter_set_highpass(&one, (uint8_t)to, rate);
                            fm_filter_set_highpass(&blk, (uint8_t)to, rate);
                            hp_kept += one.hp != 0;
                        }
                        for (i = 0; i < n; i++) {
                            rnd = rnd * 1664525u + 1013904223u;
                            in[i] = (int32_t)rnd >> 6; /* +-2.0 */
                        }
                        for (i = 0; i < n; i++) want[i] = fm_filter_process(&one, in[i]);
                        fm_filter_block(&blk, in, n);
                        for (i = 0; i < n; i++) same &= in[i] == want[i];
                        same &= memcmp(&one, &blk, sizeof one) == 0;
                    }
                    cases++;
                }
    TT_CHECK(same);
    TT_CHECK_EQ(cases, 3u * 4u * 4u * 16u);
    TT_CHECK_EQ(hp_kept, cases); /* every switch found the highpass's state non-zero */
}

/* The per-sample reference runs fm_filter_block beside itself on every sample (filter_sample.c), the wire
 * included, and has found no difference in any test before this one. */
TT_TEST(the_per_sample_reference_holds_the_block_code_on_every_sample)
{
    static fm_filter f;
    unsigned long before = fs_block_checks;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE);
    fm_filter_reset(&f);
    fm_filter_run(&f, 1 << 20);          /* a wire */
    fm_filter_set_cutoff(&f, 6000, rate);
    fm_filter_run(&f, 1 << 20);          /* the whole filter */
    fm_filter_process(&f, -(1 << 20));
    TT_CHECK_EQ(fs_block_checks - before, 3u);
    TT_CHECK_EQ(fs_block_differs, 0u);
}

/*
 * The same over random settings: any cutoff, resonance to full, any highpass position, every run length 1 to 16
 * (and 64 samples as four runs), and input that is silent, a few LSBs (the carries alone move the states), within
 * the pair's level, loud, and the whole int32 range. The output and the whole filter after every run, carries
 * included. The run must have reached what it is for: carries in use in every section, section 2's hold, and
 * the output's hold.
 */
TT_TEST(block_matches_a_sample_at_a_time_over_random_settings)
{
    static fm_filter one, blk;
    int32_t rate = fm_filter_rate_cents(ORACLE_RATE), in[16], want[16];
    uint32_t rnd = 12345u, trial, k, i, n, lengths = 0;
    uint32_t carried = 0, sec2_held = 0, out_held = 0, quiet_moved = 0, runs = 0;
    int same = 1;
#define ORND() (rnd = rnd * 1664525u + 1013904223u, rnd >> 8)
    for (trial = 0; trial < 6000u; trial++) {
        uint32_t kind = ORND() % 5u, res_kind = ORND() % 4u;
        int32_t cut = (int32_t)(ORND() % 14401u);
        int32_t res = res_kind == 0u ? 1000 : res_kind == 1u ? 0 : (int32_t)(ORND() % 1001u);
        fm_filter_reset(&one);
        fm_filter_set_resonance(&one, res);
        fm_filter_set_highpass(&one, (uint8_t)(ORND() % FM_FILTER_HIGHPASS_STEPS), rate);
        fm_filter_set_cutoff(&one, cut, rate);
        blk = one;
        for (k = 0; k < 40u; k++) {
            /* every length in turn; every eighth trial plays 64 samples as four whole runs */
            n = trial % 8u == 7u && k < 4u ? 16u : 1u + (trial + k) % 16u;
            if (k == 20u) { /* the cutoff moves under it, as at a control point */
                cut = (int32_t)(ORND() % 14401u);
                fm_filter_set_cutoff(&one, cut, rate);
                fm_filter_set_cutoff(&blk, cut, rate);
                kind = ORND() % 5u;
            }
            for (i = 0; i < n; i++) {
                int32_t v = (int32_t)(ORND() << 8);
                in[i] = kind == 0u ? 0 : kind == 1u ? v >> 29 : kind == 2u ? v >> 6 : kind == 3u ? v >> 3 : v;
                if (kind == 0u && k == 0u && i == 0u) in[i] = 1 << 24; /* one click, then silence: the tail */
            }
            for (i = 0; i < n; i++) want[i] = fm_filter_process(&one, in[i]);
            fm_filter_block(&blk, in, n);
            for (i = 0; i < n; i++) {
                same &= in[i] == want[i];
                out_held += want[i] == FM_FILTER_HOLD || want[i] == -FM_FILTER_HOLD;
            }
            same &= memcmp(&one, &blk, sizeof one) == 0;
            if (!fm_filter_is_wire(&one)) {
                carried += one.c[0] && one.c[1] && one.c[2] && one.c[3];
                sec2_held += one.s[2] == (32 << 23) || one.s[2] == -(32 << 23) ||
                             one.s[3] == (32 << 23) || one.s[3] == -(32 << 23);
                quiet_moved += kind <= 1u && (one.s[0] || one.s[1]);
            }
            lengths |= 1u << n;
            runs++;
        }
    }
#undef ORND
    TT_CHECK(same);
    TT_CHECK_EQ(lengths, 0x1FFFEu); /* 1 to 16, each */
    TT_CHECK(runs == 240000u);
    TT_CHECK(carried > 10000u);
    TT_CHECK(quiet_moved > 1000u);
    TT_CHECK(sec2_held > 100u);
    TT_CHECK(out_held > 100u);
}

static void run_filter_oracle_tests(void)
{
    TT_RUN(block_matches_a_sample_at_a_time);
    TT_RUN(block_matches_a_sample_at_a_time_over_random_settings);
    TT_RUN(block_matches_a_sample_at_a_time_when_the_highpass_changes);
    TT_RUN(the_per_sample_reference_holds_the_block_code_on_every_sample);
    TT_RUN(loud_input_matches_the_reference_exactly);
    TT_RUN(loud_input_matches_the_reference_at_the_resonant_top);
    TT_RUN(input_beyond_32_matches_the_reference_exactly);
    TT_RUN(bass_boost_matches_the_reference_exactly);
    TT_RUN(bass_boost_at_the_loudest_level_matches_the_reference);
    TT_RUN(extreme_input_stays_bounded);
    TT_RUN(full_resonance_8_voice_chord_stays_bounded);
    TT_RUN(self_oscillation_pitch_matches_the_reference);
    TT_RUN(filter_matches_the_reference_on_the_default_patch);
    TT_RUN(filter_matches_the_reference_on_the_default_patch_full_path);
    TT_RUN(filter_matches_the_reference_on_the_full_patch);
}
