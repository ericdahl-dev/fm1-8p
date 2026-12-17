/* Chorus tests, through the chorus module API and the engine API. */
#include "../engine/chorus.h"
#include "../engine/fm1_8p.h"

#define CH_RATE 44100u

static fm_engine ch_eng;
static int16_t ch_buf[CH_RATE * 2 * 4];

/* FNV-1a over a buffer of samples. */
static uint32_t ch_hash(const int16_t *s, size_t count)
{
    const unsigned char *p = (const unsigned char *)s;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < count * sizeof *s; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

/*
 * Two overlapping notes and a release, 20000 frames. The golden hash was
 * taken from the engine before the chorus existed (main at 47680c8, with polyphony),
 * and retaken when envelope steps gained a fraction (#91: each segment's step is
 * span / time in Q8, not rounded up to a whole number, so every envelope moves a
 * little differently; the chorus-off path is unchanged), and again when decay
 * and release became exponential (#99: the decay and release times are now time
 * constants, so the phrase's envelopes take a different curve), and when the
 * attack became an RC charge toward 1.6 x the peak, as PG-8X's, and when every
 * segment became a whole-number step with its remainder on the first sample
 * (within 1 LSB of the output at 44.1 kHz), and when the mix gain dropped
 * 6 dB for the summed oscillators and the chorus (#24: half of every sample,
 * within 2 LSB on all 32 factory tones). The output's +6 dB makeup (#24)
 * gave the old hash back: this phrase stays below the soft clip's knee.
 * Retaken when the mix gain rose 3.17 dB to PG-8X's level (#102: every
 * sample x 1.44; the knee rose with it, so the phrase stays below it).
 * Retaken when every amp attack began to ease in (#274: each note's first
 * few samples), and when the saw began to fall, as PG-8X's (#260: the
 * phrase is the default patch's saw: each sample negated before the output's
 * int16 floor, so within 1-2 LSB of the old one negated). Retaken with the
 * source lowpass on the voices' sum (#299: every sample a 0.695 / 0.305
 * blend of itself and the one before at this rate, 44.1 kHz, so every sample
 * of the phrase moves). Retaken with the attack charging toward 1.28 x the
 * peak, PG-8X's (measured 2026-12-02; the phrase's notes attack on it).
 * Retaken with each voice's sub-audio rolloff, PG-8X's 12 dB/oct below
 * about 10 Hz (#464: two one-pole highpasses ahead of the filter, so every
 * sample of the phrase moves a little).
 */
#define CH_GOLDEN_HASH 0x4C219B1Du

/*
 * set_mode: set chorus_mode to `mode` before the phrase. was_on: first
 * run the deep mode for a while (filling its line), then set `mode`.
 */
static uint32_t ch_render_golden_phrase(int set_mode, int32_t mode,
                                        int was_on)
{
    memset(ch_buf, 0, 2 * 20000 * sizeof ch_buf[0]);
    fm_engine_init(&ch_eng, CH_RATE, 8);
    if (was_on) {
        fm_engine_set_param(&ch_eng, FM_PARAM_CHORUS_MODE, FM_CHORUS_DEEP);
        fm_engine_render(&ch_eng, ch_buf, 3000);
    }
    if (set_mode) fm_engine_set_param(&ch_eng, FM_PARAM_CHORUS_MODE, mode);
    fm_engine_set_param(&ch_eng, FM_PARAM_AMP_ATTACK_MS, 3);
    fm_engine_set_param(&ch_eng, FM_PARAM_AMP_RELEASE_MS, 40);
    fm_engine_note_on(&ch_eng, 57, 100);
    fm_engine_render(&ch_eng, ch_buf, 8000);
    fm_engine_note_on(&ch_eng, 64, 90);
    fm_engine_render(&ch_eng, ch_buf + 2 * 8000, 6000);
    fm_engine_note_off(&ch_eng, 64);
    fm_engine_render(&ch_eng, ch_buf + 2 * 14000, 6000);
    return ch_hash(ch_buf, 2 * 20000);
}

TT_TEST(chorus_off_engine_output_is_bit_exact_with_pre_chorus_engine)
{
    TT_CHECK_EQ(ch_render_golden_phrase(0, 0, 0), CH_GOLDEN_HASH);
    TT_CHECK_EQ(fm_engine_get_param(&ch_eng, FM_PARAM_CHORUS_MODE), 0);
    TT_CHECK_EQ(fm_param_info_get(FM_PARAM_CHORUS_MODE)->def, 0);
    TT_CHECK_EQ(ch_render_golden_phrase(1, FM_CHORUS_OFF, 0), CH_GOLDEN_HASH);
    /* back to off after a mode was on: the output is the input again */
    TT_CHECK_EQ(ch_render_golden_phrase(1, FM_CHORUS_OFF, 1), CH_GOLDEN_HASH);
    TT_CHECK_EQ(fm_engine_get_param(&ch_eng, FM_PARAM_CHORUS_MODE), 0);
}

/* At the module: on with signal, then off, passes every sample through. */
TT_TEST(chorus_switched_back_off_passes_input_through)
{
    static fm_chorus ch;
    uint32_t n, seed = 3;
    int32_t l, r;
    int same = 1;
    fm_chorus_init(&ch, CH_RATE);
    fm_chorus_set_mode(&ch, FM_CHORUS_SLOW);
    for (n = 0; n < 3000; n++)
        fm_chorus_process(&ch, (n / 40) % 2 ? (1 << 23) : -(1 << 23), &l, &r);
    fm_chorus_set_mode(&ch, FM_CHORUS_OFF);
    for (n = 0; n < 3000; n++) {
        int32_t x;
        seed = seed * 1664525u + 1013904223u;
        x = (int32_t)(seed >> 7) - (1 << 24);
        fm_chorus_process(&ch, x, &l, &r);
        if (l != x || r != x) same = 0;
    }
    TT_CHECK(same);
}

/* RMS of left - right relative to RMS of left, over frames [from, to). */
static double ch_side_ratio(const int16_t *stereo, size_t from, size_t to)
{
    double side = 0, left = 0;
    size_t i;
    for (i = from; i < to; i++) {
        double l = stereo[2 * i], r = stereo[2 * i + 1];
        side += (l - r) * (l - r);
        left += l * l;
    }
    return left > 0 ? sqrt(side / left) : 0;
}

TT_TEST(chorus_on_makes_left_and_right_differ_for_a_mono_voice)
{
    int32_t mode;
    TT_CHECK_EQ(FM_CHORUS_MODE_COUNT, 4);
    TT_CHECK_EQ(fm_param_info_get(FM_PARAM_CHORUS_MODE)->max,
                FM_CHORUS_MODE_COUNT - 1);
    for (mode = 1; mode < FM_CHORUS_MODE_COUNT; mode++) {
        double ratio;
        TT_CHECK_EQ(fm_engine_init(&ch_eng, CH_RATE, 1), FM_OK);
        TT_CHECK_EQ(fm_engine_set_param(&ch_eng, FM_PARAM_CHORUS_MODE, mode),
                    FM_OK);
        fm_engine_note_on(&ch_eng, 57, 100);
        fm_engine_render(&ch_eng, ch_buf, CH_RATE * 2);
        ratio = ch_side_ratio(ch_buf, CH_RATE / 10, CH_RATE * 2);
        printf("    chorus mode %d: side/left RMS %.3f\n", (int)mode, ratio);
        TT_CHECK(ratio > 0.1);
    }
}

/*
 * Measures a mode's delay sweep through the module API. The input is a
 * slow ramp (a long sawtooth), so each wet tap is the ramp value from
 * `delay` samples ago (times the wet path's 1.21, and late by its 1-poles'
 * lag, both undone here), and linear interpolation of a ramp is exact:
 * delay = now - position of the tapped value on the ramp. Only rounding
 * remains (the line's 2^-18 step and the Q0.15 fraction), well under
 * 0.01 sample; without interpolation the error would be up to 0.5 sample.
 *
 * With `ideal` (rate Hz, center ms, sweep ms) it also reports the largest
 * difference between the left delay and that ideal triangle, which starts
 * at the center, rising: PG-8X 2.0.13's left delay peaks a quarter cycle
 * after its render starts, in both chorus modes (#312, measured 2026-11-20).
 */
#define CH_RAMP_PERIOD 4096
#define CH_WET_GAIN_Q15 39649 /* the wet path's 1.21 (engine/chorus.c, #312) */
#define CH_RAMP_STEP 8192 /* Q8.24 per sample: the ramp spans +-1.0 */

typedef struct {
    double rate_hz, center_ms, depth_ms, mirror_err_ms;
    double track_err_samples;
} ch_sweep;

/* Ideal triangle, 0 rising at phase 0, +1 at a quarter cycle (PG-8X's
 * start, #312), -1 at three quarters. */
static double ch_ideal_triangle(double cycles)
{
    double p = cycles + 0.25 - floor(cycles + 0.25);
    return p < 0.5 ? 4 * p - 1 : 3 - 4 * p;
}

static ch_sweep ch_measure_sweep(uint8_t mode, uint32_t rate,
                                 const double *ideal)
{
    double track = 0;
    static fm_chorus ch;
    const uint32_t frames = rate * 8;
    double lo = 1e9, hi = -1e9, sum = 0, mirror = 0, mean;
    double first = -1, last = -1, prev = 0, lag;
    int crossings = 0, have_prev = 0, pass;
    size_t valid = 0;
    uint32_t n;
    ch_sweep out;
    fm_chorus_init(&ch, rate);
    fm_chorus_set_mode(&ch, mode);
    /* a ramp through the wet path's two 1-poles comes out (1 - k) / k samples late each */
    lag = 2.0 * (65536.0 - ch.wet_k) / ch.wet_k;
    /* pass 0 finds the mean delay, pass 1 counts LFO cycles around it */
    for (pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            fm_chorus_init(&ch, rate);
            fm_chorus_set_mode(&ch, mode);
        }
        mean = valid ? sum / (double)valid : 0;
        for (n = 0; n < frames; n++) {
            int32_t pos = (int32_t)(n % CH_RAMP_PERIOD);
            int32_t x = (pos - CH_RAMP_PERIOD / 2) * CH_RAMP_STEP;
            int32_t l, r;
            double wet_l, wet_r, d_l, d_r;
            fm_chorus_process(&ch, x, &l, &r);
            /* skip the ramp's wrap until the taps, and the wet path's 1-poles, are past it */
            if (pos < FM_CHORUS_DELAY_LEN + 256 || n < CH_RAMP_PERIOD) continue;
            wet_l = ((double)l - x) * 32768.0 / CH_WET_GAIN_Q15;
            wet_r = ((double)r - x) * 32768.0 / CH_WET_GAIN_Q15;
            d_l = pos - (wet_l / CH_RAMP_STEP + CH_RAMP_PERIOD / 2) - lag;
            d_r = pos - (wet_r / CH_RAMP_STEP + CH_RAMP_PERIOD / 2) - lag;
            if (pass == 0) {
                if (d_l < lo) lo = d_l;
                if (d_l > hi) hi = d_l;
                sum += d_l;
                valid++;
            } else {
                double err = fabs((d_l + d_r) / 2 - (lo + hi) / 2);
                if (err > mirror) mirror = err;
                if (ideal) {
                    double want = (ideal[1] + ideal[2] *
                        ch_ideal_triangle(ideal[0] * n / rate)) *
                        rate / 1000.0;
                    if (fabs(d_l - want) > track) track = fabs(d_l - want);
                }
                if (have_prev && prev < mean && d_l >= mean) {
                    if (first < 0) first = n;
                    last = n;
                    crossings++;
                }
                prev = d_l;
                have_prev = 1;
            }
        }
    }
    out.center_ms = (lo + hi) / 2 * 1000.0 / rate;
    out.depth_ms = (hi - lo) / 2 * 1000.0 / rate;
    out.rate_hz = crossings > 1
        ? (crossings - 1) * (double)rate / (last - first) : 0;
    out.mirror_err_ms = mirror * 1000.0 / rate;
    out.track_err_samples = track;
    return out;
}

TT_TEST(chorus_modes_differ_in_rate_and_depth)
{
    /* the mode table documented in engine/chorus_state.h */
    static const double spec[FM_CHORUS_MODE_COUNT][3] = {
        { 0, 0, 0 }, { 0.68, 2.15, 1.38 }, { 1.02, 2.14, 1.36 }, { 6.0, 3.0, 0.3 },
    };
    ch_sweep got[FM_CHORUS_MODE_COUNT];
    int a, b;
    for (a = 1; a < FM_CHORUS_MODE_COUNT; a++) {
        got[a] = ch_measure_sweep((uint8_t)a, CH_RATE, spec[a]);
        printf("    chorus mode %d: %.3f Hz, center %.3f ms, sweep +-%.3f ms,"
               " off ideal by %.4f samples\n", a, got[a].rate_hz,
               got[a].center_ms, got[a].depth_ms, got[a].track_err_samples);
        TT_CHECK_NEAR(got[a].rate_hz, spec[a][0], spec[a][0] * 0.02);
        TT_CHECK_NEAR(got[a].center_ms, spec[a][1], 0.05);
        TT_CHECK_NEAR(got[a].depth_ms, spec[a][2], 0.05);
        /* right sweeps opposite to left around the same center */
        TT_CHECK(got[a].mirror_err_ms < 0.005);
        /*
         * Every sample follows the ideal triangle, so interpolation works
         * (a whole-sample tap would be off by up to 0.5). The LFO increment
         * is rounded down, which drifts by about 0.02 sample over 8 s.
         */
        TT_CHECK(got[a].track_err_samples < 0.05);
    }
    for (a = 1; a < FM_CHORUS_MODE_COUNT; a++)
        for (b = a + 1; b < FM_CHORUS_MODE_COUNT; b++) {
            double rate = got[a].rate_hz / got[b].rate_hz;
            double depth = got[a].depth_ms / got[b].depth_ms;
            if (rate < 1) rate = 1 / rate;
            if (depth < 1) depth = 1 / depth;
            /* PG-8X's II sweeps 1.5 times as fast as its I (#312) */
            TT_CHECK(rate > 1.2 || depth > 1.2);
        }
}

/*
 * A low note's bass keeps its weight (Eric's listen, 2026-11-12: PIANO 1's
 * C2 thinned out under chorus, so DCO-2's A4 square stuck out). PG-8X
 * 2.0.13's chorus I and II add about +6 dB at 65 Hz: its wet stays in
 * phase with the dry down there (measured: +5.9 dB at 65 Hz, +4.8 at
 * 98, on a held saw). A longer delay puts a comb notch on the bass. A
 * 65.4 Hz sine (C2), RMS over 8 whole LFO cycles (11.76 s at 0.68 Hz),
 * must come out at least +4.5 dB over the input on both sides.
 */
TT_TEST(chorus_keeps_a_low_notes_bass_in_phase)
{
    static fm_chorus ch;
    static const uint8_t modes[2] = { FM_CHORUS_SLOW, FM_CHORUS_DEEP };
    const size_t settle = CH_RATE / 10;
    const size_t span = (size_t)(8.0 / 0.68 * CH_RATE);
    int m, thin = 0;
    for (m = 0; m < 2; m++) {
        double in2 = 0, l2 = 0, r2 = 0, gl, gr;
        size_t i;
        fm_chorus_init(&ch, CH_RATE);
        fm_chorus_set_mode(&ch, modes[m]);
        for (i = 0; i < settle + span; i++) {
            int32_t x = (int32_t)(0.5 * (1 << 24) *
                                  sin(2 * 3.14159265358979 * 65.406 * (double)i / CH_RATE));
            int32_t l, r;
            fm_chorus_process(&ch, x, &l, &r);
            if (i < settle) continue;
            in2 += (double)x * x;
            l2 += (double)l * l;
            r2 += (double)r * r;
        }
        gl = 10 * log10(l2 / in2);
        gr = 10 * log10(r2 / in2);
        printf("    chorus mode %d at 65 Hz: left %+.1f dB, right %+.1f dB (PG-8X +5.9)\n",
               (int)modes[m], gl, gr);
        if (gl < 4.5 || gr < 4.5) thin++;
    }
    TT_CHECK_EQ(thin, 0);
}

/*
 * Worst case at the module: the sum of FM_MAX_VOICES full-scale voices,
 * +-8.0 in Q8.24, as a square wave (every period from 2 to 600 samples,
 * so some line up with the taps), as full-scale noise, and at the int32
 * extremes. An output must never exceed the input peak plus 2.0 (the
 * delay line's clamp on the wet part), and nothing overflows: at the
 * int32 extremes the dry part is limited so the sum cannot wrap.
 */
#define CH_FULL_SCALE_8_VOICES (FM_MAX_VOICES * (1 << 24))

static int ch_bounded(fm_chorus *ch, int32_t in, int32_t peak_in)
{
    int32_t l, r;
    int64_t limit = (int64_t)peak_in + ((int64_t)(2 << 24) * CH_WET_GAIN_Q15 >> 15) + 2; /* the line's +-2.0, times the wet's 1.21 */
    fm_chorus_process(ch, in, &l, &r);
    return llabs((long long)l) <= limit && llabs((long long)r) <= limit;
}

TT_TEST(chorus_output_stays_bounded_for_eight_full_scale_voices)
{
    static fm_chorus ch;
    const int32_t fs = CH_FULL_SCALE_8_VOICES;
    uint32_t seed = 12345, n;
    int mode, period, ok = 1;
    for (mode = 1; mode < FM_CHORUS_MODE_COUNT; mode++) {
        fm_chorus_init(&ch, CH_RATE);
        fm_chorus_set_mode(&ch, (uint8_t)mode);
        for (period = 2; period <= 600; period += 7)
            for (n = 0; n < 4u * (uint32_t)period + 1500u; n++)
                ok &= ch_bounded(&ch, (int32_t)(n % (uint32_t)period) <
                                 period / 2 ? fs : -fs, fs);
        for (n = 0; n < CH_RATE * 2; n++) {
            int32_t x;
            seed = seed * 1664525u + 1013904223u;
            x = (int32_t)(seed >> 4) - (1 << 27); /* -8.0 .. +8.0 */
            ok &= ch_bounded(&ch, x, fs);
        }
        for (n = 0; n < 4000; n++)
            ok &= ch_bounded(&ch, (n / 300) % 2 ? INT32_MAX : INT32_MIN,
                             INT32_MAX);
    }
    TT_CHECK(ok);
}

/*
 * Through the engine with every voice sounding: an eight-note chord
 * (octaves and fifths of A, all starting together so their peaks line
 * up) at full level, in every mode. Dry plus wet (#104), each wet tap
 * at 1.21 times the dry's level (#312), lets the chorus raise the peak,
 * by at most 1 + 1.21 = 2.21 times, but it must never clip: no sample
 * reaches the int16 rails, as before the change, when the chorus kept
 * the peak at or below chorus off. The mix gain keeps the chorus's input
 * within +-0.72 (-2.85 dBFS, without resonance), and the soft clip takes
 * dry plus wet past its knee. The module-level test above covers inputs far
 * beyond what the mix can reach.
 */
TT_TEST(chorus_engine_full_chord_never_clips)
{
    static const uint8_t chord[FM_MAX_VOICES] = { 33, 45, 52, 57, 64, 69,
                                                  76, 81 };
    int mode, peak_off = 0;
    size_t k;
    for (mode = 0; mode < FM_CHORUS_MODE_COUNT; mode++) {
        int peak;
        TT_CHECK_EQ(fm_engine_init(&ch_eng, CH_RATE, FM_MAX_VOICES), FM_OK);
        fm_engine_set_param(&ch_eng, FM_PARAM_CHORUS_MODE, mode);
        fm_engine_set_param(&ch_eng, FM_PARAM_AMP_ATTACK_MS, 0);
        fm_engine_set_param(&ch_eng, FM_PARAM_AMP_SUSTAIN, 1000);
        for (k = 0; k < FM_MAX_VOICES; k++)
            fm_engine_note_on(&ch_eng, chord[k], 127);
        TT_CHECK_EQ(fm_engine_active_voices(&ch_eng), FM_MAX_VOICES);
        fm_engine_render(&ch_eng, ch_buf, CH_RATE * 2);
        peak = peak_abs(ch_buf, 0, CH_RATE * 2);
        if (mode == 0) peak_off = peak;
        printf("    chorus mode %d, %d voices: peak %d\n", mode,
               FM_MAX_VOICES, peak);
        TT_CHECK(peak > 6000);
        TT_CHECK(peak * 100 <= 221 * peak_off + 100);
        TT_CHECK(peak < 32767);
    }
}

/*
 * Every mode at the edge sample rates: no division by zero (the desktop
 * traps on one), the taps stay inside the delay line (the deep mode's
 * 3.5 ms fits the line's 5.3 ms at 192 kHz, so it runs unscaled there),
 * and the stereo spread survives. An out-of-range mode means off.
 */
TT_TEST(chorus_handles_extreme_rates_and_unknown_modes)
{
    static const uint32_t rates[] = { 8000, 11025, 96000, 192000 };
    static fm_chorus ch;
    size_t r;
    int mode;
    int32_t l, r_out;
    ch_sweep sw;
    for (r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        for (mode = 1; mode < FM_CHORUS_MODE_COUNT; mode++) {
            TT_CHECK_EQ(fm_engine_init(&ch_eng, rates[r], 1), FM_OK);
            fm_engine_set_param(&ch_eng, FM_PARAM_CHORUS_MODE, mode);
            fm_engine_set_param(&ch_eng, FM_PARAM_AMP_ATTACK_MS, 0);
            fm_engine_note_on(&ch_eng, 45, 100);
            fm_engine_render(&ch_eng, ch_buf, CH_RATE);
            TT_CHECK(peak_abs(ch_buf, 0, CH_RATE) < 32767); /* no clipping */
            TT_CHECK(ch_side_ratio(ch_buf, CH_RATE / 2, CH_RATE) > 0.05);
        }
    }
    /* deep at 192 kHz: 3.5 ms fits the line (5.3 ms there), unscaled */
    sw = ch_measure_sweep(FM_CHORUS_DEEP, 192000, NULL);
    TT_CHECK((sw.center_ms + sw.depth_ms) * 192.0 <= FM_CHORUS_DELAY_LEN - 2);
    TT_CHECK_NEAR(sw.center_ms, 2.14, 0.01);
    TT_CHECK_NEAR(sw.depth_ms, 1.36, 0.01);
    TT_CHECK_NEAR(sw.rate_hz, 1.02, 0.0204);
    fm_chorus_init(&ch, CH_RATE);
    fm_chorus_set_mode(&ch, FM_CHORUS_MODE_COUNT);
    fm_chorus_process(&ch, 12345, &l, &r_out);
    TT_CHECK(l == 12345 && r_out == 12345);
    fm_chorus_set_mode(&ch, 255);
    fm_chorus_process(&ch, -777, &l, &r_out);
    TT_CHECK(l == -777 && r_out == -777);
    /* a chorus with no sample rate stays off rather than divide by 0 */
    fm_chorus_init(&ch, 0);
    fm_chorus_set_mode(&ch, FM_CHORUS_DEEP);
    fm_chorus_process(&ch, 999, &l, &r_out);
    TT_CHECK(l == 999 && r_out == 999);
}

/*
 * The chorus lives in fm_engine, which is best kept in static storage
 * (fm1_8p.h): its delay line is fixed (4096 bytes of int32 samples, as documented in
 * engine/chorus_state.h; 2048 of int16 before #433) and the whole struct stays within 4.1 KiB.
 */
TT_TEST(chorus_memory_is_fixed_and_small)
{
    static fm_chorus ch;
    TT_CHECK_EQ(sizeof ch.line, 4096);
    TT_CHECK_EQ(FM_CHORUS_DELAY_LEN & (FM_CHORUS_DELAY_LEN - 1), 0);
    TT_CHECK(sizeof(fm_chorus) <= 4096 + 64);
}

/*
 * The delay line holds +-2.0 at most: a hot input (+-4.0, two full-scale
 * voices at once) comes back from the taps clamped to about +-2.0 with
 * its sign kept, not wrapped around.
 */
TT_TEST(chorus_delay_line_clamps_hot_input_to_two)
{
    static fm_chorus ch;
    static const int32_t inputs[] = { 4 << 24, -(4 << 24) };
    size_t k;
    uint32_t n;
    for (k = 0; k < 2; k++) {
        const int32_t x = inputs[k];
        int32_t l = 0, r = 0;
        double wet_l, wet_r, want = (x > 0 ? 2.0 : -2.0) * CH_WET_GAIN_Q15 / 32768.0; /* the clamp, times the wet's 1.21 */
        fm_chorus_init(&ch, CH_RATE);
        fm_chorus_set_mode(&ch, FM_CHORUS_DEEP);
        for (n = 0; n < FM_CHORUS_DELAY_LEN + 100; n++)
            fm_chorus_process(&ch, x, &l, &r);
        /* each output is the input plus the tap, times 1.21 (the wet path, #312) */
        wet_l = ((double)l - x) / (1 << 24);
        wet_r = ((double)r - x) / (1 << 24);
        printf("    chorus input %+.1f: wet %+.4f / %+.4f\n",
               (double)x / (1 << 24), wet_l, wet_r);
        TT_CHECK_NEAR(wet_l, want, 0.001);
        TT_CHECK_NEAR(wet_r, want, 0.001);
    }
}

/*
 * The chorus stops writing its delay line while off, so turning it back
 * on must start from silence, not replay what was there before.
 */
TT_TEST(chorus_turned_on_again_starts_from_a_silent_line)
{
    static fm_chorus ch;
    uint32_t n;
    int32_t l, r;
    int silent = 1;
    fm_chorus_init(&ch, CH_RATE);
    fm_chorus_set_mode(&ch, FM_CHORUS_SLOW);
    for (n = 0; n < 3000; n++)
        fm_chorus_process(&ch, (n / 50) % 2 ? (1 << 24) : -(1 << 24), &l, &r);
    fm_chorus_set_mode(&ch, FM_CHORUS_OFF);
    for (n = 0; n < 500; n++) fm_chorus_process(&ch, 0, &l, &r);
    fm_chorus_set_mode(&ch, FM_CHORUS_DEEP);
    for (n = 0; n < FM_CHORUS_DELAY_LEN; n++) {
        fm_chorus_process(&ch, 0, &l, &r);
        if (l != 0 || r != 0) silent = 0;
    }
    TT_CHECK(silent);
}

/* All sound off (CC 120) silences the chorus's wet tail too, at once. */
TT_TEST(all_sound_off_silences_the_chorus_tail)
{
    int32_t mode;
    for (mode = 1; mode < FM_CHORUS_MODE_COUNT; mode++) {
        size_t i;
        int loud = 0;
        TT_CHECK_EQ(fm_engine_init(&ch_eng, CH_RATE, FM_MAX_VOICES), FM_OK);
        fm_engine_set_param(&ch_eng, FM_PARAM_CHORUS_MODE, mode);
        fm_engine_note_on(&ch_eng, 57, 100);
        fm_engine_note_on(&ch_eng, 64, 100);
        fm_engine_render(&ch_eng, ch_buf, 4410);
        TT_CHECK(peak_abs(ch_buf, 2000, 4410) > 500);
        fm_engine_controller(&ch_eng, 120, 0);
        fm_engine_render(&ch_eng, ch_buf, 256);
        for (i = 0; i < 2 * 256; i++)
            if (ch_buf[i] != 0) loud = 1;
        TT_CHECK(!loud);
    }
}

/*
 * The chorus adds no DC. Two choruses get the same signal with opposite
 * signs: the processing is linear, so an unbiased chorus gives exactly
 * opposite outputs and the mean of their sum is its DC offset, which must
 * stay under one Q8.24 LSB (1/512 of an output LSB) in every mode.
 * Rounding halves up leaves about +0.61 LSB. A floored line write alone
 * (in >> 6) gives about -38 LSB: half a line unit (32) times the wet's
 * 1.21, which the dry plus wet mix passes at full size; floored taps would
 * add under 1 LSB more.
 */
TT_TEST(chorus_adds_no_dc_offset)
{
    static fm_chorus pos, neg;
    uint32_t seed = 99;
    int mode;
    for (mode = 1; mode < FM_CHORUS_MODE_COUNT; mode++) {
        double sum_l = 0, sum_r = 0;
        const uint32_t frames = CH_RATE * 4;
        uint32_t n;
        fm_chorus_init(&pos, CH_RATE);
        fm_chorus_init(&neg, CH_RATE);
        fm_chorus_set_mode(&pos, (uint8_t)mode);
        fm_chorus_set_mode(&neg, (uint8_t)mode);
        for (n = 0; n < frames; n++) {
            int32_t x, l1, r1, l2, r2;
            seed = seed * 1664525u + 1013904223u;
            x = (int32_t)(seed >> 7) - (1 << 24); /* -1.0 .. +1.0 */
            fm_chorus_process(&pos, x, &l1, &r1);
            fm_chorus_process(&neg, -x, &l2, &r2);
            sum_l += (double)l1 + l2;
            sum_r += (double)r1 + r2;
        }
        printf("    chorus mode %d: DC offset %+.3f / %+.3f LSB\n", mode,
               sum_l / 2 / frames, sum_r / 2 / frames);
        TT_CHECK(fabs(sum_l / 2 / frames) < 1.0);
        TT_CHECK(fabs(sum_r / 2 / frames) < 1.0);
    }
}

/*
 * The chorus sits after the mix gain, so its input peaks at the loudest
 * mix: every voice at full level (1.0) with lined-up peaks, times the
 * engine's own mix gain, at the worst voice count (0.5 today; see
 * docs/voices.md). The gain is read from an initialized engine, so a
 * gain change trips this test. The delay line must pass that level, and
 * four times it (12 dB kept for filter resonance), without clamping: the
 * wet part of a held level is the level times the wet path's 1.21, in both
 * directions.
 */
TT_TEST(chorus_line_has_headroom_for_the_loudest_mix)
{
    static fm_chorus ch;
    static const int32_t times[] = { 1, 2, 3, 4 };
    int64_t loudest = 0;
    long long worst = 0;
    int32_t loudest_mix;
    uint8_t voices;
    size_t k;
    int sign;
    for (voices = 1; voices <= FM_MAX_VOICES; voices++) {
        int64_t mix;
        TT_CHECK_EQ(fm_engine_init(&ch_eng, CH_RATE, voices), FM_OK);
        /* the engine's Q1.30 gain on the sum of `voices` full-scale voices */
        mix = ((int64_t)voices * (1 << 24) * ch_eng.mix_gain) >> 30;
        if (mix > loudest) loudest = mix;
    }
    printf("    loudest mix into the chorus: %.4f\n",
           (double)loudest / (1 << 24));
    TT_CHECK(loudest > 0 && loudest <= (1 << 24));
    loudest_mix = (int32_t)loudest;
    for (k = 0; k < sizeof times / sizeof times[0]; k++)
        for (sign = -1; sign <= 1; sign += 2) {
            int32_t x = sign * loudest_mix * times[k], l = 0, r = 0;
            long long off_l, off_r;
            uint32_t n;
            if (x == 4 * loudest_mix) x -= 64; /* +2.0 itself is 1 line unit (64) over */
            fm_chorus_init(&ch, CH_RATE);
            fm_chorus_set_mode(&ch, FM_CHORUS_DEEP);
            for (n = 0; n < FM_CHORUS_DELAY_LEN + 100; n++)
                fm_chorus_process(&ch, x, &l, &r);
            /* the wet part is out - x, 1.21 x (the wet path, #312); under two line units (128) of rounding */
            off_l = llabs((long long)l - x - ((int64_t)x * CH_WET_GAIN_Q15 >> 15));
            off_r = llabs((long long)r - x - ((int64_t)x * CH_WET_GAIN_Q15 >> 15));
            if (off_l > worst) worst = off_l;
            if (off_r > worst) worst = off_r;
            TT_CHECK(off_l <= 128);
            TT_CHECK(off_r <= 128);
        }
    printf("    a held level's wet is off 1.21 times the level by at most %ld (a line unit is 64)\n", (long)worst);
}

/*
 * The engine runs the chorus a block at a time over its mix buffer.
 * A block gives exactly what sample-by-sample processing gives, for any
 * block length, in every mode (off copies the input to the right side).
 */
TT_TEST(chorus_block_matches_sample_by_sample)
{
    static fm_chorus one, blk;
    static int32_t left[FM_MIX_FRAMES], right[FM_MIX_FRAMES];
    static const uint32_t sizes[] = { 1, 7, FM_MIX_FRAMES, 33 };
    uint32_t seed = 7;
    int mode, same = 1;
    for (mode = 0; mode < FM_CHORUS_MODE_COUNT; mode++) {
        uint32_t done = 0, k = 0;
        fm_chorus_init(&one, CH_RATE);
        fm_chorus_init(&blk, CH_RATE);
        fm_chorus_set_mode(&one, (uint8_t)mode);
        fm_chorus_set_mode(&blk, (uint8_t)mode);
        while (done < 20000) {
            uint32_t n = sizes[k++ % 4], i;
            int32_t want_l[FM_MIX_FRAMES], want_r[FM_MIX_FRAMES];
            for (i = 0; i < n; i++) {
                seed = seed * 1664525u + 1013904223u;
                left[i] = (int32_t)(seed >> 7) - (1 << 24);
                fm_chorus_process(&one, left[i], &want_l[i], &want_r[i]);
            }
            fm_chorus_process_block(&blk, left, right, n);
            for (i = 0; i < n; i++)
                if (left[i] != want_l[i] || right[i] != want_r[i]) same = 0;
            done += n;
        }
    }
    TT_CHECK(same);
}

/*
 * Re-initializing (the CPU test does it from the audio interrupt) is
 * cheap: init leaves the delay line alone and only the off-to-on switch
 * empties it. Turning the chorus on after a re-init still starts silent.
 */
TT_TEST(chorus_reinit_then_on_starts_from_a_silent_line)
{
    static fm_chorus ch;
    uint32_t n;
    int32_t l, r;
    int silent = 1;
    fm_chorus_init(&ch, CH_RATE);
    fm_chorus_set_mode(&ch, FM_CHORUS_DEEP);
    for (n = 0; n < 3000; n++)
        fm_chorus_process(&ch, (n / 40) % 2 ? (1 << 23) : -(1 << 23), &l, &r);
    fm_chorus_init(&ch, CH_RATE);
    fm_chorus_set_mode(&ch, FM_CHORUS_SLOW);
    for (n = 0; n < FM_CHORUS_DELAY_LEN; n++) {
        fm_chorus_process(&ch, 0, &l, &r);
        if (l != 0 || r != 0) silent = 0;
    }
    TT_CHECK(silent);
}

/*
 * fm_engine's budget (FM_ENGINE_BUDGET_32/64 in fm1_8p.h): a base plus 4
 * bytes a param. The FM-1 build checks the 32-bit one (engine/engine.c);
 * this host checks its own, where the envelopes' settings pointers are 8
 * bytes and pad each voice. Growing past the allowance for params must
 * raise the base in fm1_8p.h.
 */
TT_TEST(engine_storage_stays_within_its_documented_size)
{
    printf("    sizeof(fm_engine) = %u bytes\n", (unsigned)sizeof(fm_engine));
    TT_CHECK(sizeof(fm_engine) <= (sizeof(void *) == 4 ? FM_ENGINE_BUDGET_32 : FM_ENGINE_BUDGET_64));
    TT_CHECK(sizeof(fm_engine) > sizeof(fm_chorus));
}

/*
 * The chorus only writes right[]: whatever it holds before (the engine
 * lends it to the voices as oscillator scratch, fm1_8p.h) does not change
 * the output. Every mode, poisoned against zeroed, left and right alike.
 */
TT_TEST(chorus_block_writes_right_without_reading_it)
{
    static fm_chorus clean, dirty;
    static int32_t l_clean[FM_MIX_FRAMES], r_clean[FM_MIX_FRAMES];
    static int32_t l_dirty[FM_MIX_FRAMES], r_dirty[FM_MIX_FRAMES];
    uint32_t seed = 11;
    int mode, same = 1, chunk;
    for (mode = 0; mode < FM_CHORUS_MODE_COUNT; mode++) {
        fm_chorus_init(&clean, CH_RATE);
        fm_chorus_init(&dirty, CH_RATE);
        fm_chorus_set_mode(&clean, (uint8_t)mode);
        fm_chorus_set_mode(&dirty, (uint8_t)mode);
        for (chunk = 0; chunk < 300; chunk++) {
            uint32_t i;
            for (i = 0; i < FM_MIX_FRAMES; i++) {
                seed = seed * 1664525u + 1013904223u;
                l_clean[i] = l_dirty[i] = (int32_t)(seed >> 7) - (1 << 24);
                r_clean[i] = 0;
                r_dirty[i] = (int32_t)(0xA5A5A5A5u ^ (i * 0x01010101u));
            }
            fm_chorus_process_block(&clean, l_clean, r_clean, FM_MIX_FRAMES);
            fm_chorus_process_block(&dirty, l_dirty, r_dirty, FM_MIX_FRAMES);
            for (i = 0; i < FM_MIX_FRAMES; i++)
                if (l_clean[i] != l_dirty[i] || r_clean[i] != r_dirty[i]) same = 0;
        }
    }
    TT_CHECK(same);
}

/*
 * The PG-8X 2.0.13 match (#104): one held C3 saw on the default patch,
 * 4 s, measured from 0.5 s to 3.9 s on the left channel, as the
 * param-match harness does. Fills ch_buf.
 */
#define CH_PG_FROM (CH_RATE / 2)
#define CH_PG_TO (CH_RATE * 39 / 10)

static void ch_render_held_c3(int32_t mode)
{
    fm_engine_init(&ch_eng, CH_RATE, 1);
    fm_engine_set_param(&ch_eng, FM_PARAM_CHORUS_MODE, mode);
    fm_engine_note_on(&ch_eng, 48, 100);
    fm_engine_render(&ch_eng, ch_buf, CH_RATE * 4);
}

/* Mean square of one channel over frames [from, to). */
static double ch_power(const int16_t *stereo, int channel, size_t from,
                       size_t to)
{
    double sum = 0;
    size_t i;
    for (i = from; i < to; i++) {
        double v = stereo[2 * i + channel];
        sum += v * v;
    }
    return sum / (double)(to - from);
}

/*
 * PG-8X's chorus adds dry and wet: on a held C3 saw it raises the level
 * 3.0 dB over chorus off. Both of our "on" modes the JX-8P loader uses
 * (I and II) must land within the harness's 1 dB.
 */
TT_TEST(chorus_raises_a_held_saw_about_3_db_like_pg8x)
{
    double off, gain;
    int32_t mode;
    ch_render_held_c3(FM_CHORUS_OFF);
    off = ch_power(ch_buf, 0, CH_PG_FROM, CH_PG_TO);
    for (mode = FM_CHORUS_SLOW; mode <= FM_CHORUS_DEEP; mode++) {
        ch_render_held_c3(mode);
        gain = 10 * log10(ch_power(ch_buf, 0, CH_PG_FROM, CH_PG_TO) / off);
        printf("    chorus mode %d: level %+.2f dB re off (PG-8X +3.00)\n",
               (int)mode, gain);
        TT_CHECK_NEAR(gain, 3.0, 1.0);
    }
}

/*
 * PG-8X 2.0.13's chorus I sweeps at 0.680 Hz and its II at 1.020 Hz (#312,
 * measured 2026-11-20 from the wet tap's delay over 20 s; the harness read
 * 0.6775 Hz for I from a held saw's amplitude). This asks for 2 %.
 */
TT_TEST(chorus_sweeps_at_pg8x_rate_in_modes_one_and_two)
{
    static const double want[FM_CHORUS_MODE_COUNT] = { 0, 0.680, 1.020, 0 };
    int mode;
    for (mode = FM_CHORUS_SLOW; mode <= FM_CHORUS_DEEP; mode++) {
        ch_sweep sw = ch_measure_sweep((uint8_t)mode, CH_RATE, NULL);
        printf("    chorus mode %d: sweep %.3f Hz (PG-8X %.3f)\n", mode,
               sw.rate_hz, want[mode]);
        TT_CHECK_NEAR(sw.rate_hz, want[mode], want[mode] * 0.02);
    }
}

/*
 * PG-8X's chorus width: on the held C3 saw its left and right correlate at
 * 0.456 (the harness; 0.473 in #312's probe, the note 0.25 s in), with
 * PG-8X's rate, sweep, center and start phase (#312) and its wet path
 * (1.21 times the dry, through two 1-poles at 4075 Hz; #312, #299). Ours
 * reads 0.453 (I) and 0.433 (II). Without the wet path it read 0.54.
 */
#define CH_PG_LR_CORR 0.456

TT_TEST(chorus_left_right_correlation_matches_pg8x)
{
    int32_t mode;
    for (mode = FM_CHORUS_SLOW; mode <= FM_CHORUS_DEEP; mode++) {
        double sl = 0, sr = 0, sll = 0, srr = 0, slr = 0, n, corr;
        size_t i;
        ch_render_held_c3(mode);
        for (i = CH_PG_FROM; i < CH_PG_TO; i++) {
            double l = ch_buf[2 * i], r = ch_buf[2 * i + 1];
            sl += l;
            sr += r;
            sll += l * l;
            srr += r * r;
            slr += l * r;
        }
        n = (double)(CH_PG_TO - CH_PG_FROM);
        corr = (slr - sl * sr / n) /
               sqrt((sll - sl * sl / n) * (srr - sr * sr / n));
        printf("    chorus mode %d: L/R correlation %.3f (PG-8X %.3f)\n",
               (int)mode, corr, CH_PG_LR_CORR);
        TT_CHECK_NEAR(corr, CH_PG_LR_CORR, 0.05);
    }
}

/*
 * PG-8X 2.0.13's wet path (#312, #299, measured 2026-11-20 by a least-squares fit of its output to the dry and
 * its two taps): the dry passes at 1.00 and each tap comes out 1.21 times as loud at low notes, darkened above
 * about 4 kHz: 1.18 at 440 Hz, 1.14 at 880, about 1.0 at 1760, -1.5 dB at 2.6 kHz, -3.3 at 3.5, -6.9 at 5.3,
 * -10.2 at 7.0. Two 1-poles at 4075 Hz after a gain of 1.21 fit that within 0.13 dB rms. A sine through the
 * module: the wet (output less input) against the input, RMS over 1 s, each side, both modes.
 */
static double ch_wet_gain_db(uint8_t mode, double hz, int side)
{
    static fm_chorus ch;
    const uint32_t n = CH_RATE + CH_RATE / 10;
    double wet = 0, dry = 0;
    uint32_t i;
    fm_chorus_init(&ch, CH_RATE);
    fm_chorus_set_mode(&ch, mode);
    for (i = 0; i < n; i++) {
        int32_t x = (int32_t)(0.25 * (1 << 24) * sin(2 * 3.14159265358979 * hz * i / CH_RATE)), l, r, w;
        fm_chorus_process(&ch, x, &l, &r);
        w = (side ? r : l) - x;
        if (i < CH_RATE / 10) continue; /* the line fills, the filter settles */
        wet += (double)w * w;
        dry += (double)x * x;
    }
    return 10 * log10(wet / dry);
}

TT_TEST(chorus_wet_path_matches_pg8x)
{
    static const double hz[] = { 220, 880, 1760, 3520, 7040 };
    static const double want[] = { 1.66, 1.14, 0.0, -3.3, -10.2 }; /* dB: 20 log10 1.21, 1.14 ... */
    static const double tol[] = { 0.3, 0.4, 0.5, 0.8, 1.0 };
    size_t k;
    int mode, side;
    for (mode = FM_CHORUS_SLOW; mode <= FM_CHORUS_DEEP; mode++)
        for (k = 0; k < sizeof hz / sizeof hz[0]; k++)
            for (side = 0; side < 2; side++) {
                double g = ch_wet_gain_db((uint8_t)mode, hz[k], side);
                if (side == 0)
                    printf("    chorus mode %d: wet at %.0f Hz %+.2f dB re dry (PG-8X %+.1f)\n", mode, hz[k], g, want[k]);
                TT_CHECK_NEAR(g, want[k], tol[k]);
            }
}

/* The wet path's tail after the input stops: noise, then silence, and the output comes back to exactly 0 (the
 * 1-poles' rounded steps must not stall a unit short; FW review of #319), at 44.1, 48 and 192 kHz, both modes. */
TT_TEST(chorus_wet_tail_settles_to_exact_silence)
{
    static const uint32_t rates[] = { 44100, 48000, 192000 };
    static fm_chorus ch;
    uint32_t seed = 7, n;
    size_t k;
    int mode;
    for (k = 0; k < sizeof rates / sizeof rates[0]; k++)
        for (mode = FM_CHORUS_SLOW; mode <= FM_CHORUS_DEEP; mode++) {
            int32_t l = 0, r = 0;
            fm_chorus_init(&ch, rates[k]);
            fm_chorus_set_mode(&ch, (uint8_t)mode);
            for (n = 0; n < rates[k] / 4; n++) {
                seed = seed * 1664525u + 1013904223u;
                fm_chorus_process(&ch, (int32_t)(seed >> 8) - (1 << 23), &l, &r);
            }
            for (n = 0; n < rates[k]; n++) fm_chorus_process(&ch, 0, &l, &r);
            if (l != 0 || r != 0) printf("    %u Hz, mode %d: tail %ld / %ld after 1 s of silence\n", rates[k], mode, (long)l, (long)r);
            TT_CHECK(l == 0 && r == 0);
        }
}

/* The wet path's 1-pole coefficient is 1 - e^-w, w = 2 pi 4075 / fs, at every rate the engine takes (FW review of
 * #319: the series overshot at low rates) */
TT_TEST(chorus_wet_coefficient_is_exact_at_every_rate)
{
    static const uint32_t rates[] = { 8000, 11025, 16000, 22050, 44100, 48000, 96000, 192000 };
    static fm_chorus ch;
    size_t k;
    for (k = 0; k < sizeof rates / sizeof rates[0]; k++) {
        double want = 1 - exp(-2 * 3.14159265358979 * 4075.0 / rates[k]), got;
        fm_chorus_init(&ch, rates[k]);
        fm_chorus_set_mode(&ch, FM_CHORUS_SLOW);
        got = ch.wet_k / 65536.0;
        if (fabs(got - want) > 1e-3) printf("    %u Hz: k %.5f, want %.5f\n", rates[k], got, want);
        TT_CHECK(fabs(got - want) <= 1e-3);
    }
}

/*
 * A quiet passage keeps a clean wet (#433). The chorus is linear but for its rounding, so the same input 256 times
 * as loud through a second chorus, its output divided by 256, is the reference: that one's rounding ends up 48 dB
 * further down. The input is the chord C4 E4 G4 as sines, peaking near 0.0045 (-47 dBFS; 1.0 is the mix's full
 * scale), a patch that sends the chorus a low level. What is left between the two outputs is the delay line's
 * rounding as it comes out of the taps and the wet path. It does not fall with the signal, and on a chord of
 * periodic voices it gathers into difference tones (#433: 62 and 68 Hz under this chord). Returns its RMS on the
 * worse side, dB re 1.0, from 0.1 s to 2 s; *wet_db gets the left wet's own RMS there (the reference's, less the
 * dry). The floor must stay under -115 dB: the int16 line (14 fraction bits) left it at -101.8 in every mode,
 * 48.6 dB under this chord's wet; the int32 line (18 bits) puts it at -125.5.
 */
#define CH_QUIET_LOUDER 256
#define CH_QUIET_FLOOR_DB -115.0

static double ch_quiet_floor_db(uint8_t mode, double *wet_db)
{
    static const double hz[3] = { 261.626, 329.628, 391.995 };
    static fm_chorus quiet, loud;
    const double one = (double)(1 << 24);
    double err_l = 0, err_r = 0, wet = 0;
    uint32_t n, count = 0;
    fm_chorus_init(&quiet, CH_RATE);
    fm_chorus_init(&loud, CH_RATE);
    fm_chorus_set_mode(&quiet, mode);
    fm_chorus_set_mode(&loud, mode);
    for (n = 0; n < CH_RATE * 2; n++) {
        double t = 2 * 3.14159265358979 * (double)n / CH_RATE, ref_l, ref_r;
        int32_t x = (int32_t)floor(0.0015 * one * (sin(hz[0] * t) + sin(hz[1] * t) + sin(hz[2] * t)) + 0.5);
        int32_t l, r, big_l, big_r;
        fm_chorus_process(&quiet, x, &l, &r);
        fm_chorus_process(&loud, x * CH_QUIET_LOUDER, &big_l, &big_r);
        if (n < CH_RATE / 10) continue;
        ref_l = (double)big_l / CH_QUIET_LOUDER;
        ref_r = (double)big_r / CH_QUIET_LOUDER;
        err_l += (l - ref_l) * (l - ref_l);
        err_r += (r - ref_r) * (r - ref_r);
        wet += (ref_l - x) * (ref_l - x);
        count++;
    }
    if (err_r > err_l) err_l = err_r;
    *wet_db = 10 * log10(wet / count / (one * one));
    return 10 * log10(err_l / count / (one * one) + 1e-30);
}

TT_TEST(chorus_keeps_a_quiet_chords_wet_clean)
{
    int mode, noisy = 0;
    for (mode = 1; mode < FM_CHORUS_MODE_COUNT; mode++) {
        double wet, floor_db = ch_quiet_floor_db((uint8_t)mode, &wet);
        printf("    chorus mode %d: quiet chord's wet %.1f dB, its rounding floor %.1f dB (%.1f dB under the wet)\n",
               mode, wet, floor_db, wet - floor_db);
        if (!(floor_db < CH_QUIET_FLOOR_DB)) noisy++;
    }
    TT_CHECK_EQ(noisy, 0);
}

/*
 * A tap follows the swept delay closely on a loud, bright input: the delay's fraction keeps enough bits. The model
 * is the chorus in double precision: the delay from the chorus's own LFO phase, center and depth (their units are
 * in chorus_state.h), the input's history read at that delay with linear interpolation, times the wet path's 1.21,
 * through its two 1-poles. The input is a 5 kHz sine at 0.25: its neighboring samples differ by much of its
 * level, so a coarse delay fraction shows, and the line's own rounding is far below that at this level. Returns
 * how far under the wet (the model's) the difference between the chorus's wet and the model's is, dB, on the worse
 * side, from 0.1 s to 2 s. A fraction cut to n bits reads late by half a step on average, which is in the figure.
 */
static double ch_tap_error_db(uint8_t mode)
{
    static fm_chorus ch;
    static double hist[CH_RATE * 2];
    double pole[2][2] = { { 0, 0 }, { 0, 0 } }, err[2] = { 0, 0 }, wet[2] = { 0, 0 }, k, worst;
    uint32_t n;
    int side;
    fm_chorus_init(&ch, CH_RATE);
    fm_chorus_set_mode(&ch, mode);
    k = ch.wet_k / 65536.0;
    for (n = 0; n < CH_RATE * 2; n++) {
        int32_t x = (int32_t)floor(0.25 * (1 << 24) * sin(2 * 3.14159265358979 * 5000.0 * (double)n / CH_RATE) + 0.5);
        /* the triangle from the phase: -1 at 0, +1 at half a cycle, as the mode table's sweep either side */
        double p = ch.lfo_phase / 4294967296.0, tri = p < 0.5 ? 4 * p - 1 : 3 - 4 * p;
        int32_t out[2];
        hist[n] = x;
        fm_chorus_process(&ch, x, &out[0], &out[1]);
        for (side = 0; side < 2; side++) {
            double d = (ch.center + (side ? -1 : 1) * ch.depth * tri) / 65536.0, f = d - floor(d), tap = 0, w;
            uint32_t whole = (uint32_t)floor(d);
            if (n > whole) tap = hist[n - whole] * (1 - f) + hist[n - whole - 1] * f;
            pole[side][0] += (tap * CH_WET_GAIN_Q15 / 32768.0 - pole[side][0]) * k;
            pole[side][1] += (pole[side][0] - pole[side][1]) * k;
            if (n < CH_RATE / 10) continue;
            w = (double)out[side] - x;
            err[side] += (w - pole[side][1]) * (w - pole[side][1]);
            wet[side] += pole[side][1] * pole[side][1];
        }
    }
    worst = 10 * log10(wet[0] / (err[0] + 1e-9));
    if (10 * log10(wet[1] / (err[1] + 1e-9)) < worst) worst = 10 * log10(wet[1] / (err[1] + 1e-9));
    return worst;
}

/*
 * The bound (#433's review): with the delay's 15-bit fraction and 64-bit products the taps read 96.1 to 96.7 dB
 * under the wet. A fraction cut to 11 bits, which is what fits a 32-bit product with this line, reads 74.4 to 74.5
 * and must fail; cut to 10 bits it reads 67.3 to 68.5.
 */
#define CH_TAP_ERROR_DB 90.0

TT_TEST(chorus_taps_follow_the_swept_delay_on_a_loud_bright_input)
{
    int mode, coarse = 0;
    for (mode = 1; mode < FM_CHORUS_MODE_COUNT; mode++) {
        double under = ch_tap_error_db((uint8_t)mode);
        printf("    chorus mode %d: 5 kHz sine, taps off the double-precision model by %.1f dB under the wet\n", mode, under);
        if (!(under > CH_TAP_ERROR_DB)) coarse++;
    }
    TT_CHECK_EQ(coarse, 0);
}

static void run_chorus_tests(void)
{
    TT_RUN(chorus_taps_follow_the_swept_delay_on_a_loud_bright_input);
    TT_RUN(chorus_keeps_a_quiet_chords_wet_clean);
    TT_RUN(chorus_left_right_correlation_matches_pg8x);
    TT_RUN(chorus_wet_path_matches_pg8x);
    TT_RUN(chorus_wet_tail_settles_to_exact_silence);
    TT_RUN(chorus_wet_coefficient_is_exact_at_every_rate);
    TT_RUN(chorus_raises_a_held_saw_about_3_db_like_pg8x);
    TT_RUN(chorus_sweeps_at_pg8x_rate_in_modes_one_and_two);
    TT_RUN(chorus_off_engine_output_is_bit_exact_with_pre_chorus_engine);
    TT_RUN(chorus_switched_back_off_passes_input_through);
    TT_RUN(chorus_on_makes_left_and_right_differ_for_a_mono_voice);
    TT_RUN(chorus_modes_differ_in_rate_and_depth);
    TT_RUN(chorus_keeps_a_low_notes_bass_in_phase);
    TT_RUN(chorus_output_stays_bounded_for_eight_full_scale_voices);
    TT_RUN(chorus_engine_full_chord_never_clips);
    TT_RUN(chorus_handles_extreme_rates_and_unknown_modes);
    TT_RUN(chorus_memory_is_fixed_and_small);
    TT_RUN(engine_storage_stays_within_its_documented_size);
    TT_RUN(chorus_delay_line_clamps_hot_input_to_two);
    TT_RUN(chorus_turned_on_again_starts_from_a_silent_line);
    TT_RUN(all_sound_off_silences_the_chorus_tail);
    TT_RUN(chorus_adds_no_dc_offset);
    TT_RUN(chorus_line_has_headroom_for_the_loudest_mix);
    TT_RUN(chorus_block_matches_sample_by_sample);
    TT_RUN(chorus_block_writes_right_without_reading_it);
    TT_RUN(chorus_reinit_then_on_starts_from_a_silent_line);
}
