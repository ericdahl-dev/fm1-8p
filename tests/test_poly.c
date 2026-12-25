/* Polyphony tests: voices, stealing, sustain and bend (public API only). */
#include "../engine/fm1_8p.h"

#define PRATE 44100u
#define DFT_N 16384u

static fm_engine poly;
static int16_t pbuf[PRATE * 2 * 2]; /* up to 2 s of stereo */

/* Engine with `voices` voices and an organ-like envelope: 2 ms attack,
 * full sustain, and a release of tau 5 ms, so below -80 dB and idle in
 * 9.2 tau = 46 ms (the release is exponential). */
static void init_poly(uint8_t voices)
{
    fm_engine_init(&poly, PRATE, voices);
    fm_engine_set_param(&poly, FM_PARAM_AMP_ATTACK_MS, 2);
    fm_engine_set_param(&poly, FM_PARAM_AMP_DECAY_MS, 0);
    fm_engine_set_param(&poly, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 5);
}

/*
 * Level of `note`'s fundamental in DFT_N frames starting at frame `from`.
 * Notes 60..68 are used: a semitone apart (more than the DFT's main lobe)
 * and below the second harmonic of the lowest, so each reads alone.
 */
static double note_amp(const int16_t *stereo, size_t from, int note)
{
    return tone_amp(stereo + 2 * from, DFT_N, 0, note_hz(note), PRATE);
}

/* Level of one note played alone on an engine of `voices` voices. */
static double solo_amp(uint8_t voices, int note)
{
    init_poly(voices);
    fm_engine_note_on(&poly, (uint8_t)note, 100);
    fm_engine_render(&poly, pbuf, 2205 + DFT_N);
    return note_amp(pbuf, 2205, note);
}

TT_TEST(every_note_of_a_full_chord_sounds)
{
    static const uint8_t counts[] = { 4, 6, 8 };
    size_t c;
    int n;
    for (c = 0; c < sizeof counts; c++) {
        double ref = solo_amp(counts[c], 60);
        TT_CHECK(ref > 100);
        init_poly(counts[c]);
        for (n = 0; n < counts[c]; n++)
            fm_engine_note_on(&poly, (uint8_t)(60 + n), 100);
        fm_engine_render(&poly, pbuf, 2205 + DFT_N);
        for (n = 0; n < counts[c]; n++)
            TT_CHECK_NEAR(note_amp(pbuf, 2205, 60 + n) / ref, 1.0, 0.1);
    }
}

/* After the note-on that forces a steal: render, then check which of
 * notes 60..67 sound. `expect` holds 1 (sounds) or 0 (gone) per note. */
static int check_sounding(double ref, const int *expect)
{
    int n;
    fm_engine_render(&poly, pbuf, 2205 + DFT_N);
    for (n = 0; n < 8; n++) {
        double a = note_amp(pbuf, 2205, 60 + n) / ref;
        if (expect[n] ? a < 0.5 : a > 0.05) {
            printf("    note %d: level %.3f of solo, expected %s\n", 60 + n,
                   a, expect[n] ? "sounding" : "silent");
            return 0;
        }
    }
    return 1;
}

TT_TEST(extra_note_steals_the_oldest_held_voice_and_sounds)
{
    static const int first[8] = { 0, 1, 1, 1, 1, 1, 1, 0 };
    static const int second[8] = { 0, 0, 1, 1, 1, 1, 1, 1 };
    double ref = solo_amp(6, 60);
    int n;
    init_poly(6);
    for (n = 0; n < 6; n++) {
        fm_engine_note_on(&poly, (uint8_t)(60 + n), 100);
        fm_engine_render(&poly, pbuf, 441);
    }
    fm_engine_note_on(&poly, 66, 100);
    TT_CHECK(check_sounding(ref, first));
    /* the next oldest is now 61, not the voice that just took 66 */
    fm_engine_note_on(&poly, 67, 100);
    TT_CHECK(check_sounding(ref, second));
}

TT_TEST(extra_note_steals_the_oldest_released_voice_before_held_ones)
{
    static const int expect[8] = { 1, 1, 0, 1, 1, 1, 1, 0 };
    double ref = solo_amp(6, 60);
    int n;
    init_poly(6);
    fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 3000);
    for (n = 0; n < 6; n++)
        fm_engine_note_on(&poly, (uint8_t)(60 + n), 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_off(&poly, 62); /* released first: the one to steal */
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_off(&poly, 64); /* still releasing, keeps sounding */
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_on(&poly, 66, 100);
    TT_CHECK(check_sounding(ref, expect));
}

/*
 * The steal order, rank before age (fm_voice_hold, #73): a free voice before
 * a releasing one, a releasing one before one the pedal holds, one the pedal
 * holds before one its key holds, each even when the other is older. Two
 * voices, a 3 s release so a released note still sounds.
 */
static void init_steal_order(void)
{
    init_poly(2);
    fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 3000);
}

TT_TEST(steal_takes_a_free_voice_before_a_releasing_one)
{
    static const int expect[8] = { 1, 1, 0, 0, 0, 0, 0, 0 };
    double ref = solo_amp(2, 60);
    init_steal_order();
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_off(&poly, 60); /* releasing, the other voice free */
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_on(&poly, 61, 100);
    TT_CHECK(check_sounding(ref, expect));
}

TT_TEST(steal_takes_a_releasing_voice_before_a_pedal_held_one)
{
    static const int expect[8] = { 0, 1, 1, 0, 0, 0, 0, 0 };
    double ref = solo_amp(2, 60);
    init_steal_order();
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_off(&poly, 60); /* releasing */
    fm_engine_controller(&poly, 64, 127);
    fm_engine_note_on(&poly, 61, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_off(&poly, 61); /* the pedal holds it */
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_on(&poly, 62, 100); /* steals 60, not 61 */
    TT_CHECK(check_sounding(ref, expect));
}

TT_TEST(steal_takes_a_pedal_held_voice_before_a_key_held_one)
{
    static const int expect[8] = { 1, 0, 1, 0, 0, 0, 0, 0 };
    double ref = solo_amp(2, 60);
    init_steal_order();
    fm_engine_note_on(&poly, 60, 100); /* held by its key: the oldest */
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_controller(&poly, 64, 127);
    fm_engine_note_on(&poly, 61, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_off(&poly, 61); /* the pedal holds it */
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_on(&poly, 62, 100); /* steals 61, not 60 */
    TT_CHECK(check_sounding(ref, expect));
}

/* Largest sample-to-sample change over frames [from, to), both channels. */
static int max_jump(const int16_t *stereo, size_t from, size_t to)
{
    int jump = 0;
    size_t i;
    for (i = (from + 1) * 2; i < to * 2; i++) {
        int d = stereo[i] - stereo[i - 2];
        if (d < 0) d = -d;
        if (d > jump) jump = d;
    }
    return jump;
}

/*
 * Click threshold, in 16-bit LSB per sample (about -48 dBFS). Notes 0..4
 * (8 to 10 Hz) have periods over 4000 samples, so on a 4-voice engine
 * (voice peak 4096) their saws change by under 2 LSB per sample, and a
 * 5 ms attack or a release adds at most 19 per voice. Every voice here
 * starts at phase 0 and no saw wraps inside the 4000 frames checked.
 * Cutting or restarting a voice anywhere else in its cycle jumps by
 * hundreds or thousands of LSB.
 */
#define CLICK_LSB 128

TT_TEST(no_click_when_a_voice_starts_is_stolen_or_ends)
{
    int n;
    init_poly(4);
    fm_engine_set_param(&poly, FM_PARAM_AMP_ATTACK_MS, 5);
    fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 20);
    for (n = 0; n < 4; n++) { /* starts */
        fm_engine_note_on(&poly, (uint8_t)n, 127);
        fm_engine_render(&poly, pbuf + 2 * 100 * n, 100);
    }
    fm_engine_render(&poly, pbuf + 2 * 400, 1100);
    TT_CHECK(peak_abs(pbuf, 1000, 1500) > 4000);
    fm_engine_note_on(&poly, 4, 127); /* steals note 0's voice */
    fm_engine_render(&poly, pbuf + 2 * 1500, 1500);
    fm_engine_note_off(&poly, 1); /* ends */
    fm_engine_note_off(&poly, 2);
    fm_engine_render(&poly, pbuf + 2 * 3000, 1000);
    printf("    largest jump: %d LSB\n", max_jump(pbuf, 0, 4000));
    TT_CHECK(max_jump(pbuf, 0, 4000) <= CLICK_LSB);
}

/*
 * A note released right after it steals a voice still sounds: it starts
 * at once from the stolen note's level, then releases, and does not
 * stick. With the pedal down it is held.
 */
TT_TEST(note_released_right_after_a_steal_still_sounds)
{
    size_t i;
    int loud_after = 0;
    init_poly(1);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_on(&poly, 62, 100); /* steal */
    fm_engine_note_off(&poly, 62);     /* at once */
    fm_engine_render(&poly, pbuf, 441);
    /* from 60's level, then a 50 ms release */
    TT_CHECK(peak_abs(pbuf, 0, 441) > 5000);
    fm_engine_render(&poly, pbuf, PRATE / 10);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
    for (i = 2 * 2205; i < 2 * (PRATE / 10); i++)
        if (pbuf[i] != 0) loud_after = 1;
    TT_CHECK(!loud_after);

    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_controller(&poly, 64, 127);
    fm_engine_note_on(&poly, 62, 100); /* steal */
    fm_engine_note_off(&poly, 62);     /* held by the pedal */
    fm_engine_render(&poly, pbuf, PRATE / 2);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 1);
    TT_CHECK(peak_abs(pbuf, PRATE / 2 - 441, PRATE / 2) > 5000); /* -12 dB mix gain */
    fm_engine_controller(&poly, 64, 0);
    fm_engine_render(&poly, pbuf, PRATE / 10);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
}

/*
 * A note pressed again right after another note stole its voice gets a
 * voice by the usual rule: on one voice it steals it back and carries on
 * from the level there, and on two the oldest held voice goes. The same
 * pitch is never on two voices.
 */
TT_TEST(note_pressed_again_right_after_its_steal_comes_back)
{
    static const int expect[8] = { 1, 0, 1, 0, 0, 0, 0, 0 };
    double ref;
    int full, early;
    /* one voice: 60 never drops out, it carries on from where it was */
    init_poly(1);
    fm_engine_set_param(&poly, FM_PARAM_AMP_ATTACK_MS, 200);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, pbuf, PRATE / 2);
    full = peak_abs(pbuf, PRATE / 2 - 441, PRATE / 2);
    fm_engine_note_on(&poly, 62, 100); /* steals 60's voice */
    fm_engine_render(&poly, pbuf, 22);  /* 0.5 ms on */
    fm_engine_note_on(&poly, 60, 100); /* 60 again */
    fm_engine_render(&poly, pbuf, 882);
    early = peak_abs(pbuf, 882 - 176, 882);
    TT_CHECK((double)early / full > 0.7);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 1);

    /* two voices: 62 steals 60's voice, then 60 steals 61's, the oldest held */
    ref = solo_amp(2, 60);
    init_poly(2);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_note_on(&poly, 61, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_on(&poly, 62, 100); /* steals 60's voice (oldest) */
    fm_engine_note_on(&poly, 60, 100);
    TT_CHECK(check_sounding(ref, expect));
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 2);
}

TT_TEST(released_note_goes_silent_and_its_voice_idle)
{
    size_t i;
    int loud_after = 0;
    init_poly(4);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_note_on(&poly, 64, 100);
    fm_engine_render(&poly, pbuf, 441);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 2);
    fm_engine_note_off(&poly, 60);
    fm_engine_render(&poly, pbuf, 441); /* 10 ms of a 50 ms release */
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 2);
    fm_engine_note_off(&poly, 64);
    fm_engine_render(&poly, pbuf, 2205 + 441);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
    for (i = 2 * 2205; i < 2 * (2205 + 441); i++)
        if (pbuf[i] != 0) loud_after = 1;
    TT_CHECK(!loud_after);
}

/* A repeated note reuses its own voice instead of taking another. */
TT_TEST(repeated_note_reuses_its_voice)
{
    init_poly(4);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_on(&poly, 60, 100); /* still held */
    fm_engine_render(&poly, pbuf, 441);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 1);
    fm_engine_note_off(&poly, 60);
    fm_engine_render(&poly, pbuf, 220);
    fm_engine_note_on(&poly, 60, 100); /* while releasing */
    fm_engine_render(&poly, pbuf, 441);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 1);
    TT_CHECK(peak_abs(pbuf, 220, 441) > 1500); /* -12 dB mix gain */
}

TT_TEST(sustain_pedal_holds_released_notes_until_it_comes_up)
{
    static const int held[8] = { 1, 0, 1, 0, 1, 0, 0, 0 };
    static const int after[8] = { 0, 0, 0, 0, 1, 0, 0, 0 };
    double ref = solo_amp(4, 60);
    init_poly(4);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_controller(&poly, 64, 127); /* pedal down */
    fm_engine_note_on(&poly, 62, 100);
    fm_engine_note_on(&poly, 64, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_note_off(&poly, 60); /* held before the pedal went down */
    fm_engine_note_off(&poly, 62); /* pressed while it was down */
    /* 64 stays held by its key */
    fm_engine_render(&poly, pbuf, PRATE / 2); /* 10 x the release time */
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 3);
    TT_CHECK(check_sounding(ref, held));
    fm_engine_controller(&poly, 64, 0); /* pedal up */
    TT_CHECK(check_sounding(ref, after));
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 1);
}

/* Pitch, in cents relative to `note`, of what the engine plays now. */
static double cents_from(int note)
{
    double period;
    fm_engine_render(&poly, pbuf, PRATE / 2);
    period = period_from_crossings(pbuf + 2 * 4410, PRATE / 2 - 4410, 0);
    return 1200.0 * log2((PRATE / note_hz(note)) / period);
}

TT_TEST(pitch_bend_shifts_pitch_by_its_range)
{
    init_poly(4);
    TT_CHECK_EQ(fm_engine_get_param(&poly, FM_PARAM_BEND_RANGE), 2);
    fm_engine_note_on(&poly, 69, 100);
    TT_CHECK_NEAR(cents_from(69), 0, 1);
    fm_engine_pitch_bend(&poly, 0); /* full down: -2 semitones */
    TT_CHECK_NEAR(cents_from(69), -200, 1);
    fm_engine_pitch_bend(&poly, 12288); /* halfway up: +1 semitone */
    TT_CHECK_NEAR(cents_from(69), 100, 1);
    fm_engine_pitch_bend(&poly, 16383); /* full up: 8191/8192 of 2 */
    TT_CHECK_NEAR(cents_from(69), 200.0 * 8191 / 8192, 1);
    fm_engine_pitch_bend(&poly, 8192 + 1234); /* between semitones */
    TT_CHECK_NEAR(cents_from(69), 200.0 * 1234 / 8192, 1);
    /* new notes start bent, too */
    fm_engine_note_off(&poly, 69);
    fm_engine_controller(&poly, 120, 0);
    fm_engine_note_on(&poly, 57, 100);
    TT_CHECK_NEAR(cents_from(57), 200.0 * 1234 / 8192, 1);
    /* a wider range, and back to center */
    fm_engine_set_param(&poly, FM_PARAM_BEND_RANGE, 12);
    fm_engine_pitch_bend(&poly, 0);
    TT_CHECK_NEAR(cents_from(57), -1200, 1);
    fm_engine_pitch_bend(&poly, 8192);
    TT_CHECK_NEAR(cents_from(57), 0, 1);
    /* out-of-range values are ignored */
    fm_engine_pitch_bend(&poly, 16384);
    TT_CHECK_NEAR(cents_from(57), 0, 1);
}

/*
 * Every voice on at max velocity, full sustain and no attack, in
 * octaves: all saws start together and wrap together, so their peaks
 * line up, the worst case for the sum. No sample may reach full scale.
 */
/* #464: rolloff raises crest to PG's; Eric 12-16 accepted soft-clip use (option A). Samples past the knee in
 * the full chords: 16712 (main before the rolloff: 0), pinned within 3 %. */
#define KNEE_PIN_CHORD_LO 16210u
#define KNEE_PIN_CHORD_HI 17214u
TT_TEST(full_chord_at_max_velocity_never_clips)
{
    uint8_t voices;
    size_t knee = 0;
    for (voices = 1; voices <= FM_MAX_VOICES; voices++) {
        size_t i;
        int clipped = 0, n;
        init_poly(voices);
        fm_engine_set_param(&poly, FM_PARAM_AMP_ATTACK_MS, 0);
        for (n = 0; n < voices; n++)
            fm_engine_note_on(&poly, (uint8_t)(24 + 12 * n), 127);
        fm_engine_render(&poly, pbuf, PRATE);
        for (i = 0; i < 2 * PRATE; i++)
            if (pbuf[i] >= 32767 || pbuf[i] <= -32767) clipped = 1;
        TT_CHECK(!clipped);
        TT_CHECK(peak_abs(pbuf, 0, PRATE) < SOFT_CLIP_HOLD);
        knee += past_knee(pbuf, 0, PRATE);
        TT_CHECK(peak_abs(pbuf, 0, PRATE) > 8192 * 9 / 10); /* -12 dB mix gain */
    }
    /* #464: rolloff raises crest to PG's; Eric 12-16 accepted soft-clip use (option A) */
    printf("    full chords: %u samples past the knee\n", (unsigned)knee);
    TT_CHECK(knee >= KNEE_PIN_CHORD_LO && knee <= KNEE_PIN_CHORD_HI);
}

/*
 * Plays a pseudo-random stream of note ons and offs, pedal and bend
 * (fixed seed): `steps` events, `step` frames apart, each gap rendered in
 * calls of at most `block` frames. Returns the frames rendered.
 */
static size_t play_random(int16_t *out, uint32_t steps, uint32_t step,
                          uint32_t block)
{
    uint32_t seed = 12345, i;
    size_t done = 0;
    for (i = 0; i < steps; i++) {
        uint32_t r, left = step;
        seed = seed * 1103515245u + 12345u;
        r = seed >> 8;
        switch (r % 8) {
        case 0: case 1: case 2:
            fm_engine_note_on(&poly, (uint8_t)(36 + (r >> 4) % 48), 127);
            break;
        case 3: case 4:
            fm_engine_note_off(&poly, (uint8_t)(36 + (r >> 4) % 48));
            break;
        case 5:
            fm_engine_controller(&poly, 64, (uint8_t)((r >> 4) % 128));
            break;
        case 6:
            fm_engine_pitch_bend(&poly, (uint16_t)((r >> 4) % 16384));
            break;
        default:
            break;
        }
        while (left) {
            uint32_t m = left < block ? left : block;
            fm_engine_render(&poly, out + 2 * done, m);
            done += m;
            left -= m;
        }
    }
    return done;
}

/* #464: rolloff raises crest to PG's; Eric 12-16 accepted soft-clip use (option A). Samples past the knee in
 * random playing: 5338 (main before the rolloff: 0), pinned within 3 %. */
#define KNEE_PIN_RANDOM_LO 5177u
#define KNEE_PIN_RANDOM_HI 5499u
TT_TEST(random_playing_stays_bounded_and_ends_silent)
{
    static const uint32_t rates[] = { 8000, 44100, 192000 };
    static const uint8_t counts[] = { 1, 4, 6, 8 };
    size_t r, c, i, n, knee = 0;
    for (r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        for (c = 0; c < sizeof counts; c++) {
            int clipped = 0, loud_after = 0;
            TT_CHECK_EQ(fm_engine_init(&poly, rates[r], counts[c]), FM_OK);
            fm_engine_set_param(&poly, FM_PARAM_AMP_ATTACK_MS, 0);
            /* tau 2 ms: idle (-80 dB) in 18.4 ms, inside the 50 ms below */
            fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 2);
            fm_engine_set_param(&poly, FM_PARAM_BEND_RANGE, 24);
            n = play_random(pbuf, 400, 100, 100);
            for (i = 0; i < 2 * n; i++)
                if (pbuf[i] >= 32767 || pbuf[i] <= -32767) clipped = 1;
            TT_CHECK(!clipped);
            TT_CHECK(peak_abs(pbuf, 0, n) < SOFT_CLIP_HOLD);
            knee += past_knee(pbuf, 0, n);
            fm_engine_controller(&poly, 64, 0);
            fm_engine_controller(&poly, 123, 0);
            fm_engine_render(&poly, pbuf, rates[r] / 20); /* 50 ms */
            TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
            fm_engine_render(&poly, pbuf, 256);
            for (i = 0; i < 2 * 256; i++)
                if (pbuf[i] != 0) loud_after = 1;
            TT_CHECK(!loud_after);
        }
    }
    /* #464: rolloff raises crest to PG's; Eric 12-16 accepted soft-clip use (option A) */
    printf("    random playing: %u samples past the knee\n", (unsigned)knee);
    TT_CHECK(knee >= KNEE_PIN_RANDOM_LO && knee <= KNEE_PIN_RANDOM_HI);
}

/* Steals, pedal and bend give the same output whatever the block size. */
TT_TEST(polyphonic_output_does_not_depend_on_block_size)
{
    static int16_t whole[2 * 400 * 64], blocked[2 * 400 * 64];
    static const uint32_t sizes[] = { 1, 7, 256 };
    size_t k;
    init_poly(4);
    play_random(whole, 400, 64, 64);
    for (k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
        init_poly(4);
        play_random(blocked, 400, 64, sizes[k]);
        TT_CHECK(memcmp(whole, blocked, sizeof whole) == 0);
    }
}

/* Renders frames [from, to) of `out` (stereo), `block` frames per call. */
static void render_blocks(int16_t *out, uint32_t from, uint32_t to, uint32_t block)
{
    while (from < to) {
        uint32_t n = to - from < block ? to - from : block;
        fm_engine_render(&poly, out + 2 * from, n);
        from += n;
    }
}

/*
 * One voice: a held note, a steal whose key comes up 264 samples later
 * (inside a chunk, whatever the block size), a release that ends before
 * the next note, inside a chunk too, then another note on the same voice, whose oscillators carry on
 * from where the last note left them.
 */
static void play_steal_release(int16_t *out, uint32_t block, int32_t release_ms, int filtered)
{
    init_poly(1);
    fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, release_ms);
    if (filtered) {
        fm_engine_set_param(&poly, FM_PARAM_OSC2_LEVEL, 700);
        fm_engine_set_param(&poly, FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
        fm_engine_set_param(&poly, FM_PARAM_FILTER_RESONANCE, 700);
        fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_AMOUNT_CENTS, 3000);
    }
    fm_engine_note_on(&poly, 60, 100);
    render_blocks(out, 0, 1000, block);
    fm_engine_note_on(&poly, 64, 100); /* steals the voice */
    render_blocks(out, 1000, 1264, block);
    fm_engine_note_off(&poly, 64);
    render_blocks(out, 1264, 3000, block);
    fm_engine_note_on(&poly, 67, 100);
    render_blocks(out, 3000, 4096, block);
}

/*
 * A release that ends the note inside a chunk sounds the same,
 * and leaves the oscillators where they would be, whatever the block
 * size: the next note on the voice is the same too.
 */
TT_TEST(release_ending_mid_chunk_does_not_depend_on_block_size)
{
    static int16_t whole[2 * 4096], single[2 * 4096];
    int32_t ms;
    for (ms = 0; ms < 12; ms++) { /* landing all over a chunk; with the filter at rest and running */
        play_steal_release(whole, 64, ms, ms & 1);
        TT_CHECK_EQ(poly.voices[0].amp_env.stage == FM_ENV_IDLE, 0);
        play_steal_release(single, 1, ms, ms & 1);
        TT_CHECK(memcmp(whole, single, sizeof whole) == 0);
    }
}

/* The same release, its key up at one sample and its first block cut to every length 0..63, so it lands on each
 * place in a chunk, the first and the last sample too. */
TT_TEST(release_landing_anywhere_in_a_chunk_sounds_the_same)
{
    static int16_t chunked[2 * 4096], single[2 * 4096];
    uint32_t cut;
    int filtered, same = 1, landed = 1;
    for (filtered = 0; filtered < 2; filtered++)
        for (cut = 0; cut < 64; cut++) {
            int16_t *out[2];
            int k;
            out[0] = chunked;
            out[1] = single;
            for (k = 0; k < 2; k++) {
                init_poly(1);
                fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 1);
                if (filtered) {
                    fm_engine_set_param(&poly, FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
                    fm_engine_set_param(&poly, FM_PARAM_FILTER_RESONANCE, 700);
                }
                fm_engine_note_on(&poly, 60, 100);
                render_blocks(out[k], 0, 1000, k ? 1 : 64);
                fm_engine_note_off(&poly, 60);
                if (cut) render_blocks(out[k], 1000, 1000 + cut, k ? 1 : cut);
                render_blocks(out[k], 1000 + cut, 3000, k ? 1 : 64);
                landed &= poly.voices[0].amp_env.stage == FM_ENV_IDLE;
                fm_engine_note_on(&poly, 67, 100); /* its oscillators carry on from where the release left them */
                render_blocks(out[k], 3000, 4096, k ? 1 : 64);
            }
            same &= memcmp(chunked, single, sizeof chunked) == 0;
        }
    TT_CHECK(landed);
    TT_CHECK(same);
}

/*
 * A mix envelope (or none, then a glide back) through a note's attack, decay, sustain, a retrigger, a depth change
 * with the note held, its release and the next note, rendered `block` frames a call. A block of 1 is the sample at
 * a time path.
 */
typedef struct {
    int32_t level, depth, source, dyna, sync, ring, wave1, wave2, sustain;
} mix_case;

static void play_mix(int16_t *out, uint32_t block, const mix_case *c)
{
    init_poly(2);
    fm_engine_set_param(&poly, FM_PARAM_OSC1_WAVE, c->wave1);
    fm_engine_set_param(&poly, FM_PARAM_OSC2_WAVE, c->wave2);
    fm_engine_set_param(&poly, FM_PARAM_OSC2_COARSE_SEMIS, 7);
    fm_engine_set_param(&poly, FM_PARAM_OSC_SYNC, c->sync);
    fm_engine_set_param(&poly, FM_PARAM_OSC_RING, c->ring);
    fm_engine_set_param(&poly, FM_PARAM_OSC2_LEVEL, c->level);
    fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV_SOURCE, c->source);
    fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV_DYNA, c->dyna);
    fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV, c->depth);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_RESONANCE, 400);
    fm_engine_set_param(&poly, FM_PARAM_AMP_DECAY_MS, 10);
    fm_engine_set_param(&poly, FM_PARAM_AMP_SUSTAIN, c->sustain);
    fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 3);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_ATTACK_MS, 4);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_DECAY_MS, 3);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_SUSTAIN, c->sustain);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_RELEASE_MS, 2);
    fm_engine_note_on(&poly, 57, 90);
    render_blocks(out, 0, 1500, block); /* attack, decay, sustain */
    fm_engine_note_on(&poly, 57, 120);
    render_blocks(out, 1500, 1900, block);
    fm_engine_note_on(&poly, 64, 40);
    render_blocks(out, 1900, 2300, block);
    fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV, -c->depth / 2);
    render_blocks(out, 2300, 2500, block);
    fm_engine_note_off(&poly, 57);
    render_blocks(out, 2500, 2700, block);
    fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV, 0); /* it glides back to osc2_level */
    render_blocks(out, 2700, 2800, block);
    fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV, c->depth);
    fm_engine_note_off(&poly, 64);
    render_blocks(out, 2800, 3600, block);
    fm_engine_note_on(&poly, 60, 100);
    render_blocks(out, 3600, 4096, block);
}

TT_TEST(a_moving_mix_does_not_depend_on_block_size)
{
    static int16_t single[2 * 4096], blocked[2 * 4096];
    static const uint32_t sizes[] = {64, 7, 256};
    static const int32_t mixes[][2] = {{0, 1000}, {500, 1000}, {1000, 700}, {1000, -1000}, {300, -1000}, {0, -500}, {600, 90}};
    static const int32_t waves[][2] = {{0, 0}, {2, 2}, {0, 4}, {2, 3}, {3, 3}, {4, 1}};
    uint32_t m, w, s;
    int special, bad = 0, silent = 0;
    for (m = 0; m < sizeof mixes / sizeof mixes[0]; m++)
    for (w = 0; w < sizeof waves / sizeof waves[0]; w++)
    for (special = 0; special < 4; special++) {
        mix_case c;
        c.level = mixes[m][0];
        c.depth = mixes[m][1];
        c.source = (int32_t)((m + w) & 1u);
        c.dyna = (int32_t)(w % 4u);
        c.sync = special & 1;
        c.ring = special >> 1;
        c.wave1 = waves[w][0];
        c.wave2 = waves[w][1];
        c.sustain = (m & 1u) ? 1000 : 300;
        play_mix(single, 1, &c);
        silent += peak_abs(single, 0, 4096) < 1000;
        for (s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
            play_mix(blocked, sizes[s], &c);
            bad += memcmp(single, blocked, sizeof single) != 0;
        }
    }
    TT_CHECK_EQ(silent, 0);
    TT_CHECK_EQ(bad, 0);
}

/* Random playing (play_random) with a mix envelope on, with sync and the ring too. */
TT_TEST(random_playing_with_a_moving_mix_does_not_depend_on_block_size)
{
    static int16_t whole[2 * 400 * 64], blocked[2 * 400 * 64];
    static const uint32_t sizes[] = {64, 7, 256};
    int k, special;
    for (special = 0; special < 4; special++)
        for (k = -1; k < 3; k++) {
            init_poly(4);
            fm_engine_set_param(&poly, FM_PARAM_OSC_SYNC, special & 1);
            fm_engine_set_param(&poly, FM_PARAM_OSC_RING, special >> 1);
            fm_engine_set_param(&poly, FM_PARAM_OSC2_LEVEL, 400);
            fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV, special & 1 ? -900 : 900);
            fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_DECAY_MS, 20);
            play_random(k < 0 ? whole : blocked, 400, 64, k < 0 ? 1 : sizes[k]);
            if (k >= 0) TT_CHECK(memcmp(whole, blocked, sizeof whole) == 0);
        }
}

static void run_poly_tests(void)
{
    TT_RUN(every_note_of_a_full_chord_sounds);
    TT_RUN(extra_note_steals_the_oldest_held_voice_and_sounds);
    TT_RUN(extra_note_steals_the_oldest_released_voice_before_held_ones);
    TT_RUN(steal_takes_a_free_voice_before_a_releasing_one);
    TT_RUN(steal_takes_a_releasing_voice_before_a_pedal_held_one);
    TT_RUN(steal_takes_a_pedal_held_voice_before_a_key_held_one);
    TT_RUN(no_click_when_a_voice_starts_is_stolen_or_ends);
    TT_RUN(note_released_right_after_a_steal_still_sounds);
    TT_RUN(note_pressed_again_right_after_its_steal_comes_back);
    TT_RUN(released_note_goes_silent_and_its_voice_idle);
    TT_RUN(repeated_note_reuses_its_voice);
    TT_RUN(sustain_pedal_holds_released_notes_until_it_comes_up);
    TT_RUN(pitch_bend_shifts_pitch_by_its_range);
    TT_RUN(full_chord_at_max_velocity_never_clips);
    TT_RUN(random_playing_stays_bounded_and_ends_silent);
    TT_RUN(polyphonic_output_does_not_depend_on_block_size);
    TT_RUN(release_ending_mid_chunk_does_not_depend_on_block_size);
    TT_RUN(release_landing_anywhere_in_a_chunk_sounds_the_same);
    TT_RUN(a_moving_mix_does_not_depend_on_block_size);
    TT_RUN(random_playing_with_a_moving_mix_does_not_depend_on_block_size);
}
