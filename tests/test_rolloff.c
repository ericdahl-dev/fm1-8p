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

/* The ring probe held on `note` with DCO-2 `cents` sharp, at highpass `step`, after RO_SETTLE. */
static const int16_t *ro_ring(uint8_t note, int32_t cents, int32_t step)
{
    fm_engine_init(&ro_eng, RO_RATE, 4);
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

/* The beat line over the sum line, dB, of the ring probe. */
static double ro_beat_db(uint8_t note, int32_t cents, int32_t step)
{
    double f1 = note_hz(note), f2 = f1 * pow(2.0, cents / 1200.0);
    const int16_t *x = ro_ring(note, cents, step);
    return 20.0 * log10(tone_amp(x, RO_SPAN, 0, f2 - f1, RO_RATE) / tone_amp(x, RO_SPAN, 0, f2 + f1, RO_RATE));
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

static void run_rolloff_tests(void)
{
    TT_RUN(rolloff_flat_beat_falls_as_pg8x);
    TT_RUN(rolloff_boost_beat_falls_as_pg8x);
    TT_RUN(rolloff_dc_settles_to_nothing);
}
