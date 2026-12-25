/*
 * The sub-audio rolloff (#464): PG-8X 2.0.13 rolls off below about 10 Hz, at about 12 dB an octave, where ours
 * was flat to DC. Measured at the engine's output, so the tests hold wherever the rolloff sits.
 *
 * The probe is the issue's: the ring of two square DCOs, DCO-1 muted at the mixer, so the output is the ring
 * product. A +-1 square ring puts equal energy in the beat line (DCO-2 minus DCO-1) and the sum line (their
 * sum), so the beat line over the sum line reads the low end's response at the beat. Filter open, resonance 0,
 * the VCA a gate, chorus off, 48 kHz.
 *
 * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
 */

#define RO_RATE 48000u
#define RO_SETTLE (3u * RO_RATE)  /* the slowest pair (0.53 Hz) has settled to well under 0.1 dB */
#define RO_SPAN (8u * RO_RATE)    /* 8 s: 8.5 cycles of the slowest beat, 1.06 Hz */
static int16_t ro_buf[2 * (RO_SETTLE + RO_SPAN)];
static fm_engine ro_eng;

/* The ring probe held on `note` with DCO-2 `cents` sharp, at highpass `step`, after RO_SETTLE, at `rate`
 * (RO_RATE or below: ro_buf holds RO_SETTLE + RO_SPAN frames). */
static const int16_t *ro_ring_at(uint8_t note, int32_t cents, int32_t step, uint32_t rate)
{
    fm_engine_init(&ro_eng, rate, 4);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC1_WAVE, FM_WAVE_SQUARE);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC2_WAVE, FM_WAVE_SQUARE);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC_RING, 1);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC1_LEVEL, 0);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC2_LEVEL, 1000);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC2_FINE_CENTS, cents);
    fm_engine_set_param(&ro_eng, FM_PARAM_AMP_GATE, 1);
    fm_engine_set_param(&ro_eng, FM_PARAM_HIGHPASS_STEP, step);
    fm_engine_note_on(&ro_eng, note, 100);
    fm_engine_render(&ro_eng, ro_buf, RO_SETTLE + RO_SPAN);
    return ro_buf + 2 * RO_SETTLE;
}

static const int16_t *ro_ring(uint8_t note, int32_t cents, int32_t step)
{
    return ro_ring_at(note, cents, step, RO_RATE);
}

/* The beat line over the sum line, dB, of the ring probe at `rate`. */
static double ro_beat_db_at(uint8_t note, int32_t cents, int32_t step, uint32_t rate)
{
    double f1 = note_hz(note), f2 = f1 * pow(2.0, cents / 1200.0);
    const int16_t *x = ro_ring_at(note, cents, step, rate);
    return 20.0 * log10(tone_amp(x, RO_SPAN, 0, f2 - f1, rate) / tone_amp(x, RO_SPAN, 0, f2 + f1, rate));
}

static double ro_beat_db(uint8_t note, int32_t cents, int32_t step)
{
    return ro_beat_db_at(note, cents, step, RO_RATE);
}

/* One point of PG-8X's table: the note and DCO-2 cents that play its beat here, its beat, and PG-8X's dB. */
typedef struct {
    uint8_t note;
    int32_t cents;
    double beat_hz, pg_db;
} ro_point;

static int ro_check(const ro_point *p, int count, int32_t step, const char *what)
{
    int i, ok = 1;
    for (i = 0; i < count; i++) {
        double db = ro_beat_db(p[i].note, p[i].cents, step);
        printf("    %s, beat %.2f Hz: %+.2f dB (PG-8X %+.2f)\n", what, p[i].beat_hz, db, p[i].pg_db);
        ok &= fabs(db - p[i].pg_db) < 1.0;
    }
    return ok;
}

/*
 * At the flat position (highpass step 0, PG-8X's HPF 1) the beat line falls as PG-8X's does, within 1 dB.
 * PG-8X 2.0.13 (SELFNOISE 0, chorus off, 48 kHz; #464's probe): -28.64 dB at a 1.07 Hz beat, -11.57 at 3.57,
 * -5.17 at 7.22, -0.35 at 28.9. Its beats there are 1 % from ours (DCO-2 FINE against our cents), under 0.2 dB
 * of slope. Flat to DC, ours read 0.00, 0.00, +0.01 and +0.08.
 */
TT_TEST(rolloff_flat_beat_falls_as_pg8x)
{
    static const ro_point p[] = {
        { 60, 7, 1.06, -28.64 }, { 48, 47, 3.60, -11.57 }, { 60, 47, 7.20, -5.17 }, { 84, 47, 28.8, -0.35 },
    };
    TT_CHECK(ro_check(p, 4, 0, "flat"));
}

/*
 * At the bass boost (step 4, PG-8X's HPF 0) as well: PG-8X there reads -7.15 dB at 1.07 Hz, +1.43 at 3.57,
 * +3.63 at 7.22 and +4.25 at 28.9 (the shelf lifts the beat over the sum line). Ours, flat to DC under the
 * shelf, read +4.99, +4.63, +4.96 and +4.62.
 */
TT_TEST(rolloff_boost_beat_falls_as_pg8x)
{
    static const ro_point p[] = {
        { 60, 7, 1.06, -7.15 }, { 48, 47, 3.60, 1.43 }, { 60, 47, 7.20, 3.63 }, { 84, 47, 28.8, 4.25 },
    };
    TT_CHECK(ro_check(p, 4, 4, "boost"));
}

/*
 * DC settles to nothing. Two squares at one pitch ring to a square at twice it plus DC: ours, flat to DC, held
 * -0.114 of full scale there. After RO_SETTLE the mean (Blackman-Harris windowed, so the square's own lines
 * read under -90 dB) is under 1e-4 of full scale (-80 dB).
 */
TT_TEST(rolloff_dc_settles_to_nothing)
{
    double dc = tone_amp(ro_ring(48, 0, 0), RO_SPAN, 0, 0.0, RO_RATE) / 2.0 / 32768.0;
    printf("    ring at one pitch: DC %.6f of full scale\n", dc);
    TT_CHECK(dc < 1e-4);
}

/*
 * The corners come from the sample rate, so the slope holds at 44.1 kHz too: at the same probe, within 0.1 dB of
 * 48 kHz's (the response is in Hz, not in samples), at the flat position's 3.6 Hz beat and the boost's 1.06 Hz.
 * 48 kHz's coefficients at 44.1 kHz would put the corners 8.8 % high and move these 0.93 and 0.81 dB, inside
 * the 1 dB against PG-8X, which is checked too (-11.57 and -7.15 dB, measured at 48 kHz).
 */
TT_TEST(rolloff_slope_holds_at_44k1)
{
    double flat48 = ro_beat_db_at(48, 47, 0, RO_RATE), flat44 = ro_beat_db_at(48, 47, 0, 44100);
    double boost48 = ro_beat_db_at(60, 7, 4, RO_RATE), boost44 = ro_beat_db_at(60, 7, 4, 44100);
    printf("    flat, beat 3.60 Hz: %+.2f dB at 44.1 kHz, %+.2f at 48 (PG-8X -11.57); "
           "boost, beat 1.06 Hz: %+.2f at 44.1, %+.2f at 48 (PG-8X -7.15)\n", flat44, flat48, boost44, boost48);
    TT_CHECK(fabs(flat44 - flat48) < 0.1);
    TT_CHECK(fabs(boost44 - boost48) < 0.1);
    TT_CHECK(fabs(flat44 - -11.57) < 1.0);
    TT_CHECK(fabs(boost44 - -7.15) < 1.0);
}

/* At the bass boost (step 4) the slower pair (0.53 and 3.68 Hz) takes the DC off too, inside RO_SETTLE. */
TT_TEST(rolloff_dc_settles_at_the_boost)
{
    double dc = tone_amp(ro_ring(48, 0, 4), RO_SPAN, 0, 0.0, RO_RATE) / 2.0 / 32768.0;
    printf("    boost, ring at one pitch: DC %.6f of full scale\n", dc);
    TT_CHECK(dc < 1e-4);
}

/*
 * The rolloff's state: a low note with DC (a 10 % pulse on note 24) held for a second loads it. `loaded` 0
 * holds the same note with DCO-1 at level 0, so the oscillators' phases match and only the rolloff's input
 * differs (it then sits at 0). Then DCO-1 back at full, CC 120 if `all_off`, and note 36 for RO_NEXT frames.
 */
#define RO_NEXT 4800u
static int16_t ro_next_a[2 * RO_NEXT], ro_next_b[2 * RO_NEXT];
static void ro_after_low_note(int16_t *out, int loaded, int all_off)
{
    fm_engine_init(&ro_eng, RO_RATE, 1);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC1_WAVE, FM_WAVE_PULSE);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC1_PULSE_WIDTH_PCT, 10);
    fm_engine_set_param(&ro_eng, FM_PARAM_AMP_GATE, 1);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC1_LEVEL, loaded ? 1000 : 0);
    fm_engine_note_on(&ro_eng, 24, 100);
    fm_engine_render(&ro_eng, ro_buf, RO_RATE);
    fm_engine_set_param(&ro_eng, FM_PARAM_OSC1_LEVEL, 1000);
    if (all_off) fm_engine_controller(&ro_eng, 120, 0);
    fm_engine_note_on(&ro_eng, 36, 100);
    fm_engine_render(&ro_eng, out, RO_NEXT);
}

/* All sound off clears the rolloff's state: after it, the next note renders as if the low note had left
 * nothing in it, sample for sample. */
TT_TEST(rolloff_state_clears_on_all_sound_off)
{
    ro_after_low_note(ro_next_a, 1, 1);
    ro_after_low_note(ro_next_b, 0, 1);
    TT_CHECK(peak_abs(ro_next_a, 0, RO_NEXT) > 1000);
    TT_CHECK(memcmp(ro_next_a, ro_next_b, sizeof ro_next_a) == 0);
}

/* Without it, the state carries into the next note on the voice, as PG-8X's does: the low note's DC, held
 * by the rolloff, decays through the next note's first 50 ms (1555 LSB apart in the first 10 ms, 395 at 20 to
 * 30 ms, 16 at 50 to 60). Read from 20 ms on: the first 10 ms differ without the rolloff too (911 LSB before
 * it, the source lowpass and the attack's first samples; nothing from 10 ms on). */
TT_TEST(rolloff_state_carries_into_the_next_note)
{
    int worst = 0;
    size_t i;
    ro_after_low_note(ro_next_a, 1, 0);
    ro_after_low_note(ro_next_b, 0, 0);
    for (i = 2 * 960; i < 2 * 1920; i++)
        if (abs(ro_next_a[i] - ro_next_b[i]) > worst) worst = abs(ro_next_a[i] - ro_next_b[i]);
    printf("    next note at 20 to 40 ms, loaded against not: largest difference %d LSB\n", worst);
    TT_CHECK(worst > 100);
}

/*
 * Every path a voice renders by runs the rolloff once on each sample: held and releasing (chunks, or a sample at a
 * time) with the filter a wire and running. Over a block, its state moves as fm_filter_rolloff moves it over the
 * oscillators' own samples, so a path that skips it, or runs it twice, fails here. The filter's own steps leave
 * the state alone, and with no LFO and no glide the oscillators are at rest.
 */
TT_TEST(rolloff_runs_once_a_sample_on_every_voice_path)
{
    static fm_osc_pair osc;
    static fm_filter want;
    static int16_t out[2 * 64];
    int path, i, b;
    for (path = 0; path < 4; path++) {
        int same = 1, moved = 0, releasing = path & 1, filtered = path >> 1;
        fm_voice *v = &ro_eng.voices[0];
        fm_engine_init(&ro_eng, RO_RATE, 1);
        fm_engine_set_param(&ro_eng, FM_PARAM_OSC2_LEVEL, 700);
        fm_engine_set_param(&ro_eng, FM_PARAM_AMP_RELEASE_MS, 1000);
        if (filtered) {
            fm_engine_set_param(&ro_eng, FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
            fm_engine_set_param(&ro_eng, FM_PARAM_FILTER_RESONANCE, 700);
        }
        fm_engine_note_on(&ro_eng, 36, 100);
        fm_engine_render(&ro_eng, out, 64);
        if (releasing) fm_engine_note_off(&ro_eng, 36);
        for (b = 0; b < 40; b++) {
            osc = v->osc;
            want = v->vf.f;
            fm_engine_render(&ro_eng, out, 64);
            for (i = 0; i < 64; i++) (void)fm_filter_rolloff(&want, fm_osc_pair_next(&osc));
            same &= memcmp(want.ro, v->vf.f.ro, sizeof want.ro) == 0 &&
                    memcmp(want.ro_c, v->vf.f.ro_c, sizeof want.ro_c) == 0;
            moved |= want.ro[0] != 0 && want.ro[1] != 0;
        }
        TT_CHECK_EQ(v->amp_env.stage == FM_ENV_RELEASE, releasing);
        TT_CHECK_EQ(fm_vfilter_is_wire(&v->vf), !filtered);
        TT_CHECK_EQ(fm_voice_busy(v) == 0, !filtered); /* 0: the loop for a filter at rest */
        TT_CHECK(moved);
        printf("    rolloff on every sample, %s, filter %s: %s\n", releasing ? "releasing" : "held",
               filtered ? "running" : "a wire", same ? "yes" : "NO");
        TT_CHECK(same);
    }
}

/* A release that ends inside a chunk: the rolloff stops where the voice does, having run once on each sample the
 * oscillators played, with the filter a wire and running. */
TT_TEST(rolloff_stops_with_the_voice)
{
    static fm_osc_pair osc;
    static fm_filter want;
    static int16_t out[2 * 64];
    int filtered, i, b;
    for (filtered = 0; filtered < 2; filtered++) {
        int n = 0;
        fm_voice *v = &ro_eng.voices[0];
        fm_engine_init(&ro_eng, RO_RATE, 1);
        fm_engine_set_param(&ro_eng, FM_PARAM_AMP_RELEASE_MS, 5);
        if (filtered) fm_engine_set_param(&ro_eng, FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
        fm_engine_note_on(&ro_eng, 36, 100);
        for (b = 0; b < 20; b++) fm_engine_render(&ro_eng, out, 64);
        fm_engine_note_off(&ro_eng, 36);
        osc = v->osc;
        want = v->vf.f;
        for (b = 0; b < 40; b++) fm_engine_render(&ro_eng, out, 64);
        TT_CHECK_EQ(v->amp_env.stage, FM_ENV_IDLE);
        for (i = 0; i < 40 * 64 && osc.osc[0].phase != v->osc.osc[0].phase; i++, n++)
            (void)fm_filter_rolloff(&want, fm_osc_pair_next(&osc));
        printf("    released: the voice stopped after %d samples (%d past a chunk)\n", n, n % 64);
        TT_CHECK(n > 0 && n < 40 * 64 && n % 64 != 0);
        TT_CHECK(memcmp(want.ro, v->vf.f.ro, sizeof want.ro) == 0);
        TT_CHECK(memcmp(want.ro_c, v->vf.f.ro_c, sizeof want.ro_c) == 0);
    }
}

static void run_rolloff_tests(void)
{
    TT_RUN(rolloff_runs_once_a_sample_on_every_voice_path);
    TT_RUN(rolloff_stops_with_the_voice);
    TT_RUN(rolloff_flat_beat_falls_as_pg8x);
    TT_RUN(rolloff_boost_beat_falls_as_pg8x);
    TT_RUN(rolloff_dc_settles_to_nothing);
    TT_RUN(rolloff_slope_holds_at_44k1);
    TT_RUN(rolloff_dc_settles_at_the_boost);
    TT_RUN(rolloff_state_clears_on_all_sound_off);
    TT_RUN(rolloff_state_carries_into_the_next_note);
}
