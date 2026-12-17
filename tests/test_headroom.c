/*
 * The device's headroom (#320): the playable module (firmware/play.c) on its 4 voices at 44.1 kHz, booted on
 * SOUNDTRACK (the default patch): velocity-127 chords held 34 s, past the 32 s filter attack, and everyday
 * velocity-100 chords held 10 s. Measured through play_render, the device's own output path (the engine's
 * output stage at FM_OUT_SHIFT_DEVICE 0, #342: the makeup and the soft clip, the engine's own level, under
 * the Q15 rails). The knee figure comes from a twin at output shift 0, as the stage's soft clip sees it.
 */
#include "../firmware/play.h"

static play hr_p, hr_q;     /* the device; its twin at the engine's level (shift 0) */
static int32_t hr_out[2 * PLAY_BLOCK], hr_eng[2 * PLAY_BLOCK];

/* The engine's soft-clip knee in its int16 output at shift 0: output.c's OUT_KNEE (12083420, Q8.24 after
 * the makeup) through to_int16's shift of 9. Every sample past it has been bent. */
#define HR_KNEE (12083420 >> 9)

typedef struct {
    int ok;             /* play_init succeeded */
    double peak_dbfs;   /* the largest |sample| at the module's output */
    double sat_pct;     /* the share of samples saturated at +-32767 */
    double knee_pct;    /* the share of the engine's samples past its soft-clip knee (-2.85 dBFS) */
} hr_stats;

static hr_stats hr_chord(const uint8_t *notes, int count, uint32_t seconds, uint32_t vel)
{
    hr_stats s = { 0, -200, 0, 0 };
    uint32_t b, i, blocks = seconds * PLAY_FS / PLAY_BLOCK, n = 0, sat = 0, knee = 0;
    int32_t peak = 0;
    int k;
    if (play_init(&hr_p) != 0 || play_init(&hr_q) != 0 || fm_engine_set_output_shift(&hr_q.engine, 0) != FM_OK)
        return s;
    s.ok = 1;
    for (k = 0; k < count; k++) {
        play_note(&hr_p, notes[k], vel);
        play_note(&hr_q, notes[k], vel);
    }
    for (b = 0; b < blocks; b++) {
        for (i = 0; i < 2 * PLAY_BLOCK; i++) hr_out[i] = hr_eng[i] = 0;
        play_render(&hr_p, hr_out, PLAY_BLOCK);
        play_render(&hr_q, hr_eng, PLAY_BLOCK);
        for (i = 0; i < 2 * PLAY_BLOCK; i++) {
            int32_t a = hr_out[i] < 0 ? -hr_out[i] : hr_out[i], e = hr_eng[i] < 0 ? -hr_eng[i] : hr_eng[i];
            if (a > peak) peak = a;
            if (a >= 32767) sat++;
            if (e > HR_KNEE) knee++;
            n++;
        }
    }
    s.peak_dbfs = peak ? 20 * log10(peak / 32767.0) : -200;
    s.sat_pct = 100.0 * sat / n;
    s.knee_pct = 100.0 * knee / n;
    return s;
}

/* One pinned case: its figures, printed, then each inside its band. A knee band of -1 is not checked. */
typedef struct {
    const char *name;
    uint8_t notes[4];
    int count;
    uint32_t seconds, vel;
    double sat_min, sat_max, peak_min, peak_max, knee_min, knee_max;
} hr_pin;

static int hr_check(const hr_pin *p)
{
    hr_stats s = hr_chord(p->notes, p->count, p->seconds, p->vel);
    printf("    SOUNDTRACK %s at %u, held %u s: module peak %+.2f dBFS (pin %+.2f..%+.2f), %.3f %% saturated "
           "(pin %.4f..%.4f); engine %.3f %% past its knee\n", p->name, (unsigned)p->vel, (unsigned)p->seconds,
           s.peak_dbfs, p->peak_min, p->peak_max, s.sat_pct, p->sat_min, p->sat_max, s.knee_pct);
    return s.ok && s.sat_pct >= p->sat_min && s.sat_pct <= p->sat_max && s.peak_dbfs >= p->peak_min &&
           s.peak_dbfs <= p->peak_max && (p->knee_min < 0 || (s.knee_pct >= p->knee_min && s.knee_pct <= p->knee_max));
}

static int hr_check_all(const hr_pin *p, size_t n)
{
    size_t k;
    int ok = 1;
    for (k = 0; k < n; k++)
        ok &= hr_check(&p[k]);
    return ok;
}

/*
 * A PIN, not a goal (#320): the figures at FM_OUT_SHIFT_DEVICE 0 (the engine's level, no module gain), inside
 * a band either way, so a change to the level, the chorus (#319) or aftertouch (#61), up or down, shows as a
 * measured difference and has to move these on purpose. Nothing saturates: velocity-127 chords held past the
 * filter attack peak 0.9 to 1.5 dB under the rails, with PG-8X's chorus wet path (#319). The engine's own soft
 * clip (past -2.85 dBFS) bends 0.2 to about 1.0 % of their samples, whatever the module's gain.
 */
TT_TEST(headroom_soundtrack_velocity_127_chords_pinned)
{
    /* Measured with the source lowpass (#299), which takes a little off the chords' top band and so off their
     * peaks and the knee, and with #151's top of the cutoff range, which these envelopes pass through. In
     * brackets: main b11c3cf (#299 alone, #388), then 8f9b933 before it. The third chord's knee band is re-centered
     * on #151's figure and tight enough that #299's 0.951 does not pass: that move is #151's. The decay and
     * release refit (PG-8X's tau, 3..6 % longer) holds SOUNDTRACK's filter and amp envelopes near their tops
     * longer (ENV1's decay 1616 to 1683 ms, ENV2's 7986 to 8410): its knee band is re-centered on that figure.
     * PG-8X's attack shape (an RC toward 1.28 x the peak) and its attack times (the amp's 80 1884 to 2107 ms)
     * move all three knees again (0.219, 0.474 and 1.149 %, peaks -1.39, -0.89 and -0.89 dBFS): re-centered.
     * The filter envelope's ATTACK 127 at PG-8X's 38.84 s (it was clamped at 32 s, #437) moves them back down
     * (0.207, 0.434 and 1.076 %): re-centered. Each voice's sub-audio rolloff (#464, PG-8X's 12 dB/oct below
     * about 10 Hz) takes the low notes' DC and sub-audio part off the sum (0.203, 0.409 and 0.997 %, peaks -1.48,
     * -0.96 and -0.93 dBFS): the third knee is re-centered; the band is our own pin, not a PG-8X figure. */
    static const hr_pin c[] = {
        { "C3 E3 G3 C4", { 48, 52, 55, 60 }, 4, 34, 127, 0, 0, -2.05, -0.95, 0.19, 0.225 },  /* peak -1.48 dBFS, knee 0.203 % (before the rolloff: -1.49, 0.207; before the attack range: -1.39, 0.219; before the attack shape: -1.51, 0.194; -1.51, 0.195; -1.51, 0.195) */
        { "C2 C3 G5 G6", { 36, 48, 79, 91 }, 4, 34, 127, 0, 0, -1.5, -0.4, 0.405, 0.465 },    /* peak -0.96 dBFS, knee 0.409 % (before the rolloff: -0.93, 0.434; before the attack range: -0.89, 0.474; before the attack shape: -0.96, 0.394; -0.96, 0.397; -0.96, 0.398) */
        { "C1 C2 C7 C8", { 24, 36, 96, 108 }, 4, 34, 127, 0, 0, -1.45, -0.35, 0.97, 1.02 }, /* peak -0.93 dBFS, knee 0.997 % (before the rolloff: -0.89, 1.076; before the attack range: -0.89, 1.149; before the attack shape: -0.90, 1.009; before the decay refit: -0.92, 0.930; -0.90, 0.951; -0.89, 0.969) */
    };
    TT_CHECK(hr_check_all(c, sizeof c / sizeof c[0]));
}

/* The same pin for everyday playing at velocity 100 (#320), chords held 10 s: nothing saturates; a 4-note
 * chord peaks 2.8 dB under the rails, a triad 5.6 dB, one note 11.5 dB (with #319's wet path). */
TT_TEST(headroom_soundtrack_velocity_100_pinned)
{
    static const hr_pin c[] = {
        { "C4", { 60 }, 1, 10, 100, 0, 0, -12.05, -10.95, -1, -1 },                  /* peak -11.50 dBFS (main: -11.50; #319's wet path) */
        { "C4 E4 G4", { 60, 64, 67 }, 3, 10, 100, 0, 0, -6.15, -5.05, -1, -1 },      /* peak -5.61 dBFS (main: -5.61) */
        { "C3 E3 G3 C4", { 48, 52, 55, 60 }, 4, 10, 100, 0, 0, -3.35, -2.25, -1, -1 }, /* peak -2.81 dBFS (main: -2.81) */
    };
    TT_CHECK(hr_check_all(c, sizeof c / sizeof c[0]));
}

static void run_headroom_tests(void)
{
    TT_RUN(headroom_soundtrack_velocity_127_chords_pinned);
    TT_RUN(headroom_soundtrack_velocity_100_pinned);
}
